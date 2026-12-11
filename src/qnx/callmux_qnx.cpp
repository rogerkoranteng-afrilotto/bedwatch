// bw-callmux on QNX: the ward's nurse-call aggregator.
//
// One single-threaded MsgReceive() server at SCHED_FIFO 70 (above
// the 63 any unprivileged process may take); only the relay is higher. Everything that can change a call
// arrives on its one channel, in priority order:
//
//   pulse PC_DEADLINE (value = bed index)  a bed's timer_create() timer expired:
//                                          no report for deadline_ms -> MonitorLost
//   pulse PC_TICK                          100 ms housekeeping; kicks the relay watchdog
//   MSG_BED_REPORT / MSG_EYE_HELLO /       from each bed's eye (MsgSend)
//   MSG_VIEW_REF
//   MSG_STAFF_ACTION / MSG_BOARD_GET       from the station board
//
// Who may say what. The kernel tells us who is sending (_msg_info: pid,
// scoid), so the message's own claims are checked against it:
//   - an eye's hello binds its connection (scoid) and pid to one bed; reports
//     for any other bed, or from any other pid, are refused (EPERM);
//   - staff actions and board snapshots are refused from eye connections, and
//     from any client whose effective uid (ConnectClientInfo) is not the -B uid,
//     or, with no -B, not bw-callmux's own uid (staff_uid_ok, fail closed).
//
// The relay (bw-nursecall) is driven from a second thread (RelayDriver,
// src/core/relay_driver.hpp), never from this one. bw-nursecall is a resource
// manager, and the resource manager's channel has _NTO_CHF_UNBLOCK: once it has *received* a
// devctl, a TimerTimeout on our side cannot release us (ChannelCreate(): the
// kernel only sends the server an unblock pulse). A relay that wedged in its
// handler would hold this thread, and every bed's deadline with it, for ever.
// So this thread only records what each contact should be; the driver thread
// sends it, kicks the watchdog, and may hang alone. If it stops getting
// answers for 500 ms the board shows a relay fault, and the relay's own
// watchdog (on its own thread, src/qnx/nursecall_resmgr.cpp) closes every
// contact.
// At start-up the relay's commanded state is read back (DCMD_NC_GET) and taken
// over (CallMux::adopt), and every cycle the driver compares each bed's
// commanded contact with the call and corrects it, so a restarted aggregator
// drops no call and leaves no contact closed behind the board's back.
//
// The channel is created with _NTO_CHF_FIXED_PRIORITY so a low-priority
// client (the board, a busy eye) cannot pull this thread's priority down by
// sending to it. The deadline and tick pulses are delivered at this thread's
// own priority (kPrio, 70), so a bed's silence is handled ahead of any client.
//
// Decisions are CallMux's (src/core/callmux.cpp), shared with the host build.
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <time.h>
#include <stdlib.h>
#include <unistd.h>

#include <cstring>
#include <string>
#include <vector>

#include "callmux.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "platform.hpp"
#include "relay_pump.hpp"

using namespace bw;

namespace {

// Above 63 on purpose: by default QNX lets any unprivileged user run
// SCHED_FIFO up to 63, and on the QEMU target four FIFO-63 spinners started by
// uid 1000 froze the aggregator (then at 50) and the relay (55) for 8 s with no
// fail-safe until they stopped. Above 63 only a process with the "priority"
// ability can preempt us (bedwatch.secpol grants it to these two servers).
constexpr int kPrio = 70;
constexpr int PC_DEADLINE = _PULSE_CODE_MINAVAIL + 1;
constexpr int PC_TICK = _PULSE_CODE_MINAVAIL + 2;

union Msg {
    uint16_t type;
    struct _pulse pulse;
    MsgHeader hdr;
    BedReport report;
    EyeHello hello;
    StaffMsg staff;
    ViewRef ref;
};

bool arm_once(timer_t t, uint64_t ms) {
    itimerspec its{};
    its.it_value.tv_sec = static_cast<time_t>(ms / 1000);
    its.it_value.tv_nsec = static_cast<long>((ms % 1000) * 1000000);
    return timer_settime(t, 0, &its, nullptr) == 0;
}

struct Relay {
    plat::RelayLink link{250};
    // 71: above the deciding thread (70), so a call already decided reaches the
    // contact before more deciding; below bw-nursecall (72) and its watchdog (73).
    // Well above 63, the most an unprivileged process can take, so a user-level
    // FIFO spinner cannot hold the relay off. Fail-safe is unchanged: bw-nursecall
    // opens every contact if this thread stops kicking it.
    RelayDriver driver{link, 100, [] {
        std::string e;
        if (!plat::set_fifo(kPrio + 1, e)) plat::logf(plat::LOG_WARN, "relay driver: %s", e.c_str());
    }};
    RelayPump pump;
    CallMux& mux_;
    explicit Relay(CallMux& mux) : pump(mux, driver, 500), mux_(mux) {}

