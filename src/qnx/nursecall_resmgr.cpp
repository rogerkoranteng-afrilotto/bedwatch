// bw-nursecall: the resource manager behind /dev/nursecall.
//
//   /dev/nursecall/status   read-only text table:  cat /dev/nursecall/status
//   /dev/nursecall/ctl      devctl() only (DCMD_NC_SET / _KICK / _GET), mode 0600,
//                           owned by the aggregator's uid; secpol additionally
//                           lets only bw_callmux_t connect to this process.
//
// It models a nurse-call relay board: one dry contact per bed (closed = calling)
// that a ward nurse-call system reads like any bed-exit pad. Its watchdog is a
// thread of its own at a higher priority than the request handler, on a 20 ms
// clock_nanosleep() period: if the aggregator has not kicked it for
// watchdog_ms, every contact closes (RelayBank::check_watchdog). Being its own
// thread, it still fires if the handler itself wedges in a request: it then
// cannot take the bank's lock, and after watchdog_ms of that it closes every
// contact without it. (On the Pi the next step is the SoC's hardware watchdog,
// so a wedged kernel or a dead process also ends with the contacts closed.)
// The watchdog runs from start-up:
// an aggregator that never arrives within the boot grace counts as silent too.
// A dead, starved or missing controller therefore looks like a ward full of
// calls, never like a quiet ward. If the watchdog itself cannot be set up,
// this process exits non-zero (SLM logs it and restarts it) rather than run
// without one.
//
//   bw-nursecall [-n beds] [-w watchdog_ms] [-g boot_grace_ms] [-u ctl_uid] [-o contact_path_%d]
#include <devctl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
// sys/iofunc.h first: it makes RESMGR_OCB_T an iofunc_ocb_t (struct _iofunc_ocb)
// before sys/resmgr.h (via sys/dispatch.h) would default it to void.
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

#include <pthread.h>
#include <semaphore.h>
#include <fcntl.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <unordered_map>

#include "clock.hpp"
#include "nursecall_dcmd.h"
#include "platform.hpp"
#include "relay_bank.hpp"

using namespace bw;

namespace {

RelayBank* g_bank = nullptr;
// Guards g_bank between the request handler and the watchdog thread.
pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
struct Lock {
    Lock() { pthread_mutex_lock(&g_mu); }
    ~Lock() { pthread_mutex_unlock(&g_mu); }
};
resmgr_connect_funcs_t g_connect;
resmgr_io_funcs_t g_io_status, g_io_ctl;
iofunc_attr_t g_attr_status, g_attr_ctl;
// One snapshot per open: two readers must never splice each other's tables.
// Each string outlives the reply that points at it; it goes when the OCB closes.
std::unordered_map<const void*, std::string> g_text;

// Physical contacts. Every change is logged; with -o it is also written, as
// "1" (closed) or "0" (open), to one device per bed (the path with %d = bed),
// e.g. bw-contacts' /dev/bw-contacts/<bed> or a GPIO line's resource manager.
// The writes happen on a thread of their own (pin_main), so a line driver that
// stalls or dies cannot hold the watchdog or the request handler: drive() only
// records the wanted level and posts a semaphore.
constexpr int kMaxPins = 32;
std::atomic<int8_t> g_want[kMaxPins + 1];
std::string g_pin_path[kMaxPins + 1];
int g_npins = 0;  // 0: log only
sem_t g_pin_sem;

void drive(int bed, bool closed) {
    plat::logf(plat::LOG_INFO, "contact %d %s", bed, closed ? "CLOSED" : "open");
    if (g_npins && bed >= 1 && bed <= g_npins) {
        g_want[bed] = closed ? 1 : 0;
        sem_post(&g_pin_sem);
    }
}

// One write() as a single MsgSendv() under TimerTimeout, like the relay's
// devctl in eye_link_qnx.cpp, so a stopped driver costs 50 ms, not the thread.
bool write_pin(int fd, char level) {
    io_write_t msg;
    memset(&msg, 0, sizeof msg);
    msg.i.type = _IO_WRITE;
    msg.i.combine_len = sizeof msg.i;
    msg.i.nbytes = 1;
    msg.i.xtype = _IO_XTYPE_NONE;
    iov_t iov[2];
    SETIOV(&iov[0], &msg.i, sizeof msg.i);
    SETIOV(&iov[1], &level, 1);
    uint64_t ns = 50 * 1000000ull;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, nullptr, &ns, nullptr);
    return MsgSendv(fd, iov, 2, nullptr, 0) == 1;
}

