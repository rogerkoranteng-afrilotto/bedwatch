// Host stand-in for the aggregator (src/qnx/callmux_qnx.cpp). The decisions are
// CallMux's; this file only turns sockets and timerfds into its four inputs.
// One timerfd per bed plays the part of the per-bed timer_create() deadline on QNX.
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <cstring>
#include <string>
#include <vector>

#include "callmux.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "ipc_host.hpp"
#include "platform.hpp"
#include "relay_pump.hpp"

using namespace bw;

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int) { g_stop = 1; }

static void arm(int tfd, uint64_t ms) {
    itimerspec its{};
    its.it_value.tv_sec = static_cast<time_t>(ms / 1000);
    its.it_value.tv_nsec = static_cast<long>((ms % 1000) * 1000000);
    timerfd_settime(tfd, 0, &its, nullptr);
}

// Contact commands go to RelayDriver's thread; this thread only decides.
// Linux is not real-time: the relay gets a second to answer (QNX: 250 ms).
struct Relay {
    plat::RelayLink link{1000};
    RelayDriver driver{link, 100};
    RelayPump pump;
    CallMux& mux_;
    explicit Relay(CallMux& mux) : pump(mux, driver, 1500), mux_(mux) {}

    void apply(const std::vector<RelayCmd>& cmds) {
        for (const auto& n : mux_.take_pause_notes()) plat::logf(plat::LOG_INFO, "%s", pause_note_line(n).c_str());
        for (const auto& c : cmds) {
            plat::trace(plat::TR_RELAY_CMD, c.bed, 0, c.t_capture_ns, call_name(c.kind));
            plat::logf(plat::LOG_INFO, "bed %d -> %s", c.bed, call_name(c.kind));
        }
        pump.apply(cmds);
    }
    void update(uint64_t now) {
        for (const auto& line : pump.pump(now)) plat::logf(pump.fault() ? plat::LOG_ERROR : plat::LOG_WARN, "%s", line.c_str());
    }
};