    void apply(const std::vector<RelayCmd>& cmds) {
        for (const auto& n : mux_.take_pause_notes()) plat::logf(plat::LOG_INFO, "%s", pause_note_line(n).c_str());
        for (const auto& c : cmds) {
            plat::trace(plat::TR_RELAY_CMD, c.bed, 0, c.t_capture_ns, call_name(c.kind));
            plat::logf(plat::LOG_INFO, "bed %d -> %s", c.bed, call_name(c.kind));
        }
        pump.apply(cmds);
    }
    void update(uint64_t now) {
        for (const auto& line : pump.pump(now))
            plat::logf(pump.fault() ? plat::LOG_ERROR : plat::LOG_WARN, "%s", line.c_str());
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::string ward_path = "/system/etc/bedwatch/ward.conf";
    int board_uid = -1;  // -B: only this uid may send staff actions
    int c;
    while ((c = getopt(argc, argv, "w:B:")) != -1) {
        if (c == 'w') ward_path = optarg;
        else if (c == 'B') board_uid = atoi(optarg);
        else return 2;
    }
    plat::log_init("bw-callmux");
    plat::trace_init("callmux");
    signal(SIGPIPE, SIG_IGN);

    WardConfig ward;
    std::string err;
    if (!load_ward(ward_path, ward, err)) {
        plat::logf(plat::LOG_ERROR, "%s: %s", ward_path.c_str(), err.c_str());
        return 1;
    }
    if (!plat::set_fifo(kPrio, err)) plat::logf(plat::LOG_WARN, "%s", err.c_str());

    // Our own channel (fixed priority), then hand it to name_attach() so eyes
    // and the board can find it as /dev/name/local/bedwatch-callmux.
    // No _NTO_CHF_UNBLOCK: with it, an eye whose report we had received stayed
    // REPLY-blocked while this process was stopped, past its own 800 ms
    // timeout, and HAM's SIGKILL for it was held too; it died the moment we
    // were continued (QEMU target, BUILDING.md section 3). Every message is
    // answered before the next MsgReceive(), so we have nothing to clean up
    // when a client gives up: a late MsgReply() to it just fails.
    const int chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | _NTO_CHF_DISCONNECT);
    if (chid == -1) {
        plat::logf(plat::LOG_ERROR, "ChannelCreate: %s", strerror(errno));
        return 1;
    }
    dispatch_t* dpp = dispatch_create_channel(chid, DISPATCH_FLAG_NOLOCK);
    name_attach_t* att = dpp ? name_attach(dpp, plat::kCallmuxName, 0) : nullptr;
    if (!att) {
        plat::logf(plat::LOG_ERROR, "name_attach %s: %s", plat::kCallmuxName, strerror(errno));
        return 1;
    }
    const int self = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (self == -1) {
        // Without it no deadline pulse can reach us: refuse to run (SLM restarts us).
        plat::logf(plat::LOG_ERROR, "ConnectAttach to our own channel: %s", strerror(errno));
        return 1;
    }

    const uint64_t t0 = now_ns();
    CallMux mux(ward.beds, t0);
    // The driver thread reads the relay; its first answer is adopted on the
    // first tick (Relay::update).
    Relay relay(mux);
    relay.driver.start();