// Keeps every line at the bank's level. A change is written at once; every
// 500 ms all levels are written again, so a line driver that SLM restarted
// (it comes back with every line closed) is back in step within half a
// second. A line that cannot be opened or written is logged once and retried
// every 20 ms; the bank, its watchdog and /dev/nursecall keep working
// meanwhile. open() may block on a stopped driver, which is why this is a
// thread of its own.
void* pin_main(void*) {
    std::string err;
    if (!plat::set_fifo(72, err)) plat::logf(plat::LOG_WARN, "contact writer: %s", err.c_str());
    int fd[kMaxPins + 1];
    int8_t done[kMaxPins + 1];
    bool failing[kMaxPins + 1] = {};
    for (int b = 0; b <= kMaxPins; ++b) fd[b] = -1, done[b] = -1;
    uint64_t next_refresh = 0;
    for (;;) {
        timespec until;
        clock_gettime(CLOCK_MONOTONIC, &until);
        until.tv_nsec += 20 * 1000000;
        if (until.tv_nsec >= 1000000000) {
            until.tv_nsec -= 1000000000;
            ++until.tv_sec;
        }
        sem_timedwait_monotonic(&g_pin_sem, &until);
        const uint64_t now = now_ns();
        if (now >= next_refresh) {
            for (int b = 1; b <= g_npins; ++b) done[b] = -1;
            next_refresh = now + 500 * 1000000ull;
        }
        for (int b = 1; b <= g_npins; ++b) {
            const int8_t want = g_want[b];
            if (want == done[b]) continue;
            if (fd[b] == -1) fd[b] = open(g_pin_path[b].c_str(), O_WRONLY | O_NOFOLLOW);
            if (fd[b] != -1 && write_pin(fd[b], want ? '1' : '0')) {
                done[b] = want;
                if (failing[b]) plat::logf(plat::LOG_WARN, "contact %d line %s: written again", b, g_pin_path[b].c_str());
                failing[b] = false;
                continue;
            }
            const int why = errno;
            if (!failing[b])
                plat::logf(plat::LOG_ERROR, "contact %d line %s: %s, retrying", b, g_pin_path[b].c_str(), strerror(why));
            failing[b] = true;
            if (fd[b] != -1 && why != ETIMEDOUT) {  // the driver is gone, not busy: connect again
                close(fd[b]);
                fd[b] = -1;
            }
        }
    }
    return nullptr;
}

int io_read(resmgr_context_t* ctp, io_read_t* msg, RESMGR_OCB_T* ocb) {
    int status = iofunc_read_verify(ctp, msg, ocb, nullptr);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    std::string& text = g_text[ocb];
    if (ocb->offset == 0) {
        Lock l;
        text = g_bank->status_text(now_ns());
    }
    const size_t off = static_cast<size_t>(ocb->offset);
    const size_t n = off < text.size() ? std::min<size_t>(text.size() - off, msg->i.nbytes) : 0;
    _IO_SET_READ_NBYTES(ctp, n);
    if (n == 0) return _RESMGR_NPARTS(0);
    SETIOV(ctp->iov, text.data() + off, n);
    ocb->offset += n;
    return _RESMGR_NPARTS(1);
}

int io_close_ocb(resmgr_context_t* ctp, void* reserved, RESMGR_OCB_T* ocb) {
    g_text.erase(ocb);
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}