int main(int argc, char** argv) {
    std::string ward_path = "config/ward.conf";
    int c;
    while ((c = getopt(argc, argv, "w:")) != -1) {
        if (c == 'w') ward_path = optarg;
        else {
            fprintf(stderr, "usage: bw-callmux [-w ward.conf]\n");
            return 2;
        }
    }
    plat::log_init("bw-callmux");
    plat::trace_init("callmux");
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    WardConfig ward;
    std::string err;
    if (!load_ward(ward_path, ward, err)) {
        plat::logf(plat::LOG_ERROR, "%s: %s", ward_path.c_str(), err.c_str());
        return 1;
    }
    if (!plat::set_fifo(50, err)) plat::logf(plat::LOG_WARN, "%s", err.c_str());

    const uint64_t t0 = now_ns();
    CallMux mux(ward.beds, t0);
    // The relay is read (and its calls taken over) by the driver thread; the
    // first answer is adopted in Relay::update().
    Relay relay(mux);
    relay.driver.start();

    const int lfd = host::listen_seqpacket(plat::kCallmuxName, err);
    if (lfd < 0) {
        plat::logf(plat::LOG_ERROR, "%s", err.c_str());
        return 1;
    }
    // poll set: [0] listener, [1] tick, [2..2+nbeds) bed deadlines, then clients.
    std::vector<pollfd> fds{{lfd, POLLIN, 0}};
    const int tick = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    itimerspec its{};
    its.it_value.tv_nsec = its.it_interval.tv_nsec = 100 * 1000000;
    timerfd_settime(tick, 0, &its, nullptr);
    fds.push_back({tick, POLLIN, 0});
    std::vector<int> deadline(mux.nbeds());
    for (int i = 0; i < mux.nbeds(); ++i) {
        deadline[i] = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
        const BedConfig& b = mux.config(i);
        arm(deadline[i], static_cast<uint64_t>(b.startup_grace_s * 1000) + b.deadline_ms);
        fds.push_back({deadline[i], POLLIN, 0});
    }
    const size_t first_client = fds.size();
    plat::logf(plat::LOG_INFO, "%s: %d beds, listening", ward.name.c_str(), mux.nbeds());

    union Msg {
        MsgHeader hdr;
        BedReport report;
        EyeHello hello;
        StaffMsg staff;
        ViewRef ref;
    };
    static Msg msg;
    static EyeWelcome welcome;

    while (!g_stop) {
        if (poll(fds.data(), fds.size(), 500) < 0) continue;
        if (fds[1].revents & POLLIN) {
            uint64_t n;
            (void)!read(tick, &n, sizeof n);
            const uint64_t now = now_ns();
            const bool was_adopted = relay.pump.adopted();
            relay.update(now);
            if (!was_adopted && relay.pump.adopted() && mux.restarted())
                for (int i = 0; i < mux.nbeds(); ++i) arm(deadline[i], mux.grace_ms(i) + mux.config(i).deadline_ms);
            relay.apply(mux.tick(now));
        }
        for (int i = 0; i < mux.nbeds(); ++i) {
            if (!(fds[2 + i].revents & POLLIN)) continue;
            uint64_t n;
            (void)!read(deadline[i], &n, sizeof n);
            const int bed = mux.config(i).bed;
            plat::trace(plat::TR_DEADLINE, bed, 0, 0, "deadline");
            auto cmds = mux.on_deadline(bed, now_ns());
            if (!cmds.empty()) plat::logf(plat::LOG_WARN, "bed %d silent for %u ms", bed, mux.config(i).deadline_ms);
            relay.apply(cmds);
            arm(deadline[i], mux.config(i).deadline_ms);  // keep checking while silent
        }
        if (fds[0].revents & POLLIN) {
            const int cfd = accept4(lfd, nullptr, nullptr, SOCK_CLOEXEC);
            if (cfd >= 0) fds.push_back({cfd, POLLIN, 0});
        }
        for (size_t i = first_client; i < fds.size(); ++i) {
            if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            const ssize_t n = recv(fds[i].fd, &msg, sizeof msg, 0);
            const int64_t conn = fds[i].fd;
            if (n <= 0) {
                mux.on_disconnect(conn);
                close(fds[i].fd);
                fds.erase(fds.begin() + static_cast<long>(i));
                --i;
                continue;
            }
            const uint64_t now = now_ns();
            int32_t status = 0;
            if (static_cast<size_t>(n) < sizeof(MsgHeader) || msg.hdr.length != static_cast<uint32_t>(n)) {
                status = -1;
            } else if (msg.hdr.type == MSG_BED_REPORT && n == sizeof(BedReport)) {
                plat::trace(plat::TR_REPORT_RX, msg.report.bed, msg.report.seq, msg.report.t_capture_ns);
                if (!mux.admit_report(conn, msg.report)) {
                    plat::logf(plat::LOG_WARN, "refused a report for bed %d from pid %u: not that bed's eye",
                               msg.report.bed, msg.report.eye_pid);
                    EyeAck ack{-1, 0};
                    send(fds[i].fd, &ack, sizeof ack, MSG_NOSIGNAL);
                    continue;
                }
                const int idx = mux.index_of(msg.report.bed);
                if (idx >= 0) arm(deadline[idx], mux.config(idx).deadline_ms);
                EyeAck ack{0, 0};
                relay.apply(mux.on_report(msg.report, now, &ack.flags));
                send(fds[i].fd, &ack, sizeof ack, MSG_NOSIGNAL);
                continue;
            } else if (msg.hdr.type == MSG_EYE_HELLO && n == sizeof(EyeHello)) {
                // The kernel's view of the sender, not what the message claims.
                ucred cr{};
                socklen_t cl = sizeof cr;
                if (getsockopt(fds[i].fd, SOL_SOCKET, SO_PEERCRED, &cr, &cl) == 0) msg.hello.eye_pid = static_cast<uint32_t>(cr.pid);
                const auto verdict = mux.admit_hello(conn, msg.hello);
                if (verdict != CallMux::Hello::Ok) {
                    plat::logf(plat::LOG_ERROR, "refused hello for bed %d from pid %u (%s)", msg.hello.bed, msg.hello.eye_pid,
                               verdict == CallMux::Hello::BedTaken ? "another eye is reporting for that bed"
                               : verdict == CallMux::Hello::ConnTaken ? "connection already bound to another bed"
                                                                      : "no such bed");
                    status = -1;
                } else {
                    plat::logf(plat::LOG_INFO, "bed %d eye up (pid %u, %s)", msg.hello.bed, msg.hello.eye_pid, msg.hello.camera);
                    relay.apply(mux.on_hello(msg.hello, conn, now, &welcome));
                    send(fds[i].fd, &welcome, sizeof welcome, MSG_NOSIGNAL);
                    continue;
                }
            } else if (msg.hdr.type == MSG_VIEW_REF && n == sizeof(ViewRef)) {
                if (mux.admit_eye(conn, msg.ref.bed, msg.ref.eye_pid)) mux.on_view_ref(msg.ref);
                else status = -1;
            } else if (msg.hdr.type == MSG_STAFF_ACTION && n == sizeof(StaffMsg)) {
                if (!mux.admit_staff(conn)) {
                    plat::logf(plat::LOG_WARN, "refused a staff action from an eye connection");
                    status = -1;
                } else {
                    relay.apply(mux.on_staff(msg.staff, now));
                }
            } else if (msg.hdr.type == MSG_BOARD_GET && !mux.admit_staff(conn)) {
                plat::logf(plat::LOG_WARN, "refused a board snapshot on an eye connection");
                status = -1;
            } else if (msg.hdr.type == MSG_BOARD_GET) {
                BoardSnapshot s = mux.snapshot(now);
                send(fds[i].fd, &s, sizeof s, MSG_NOSIGNAL);
                continue;
            } else {
                status = -1;
            }
            send(fds[i].fd, &status, sizeof status, MSG_NOSIGNAL);
        }
    }
    close(lfd);
    unlink(host::sock_path(plat::kCallmuxName).c_str());
    return 0;
}