    // One kernel timer per bed. Each fires a pulse into this channel; a report
    // from that bed re-arms it. Silence therefore always reaches us, at our
    // priority, without any thread polling.
    std::vector<timer_t> deadline(mux.nbeds());
    for (int i = 0; i < mux.nbeds(); ++i) {
        sigevent ev;
        SIGEV_PULSE_INIT(&ev, self, kPrio, PC_DEADLINE, i);
        if (timer_create(CLOCK_MONOTONIC, &ev, &deadline[i]) == -1) {
            plat::logf(plat::LOG_ERROR, "timer_create: %s", strerror(errno));
            return 1;
        }
        const BedConfig& b = mux.config(i);
        if (!arm_once(deadline[i], static_cast<uint64_t>(b.startup_grace_s * 1000) + b.deadline_ms)) {
            plat::logf(plat::LOG_ERROR, "timer_settime: %s", strerror(errno));
            return 1;
        }
    }
    timer_t tick;
    {
        // The tick kicks the relay watchdog; without it the relay fails safe
        // every 500 ms. Refuse to run rather than run like that.
        sigevent ev;
        SIGEV_PULSE_INIT(&ev, self, kPrio, PC_TICK, 0);
        itimerspec its{};
        its.it_value.tv_nsec = its.it_interval.tv_nsec = 100 * 1000000;
        if (timer_create(CLOCK_MONOTONIC, &ev, &tick) == -1 || timer_settime(tick, 0, &its, nullptr) == -1) {
            plat::logf(plat::LOG_ERROR, "tick timer: %s", strerror(errno));
            return 1;
        }
    }
    plat::logf(plat::LOG_INFO, "%s: %d beds on /dev/name/local/%s", ward.name.c_str(), mux.nbeds(), plat::kCallmuxName);

    // The board's messages (staff actions and snapshots) are refused on an eye's
    // connection and from any client whose effective uid is not the board's (-B),
    // or, without -B, not ours.
    const int self_euid = static_cast<int>(geteuid());
    if (board_uid < 0)
        plat::logf(plat::LOG_WARN, "no -B: staff actions accepted only from uid %d (bw-callmux's own)", self_euid);
    auto from_board = [&](int64_t conn, int scoid) {
        if (!mux.admit_staff(conn)) return false;
        struct _client_info ci;
        return ConnectClientInfo(scoid, &ci, 0) != -1 &&
               staff_uid_ok(board_uid, self_euid, static_cast<int>(ci.cred.euid));
    };
    bool board_get_refused = false;