int io_devctl(resmgr_context_t* ctp, io_devctl_t* msg, RESMGR_OCB_T* ocb) {
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) return status;
    if (!(ocb->ioflag & _IO_FLAG_WR)) return EPERM;  // ctl must be opened for writing
    void* data = _DEVCTL_DATA(msg->i);
    int nbytes = 0;
    const uint64_t now = now_ns();
    Lock l;
    // Leaving fail-safe: every contact goes back to its commanded state, not
    // only the one being set (otherwise a bed whose call ended during the
    // fail-safe would stay physically closed while status says "open").
    auto kick = [&] {
        if (!g_bank->kick(now)) return;
        plat::logf(plat::LOG_WARN, "controller back: fail-safe cleared");
        for (int b = 1; b <= g_bank->nbeds(); ++b) drive(b, g_bank->contact(b));
    };
    switch (msg->i.dcmd) {
        case DCMD_NC_SET: {
            if (msg->i.nbytes < sizeof(NcSet)) return EINVAL;
            auto* u = static_cast<nc_devctl_u*>(data);
            const NcSet s = u->set;
            const uint64_t before = g_bank->asserted_ns(s.bed);
            const bool changed = g_bank->set(s.bed, static_cast<CallKind>(s.kind), now);
            kick();
            if (changed || g_bank->asserted_ns(s.bed) != before) {
                plat::trace(plat::TR_RELAY_ASSERTED, s.bed, 0, s.t_capture_ns, call_name(static_cast<CallKind>(s.kind)));
                drive(s.bed, g_bank->contact(s.bed));
            }
            u->state = g_bank->state();
            nbytes = sizeof(NcState);
            break;
        }
        case DCMD_NC_KICK:
            kick();
            break;
        case DCMD_NC_GET:
            *static_cast<NcState*>(data) = g_bank->state();
            nbytes = sizeof(NcState);
            break;
        default:
            return ENOTTY;
    }
    memset(&msg->o, 0, sizeof msg->o);
    msg->o.nbytes = nbytes;
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + nbytes);
}

void fail_safe_now(const char* why) {
    plat::trace(plat::TR_FAILSAFE, 0, 0, 0, "watchdog");
    plat::logf(plat::LOG_ERROR, "%s: FAIL-SAFE, all contacts closed", why);
    for (int b = 1; b <= g_bank->nbeds(); ++b) drive(b, true);
}

// The watchdog thread. It never blocks on the bank's lock: if the request
// handler holds it for watchdog_ms (wedged in a request), the contacts are
// closed without it, and the bank is put into fail-safe as soon as the lock
// is free, so the next kick re-drives everything.
std::atomic<bool> g_forced{false};
void* watchdog_main(void*) {
    std::string err;
    if (!plat::set_fifo(73, err)) plat::logf(plat::LOG_WARN, "watchdog: %s", err.c_str());
    timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    uint64_t locked_out_since = 0;
    for (;;) {
        next.tv_nsec += 20 * 1000000;
        if (next.tv_nsec >= 1000000000) {
            next.tv_nsec -= 1000000000;
            ++next.tv_sec;
        }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
        const uint64_t now = now_ns();
        if (pthread_mutex_trylock(&g_mu) != EOK) {
            if (!locked_out_since) locked_out_since = now;
            if (!g_forced && now - locked_out_since >= static_cast<uint64_t>(g_bank->watchdog_ms()) * 1000000ull) {
                g_forced = true;
                fail_safe_now("request handler stuck");
            }
            continue;
        }
        locked_out_since = 0;
        if (g_forced.exchange(false)) {
            g_bank->force_failsafe(now);
        } else if (g_bank->check_watchdog(now)) {
            fail_safe_now(g_bank->state().booting ? "no controller since start-up" : "controller silent");
        }
        pthread_mutex_unlock(&g_mu);
    }
    return nullptr;
}

}  // namespace

