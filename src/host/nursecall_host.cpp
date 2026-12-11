// Host stand-in for the /dev/nursecall resource manager (src/qnx/nursecall_resmgr.cpp).
// Same RelayBank, same watchdog; requests arrive on a socket instead of as
// _IO_DEVCTL messages, and the status table is mirrored to $BW_RUNDIR/nursecall.status
// so `cat` works the way `cat /dev/nursecall/status` does on the target.
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdlib>
#include <string>
#include <vector>

#include "clock.hpp"
#include "ipc_host.hpp"
#include "platform.hpp"
#include "relay_bank.hpp"

using namespace bw;

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int) { g_stop = 1; }

static void mirror_status(const RelayBank& bank) {
    const std::string dir = host::rundir();
    const std::string tmp = dir + "/nursecall.status.tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) return;
    fputs(bank.status_text(now_ns()).c_str(), f);
    fclose(f);
    rename(tmp.c_str(), (dir + "/nursecall.status").c_str());
}

int main(int argc, char** argv) {
    int nbeds = 4;
    unsigned watchdog_ms = 500, grace_ms = 5000;
    int c;
    while ((c = getopt(argc, argv, "n:w:g:")) != -1) {
        if (c == 'n') nbeds = std::atoi(optarg);
        else if (c == 'w') watchdog_ms = static_cast<unsigned>(std::atoi(optarg));
        else if (c == 'g') grace_ms = static_cast<unsigned>(std::atoi(optarg));
        else {
            fprintf(stderr, "usage: bw-nursecall [-n beds] [-w watchdog_ms] [-g boot_grace_ms]\n");
            return 2;
        }
    }
    plat::log_init("bw-nursecall");
    plat::trace_init("nursecall");
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    std::string err;
    const int lfd = host::listen_seqpacket("nursecall", err);
    if (lfd < 0) {
        plat::logf(plat::LOG_ERROR, "%s", err.c_str());
        return 1;
    }
    RelayBank bank(nbeds, watchdog_ms, now_ns(), grace_ms);
    mirror_status(bank);
    plat::logf(plat::LOG_INFO, "%d contacts, watchdog %u ms, listening", bank.nbeds(), watchdog_ms);

    std::vector<pollfd> fds{{lfd, POLLIN, 0}};
    while (!g_stop) {
        poll(fds.data(), fds.size(), 20);
        const uint64_t now = now_ns();
        if (bank.check_watchdog(now)) {
            plat::trace(plat::TR_FAILSAFE, 0, 0, 0, "watchdog");
            if (bank.state().booting)
                plat::logf(plat::LOG_ERROR, "no controller within %u ms of start: FAIL-SAFE, all contacts closed", grace_ms);
            else
                plat::logf(plat::LOG_ERROR, "controller silent for %u ms: FAIL-SAFE, all contacts closed", watchdog_ms);
            mirror_status(bank);
        }
        if (fds[0].revents & POLLIN) {
            const int cfd = accept4(lfd, nullptr, nullptr, SOCK_CLOEXEC);
            if (cfd >= 0) fds.push_back({cfd, POLLIN, 0});
        }
        for (size_t i = 1; i < fds.size(); ++i) {
            if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            host::HostNcMsg m{};
            const ssize_t n = recv(fds[i].fd, &m, sizeof m, 0);
            if (n <= 0) {
                close(fds[i].fd);
                fds.erase(fds.begin() + static_cast<long>(i));
                --i;
                continue;
            }
            if (n != sizeof m || m.hdr.type != host::MSG_HOST_NC) continue;  // malformed: no reply
            bool changed = false;
            if (m.cmd == kNcCmdSet) {
                const uint64_t before = bank.asserted_ns(m.set.bed);
                changed = bank.set(m.set.bed, static_cast<CallKind>(m.set.kind), now_ns());
                if (changed || bank.asserted_ns(m.set.bed) != before) {
                    plat::trace(plat::TR_RELAY_ASSERTED, m.set.bed, 0, m.set.t_capture_ns,
                                call_name(static_cast<CallKind>(m.set.kind)));
                    plat::logf(plat::LOG_INFO, "bed %d contact %s (%s)", m.set.bed,
                               bank.contact(m.set.bed) ? "CLOSED" : "open",
                               call_name(static_cast<CallKind>(m.set.kind)));
                    changed = true;
                }
            } else if (m.cmd == kNcCmdKick) {
                if (bank.kick(now_ns())) {
                    // Every contact goes back to what it was commanded to be.
                    plat::logf(plat::LOG_WARN, "controller back: fail-safe cleared");
                    for (int b = 1; b <= bank.nbeds(); ++b)
                        plat::logf(plat::LOG_INFO, "bed %d contact %s (%s)", b, bank.contact(b) ? "CLOSED" : "open",
                                   call_name(bank.kind(b)));
                    changed = true;
                }
            }
            NcState st = bank.state();
            send(fds[i].fd, &st, sizeof st, MSG_NOSIGNAL);
            if (changed) mirror_status(bank);
        }
    }
    close(lfd);
    unlink(host::sock_path("nursecall").c_str());
    return 0;
}