    static Msg msg;  // ~12 KB (ViewRef), off the stack
    for (;;) {
        _msg_info info;
        // QNX 8.0: receive IDs are 64-bit (rcvid_t). An int would truncate
        // them and every MsgReply() would go to the wrong client.
        const rcvid_t rcvid = MsgReceive(chid, &msg, sizeof msg, &info);
        if (rcvid == -1) continue;
        const uint64_t now = now_ns();

        if (rcvid == 0) {  // a pulse
            switch (msg.pulse.code) {
                case PC_DEADLINE: {
                    const int i = msg.pulse.value.sival_int;
                    if (i < 0 || i >= mux.nbeds()) break;
                    const int bed = mux.config(i).bed;
                    plat::trace(plat::TR_DEADLINE, bed, 0, 0, "deadline");
                    auto cmds = mux.on_deadline(bed, now);
                    if (!cmds.empty()) plat::logf(plat::LOG_WARN, "bed %d silent for %u ms", bed, mux.config(i).deadline_ms);
                    relay.apply(cmds);
                    arm_once(deadline[i], mux.config(i).deadline_ms);
                    break;
                }
                case PC_TICK: {
                    const bool was_adopted = relay.pump.adopted();
                    relay.update(now);
                    if (!was_adopted && relay.pump.adopted() && mux.restarted())
                        for (int i = 0; i < mux.nbeds(); ++i)
                            arm_once(deadline[i], mux.grace_ms(i) + mux.config(i).deadline_ms);
                    relay.apply(mux.tick(now));
                    break;
                }
                case _PULSE_CODE_DISCONNECT:
                    mux.on_disconnect(msg.pulse.scoid);
                    ConnectDetach(msg.pulse.scoid);  // a client went away
                    break;
                default:
                    break;
            }
            continue;
        }

        // name_open() sends an _IO_CONNECT; accept it. Refuse other I/O messages.
        if (msg.type == _IO_CONNECT) {
            MsgReply(rcvid, EOK, nullptr, 0);
            continue;
        }
        if (msg.type > _IO_BASE && msg.type <= _IO_MAX) {
            MsgError(rcvid, ENOSYS);
            continue;
        }
        const size_t len = info.msglen;
        if (len < sizeof(MsgHeader) || msg.hdr.length != len) {
            MsgError(rcvid, EBADMSG);
            continue;
        }
        const int64_t conn = info.scoid;
        switch (msg.hdr.type) {
            case MSG_BED_REPORT: {
                if (len != sizeof(BedReport)) { MsgError(rcvid, EBADMSG); break; }
                plat::trace(plat::TR_REPORT_RX, msg.report.bed, msg.report.seq, msg.report.t_capture_ns);
                msg.report.eye_pid = static_cast<uint32_t>(info.pid);  // the kernel's word, not the message's
                if (!mux.admit_report(conn, msg.report)) {
                    plat::logf(plat::LOG_WARN, "refused a report for bed %d from pid %d: not that bed's eye",
                               msg.report.bed, info.pid);
                    MsgError(rcvid, EPERM);
                    break;
                }
                // Unblock the eye first: it should be back on its next frame
                // while we decide, and at its priority it cannot interrupt us.
                EyeAck ack{0, mux.take_ack_flags(msg.report.bed)};
                MsgReply(rcvid, EOK, &ack, sizeof ack);
                const int idx = mux.index_of(msg.report.bed);
                if (idx >= 0) arm_once(deadline[idx], mux.config(idx).deadline_ms);
                relay.apply(mux.on_report(msg.report, now));
                break;
            }
            case MSG_EYE_HELLO: {
                if (len != sizeof(EyeHello)) { MsgError(rcvid, EBADMSG); break; }
                msg.hello.eye_pid = static_cast<uint32_t>(info.pid);
                const auto verdict = mux.admit_hello(conn, msg.hello);
                if (verdict != CallMux::Hello::Ok) {
                    plat::logf(plat::LOG_ERROR, "refused hello for bed %d from pid %d (%s)", msg.hello.bed, info.pid,
                               verdict == CallMux::Hello::BedTaken    ? "another eye is reporting for that bed"
                               : verdict == CallMux::Hello::ConnTaken ? "connection already bound to another bed"
                                                                      : "no such bed");
                    MsgError(rcvid, verdict == CallMux::Hello::NoSuchBed ? ENOENT : EBUSY);
                    break;
                }
                static EyeWelcome welcome;
                auto cmds = mux.on_hello(msg.hello, conn, now, &welcome);
                MsgReply(rcvid, EOK, &welcome, sizeof welcome);
                plat::logf(plat::LOG_INFO, "bed %d eye up (pid %d, %s)", msg.hello.bed, info.pid, msg.hello.camera);
                relay.apply(cmds);
                break;
            }
            case MSG_VIEW_REF:
                if (len != sizeof(ViewRef)) { MsgError(rcvid, EBADMSG); break; }
                if (!mux.admit_eye(conn, msg.ref.bed, static_cast<uint32_t>(info.pid))) { MsgError(rcvid, EPERM); break; }
                MsgReply(rcvid, EOK, nullptr, 0);
                mux.on_view_ref(msg.ref);
                break;
            case MSG_STAFF_ACTION: {
                if (len != sizeof(StaffMsg)) { MsgError(rcvid, EBADMSG); break; }
                if (!from_board(conn, info.scoid)) {
                    plat::logf(plat::LOG_WARN, "refused a staff action from pid %d", info.pid);
                    MsgError(rcvid, EPERM);
                    break;
                }
                MsgReply(rcvid, EOK, nullptr, 0);
                relay.apply(mux.on_staff(msg.staff, now));
                break;
            }
            case MSG_BOARD_GET: {
                // Every bed's posture and calls: the board's to read, nobody else's.
                if (!from_board(conn, info.scoid)) {
                    if (!board_get_refused) plat::logf(plat::LOG_WARN, "refused a board snapshot to pid %d", info.pid);
                    board_get_refused = true;  // logged once: a poller would fill the log
                    MsgError(rcvid, EPERM);
                    break;
                }
                BoardSnapshot s = mux.snapshot(now);
                MsgReply(rcvid, EOK, &s, sizeof s);
                break;
            }
            default:
                MsgError(rcvid, ENOSYS);
        }
    }
}