int main(int argc, char** argv) {
    int nbeds = 4, ctl_uid = 0;
    const char* pin_path = nullptr;
    unsigned watchdog_ms = 500, grace_ms = 5000;
    int c;
    while ((c = getopt(argc, argv, "n:w:g:u:o:")) != -1) {
        if (c == 'n') nbeds = atoi(optarg);
        else if (c == 'w') watchdog_ms = static_cast<unsigned>(atoi(optarg));
        else if (c == 'g') grace_ms = static_cast<unsigned>(atoi(optarg));
        else if (c == 'u') ctl_uid = atoi(optarg);
        else if (c == 'o') pin_path = optarg;
        else return 2;
    }
    plat::log_init("bw-nursecall");
    plat::trace_init("nursecall");
    std::string err;
    // Above the aggregator: the contact must follow its command immediately.
    if (!plat::set_fifo(72, err)) plat::logf(plat::LOG_WARN, "%s", err.c_str());

    RelayBank bank(nbeds, watchdog_ms, now_ns(), grace_ms);
    g_bank = &bank;

    // Contact lines: the writer thread opens them (and opens them again after a
    // driver restart), so a line driver that starts after this process, or
    // dies, never takes the relay down with it.
    if (pin_path) {
        if (nbeds > kMaxPins || !strstr(pin_path, "%d")) {
            plat::logf(plat::LOG_ERROR, "-o needs a path with %%d and at most %d beds", kMaxPins);
            return 1;
        }
        sem_init(&g_pin_sem, 0, 0);
        for (int b = 1; b <= nbeds; ++b) {
            char path[256];
            snprintf(path, sizeof path, pin_path, b);
            g_pin_path[b] = path;
            g_want[b] = bank.contact(b) ? 1 : 0;
        }
        g_npins = nbeds;
        pthread_t pt;
        const int prc = pthread_create(&pt, nullptr, pin_main, nullptr);
        if (prc != EOK) {
            plat::logf(plat::LOG_ERROR, "contact writer thread: %s: refusing to run", strerror(prc));
            return 1;
        }
        plat::logf(plat::LOG_INFO, "contact lines: %s (beds 1-%d)", pin_path, nbeds);
    }

    dispatch_t* dpp = dispatch_create();
    if (!dpp) {
        plat::logf(plat::LOG_ERROR, "dispatch_create: %s", strerror(errno));
        return 1;
    }
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_connect, _RESMGR_IO_NFUNCS, &g_io_status);
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_connect, _RESMGR_IO_NFUNCS, &g_io_ctl);
    g_io_status.read = io_read;
    g_io_status.close_ocb = io_close_ocb;
    g_io_ctl.devctl = io_devctl;

    iofunc_attr_init(&g_attr_status, S_IFCHR | 0444, nullptr, nullptr);
    iofunc_attr_init(&g_attr_ctl, S_IFCHR | 0600, nullptr, nullptr);
    g_attr_ctl.uid = static_cast<uid_t>(ctl_uid);  // only the aggregator's uid may open it

    if (resmgr_attach(dpp, &rattr, plat::kNurseCallStatus, _FTYPE_ANY, 0, &g_connect, &g_io_status, &g_attr_status) == -1 ||
        resmgr_attach(dpp, &rattr, plat::kNurseCallCtl, _FTYPE_ANY, 0, &g_connect, &g_io_ctl, &g_attr_ctl) == -1) {
        plat::logf(plat::LOG_ERROR, "resmgr_attach: %s", strerror(errno));
        return 1;
    }

    // The watchdog thread. This is the one thing this process exists for,
    // so it is checked: no watchdog, no relay (SLM logs the exit and restarts us).
    pthread_t wd;
    const int wrc = pthread_create(&wd, nullptr, watchdog_main, nullptr);
    if (wrc != EOK) {
        plat::logf(plat::LOG_ERROR, "watchdog thread: %s: refusing to run", strerror(wrc));
        return 1;
    }

    plat::logf(plat::LOG_INFO, "%d contacts on /dev/nursecall, watchdog %u ms", bank.nbeds(), watchdog_ms);
    dispatch_context_t* ctp = dispatch_context_alloc(dpp);
    if (!ctp) {
        plat::logf(plat::LOG_ERROR, "dispatch_context_alloc: %s", strerror(errno));
        return 1;
    }
    for (;;) {
        if (dispatch_block(ctp) == nullptr) continue;
        dispatch_handler(ctp);
    }
}
