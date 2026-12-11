// QNX side of platform.hpp: native message passing to the aggregator and
// devctl() to the nurse-call resource manager.
//
// Nothing here may block for ever. A stopped bw-callmux must not freeze an
// eye (HAM would kill it for a missed heartbeat) or the board, and a stopped
// bw-nursecall must not freeze the aggregator that owns every bed's deadline.
//   - MsgSend(): TimerTimeout(_NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY) right
//     before the call. TimerTimeout() is documented only for the calls in its
//     table, and devctl() is not one of them, so the relay commands are built
//     as the _IO_DEVCTL message (io_devctl_t, as iofunc_devctl() documents it)
//     and sent with MsgSendv() directly.
//   - What a timeout cannot do: bw-nursecall's channel, like every resource
//     manager's, carries _NTO_CHF_UNBLOCK, so once it has *received* a
//     devctl, an expired REPLY timeout only sends it an unblock pulse and the
//     client stays blocked until it replies. The timeout covers a relay that
//     is stopped or busy before receiving. A relay that wedges after receiving
//     is why bw-callmux talks to it only from its RelayDriver thread, never
//     from its deadline thread. bw-callmux's own channel has no
//     _NTO_CHF_UNBLOCK (callmux_qnx.cpp), so an eye's or the board's REPLY
//     timeout releases it even when the aggregator is stopped mid-message.
//   - name_open() and open(): several kernel calls (path resolution, then the
//     connect message), so TimerTimeout cannot cover them. A per-thread timer
//     signal (SIGEV_SIGNAL_THREAD) interrupts whichever one is blocked, and it
//     returns EINTR.
// On target (evidence/guest/s3-run2): with bw-nursecall SIGSTOPped, the driver's
// sends time out SEND-blocked and the board shows a relay fault; after SIGCONT
// every contact follows the board again 0.16 s later.
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

#include <cstring>

#include "nursecall_dcmd.h"
#include "platform.hpp"

namespace bw::plat {

namespace {

void set_timeout(int ms) {
    uint64_t ns = static_cast<uint64_t>(ms) * 1000000ull;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, nullptr, &ns, nullptr);
}

// devctl() as one MsgSendv() that TimerTimeout is documented to cover.
// `data` is sent and the reply's data lands back in it. Returns EOK or errno.
int devctl_timed(int fd, unsigned dcmd, void* data, size_t nbytes, int timeout_ms) {
    io_devctl_t msg;
    std::memset(&msg, 0, sizeof msg);
    msg.i.type = _IO_DEVCTL;
    msg.i.combine_len = sizeof msg.i;
    msg.i.dcmd = static_cast<int32_t>(dcmd);
    msg.i.nbytes = static_cast<uint32_t>(nbytes);
    msg.i.zero = 0;
    io_devctl_t reply;
    iov_t siov[2], riov[2];
    SETIOV(&siov[0], &msg.i, sizeof msg.i);
    SETIOV(&siov[1], data, nbytes);
    SETIOV(&riov[0], &reply.o, sizeof reply.o);
    SETIOV(&riov[1], data, nbytes);
    const size_t parts = nbytes ? 2 : 1;
    set_timeout(timeout_ms);
    // A file descriptor is a connection id on QNX: MsgSendv() takes it as is.
    if (MsgSendv(fd, siov, parts, riov, parts) == -1) return errno;
    return EOK;
}

void on_guard(int) {}

// Interrupts this thread's blocking calls after ms (EINTR), for calls that
// TimerTimeout cannot cover. Scoped: the timer is gone when the guard is.
class Guard {
public:
    explicit Guard(int ms) {
        static bool installed = false;
        if (!installed) {
            struct sigaction sa;
            std::memset(&sa, 0, sizeof sa);
            sa.sa_handler = on_guard;  // no SA_RESTART: the blocked call returns EINTR
            sigemptyset(&sa.sa_mask);
            sigaction(SIGUSR2, &sa, nullptr);
            installed = true;
        }
        sigevent ev;
        SIGEV_SIGNAL_THREAD_INIT(&ev, SIGUSR2, 0, SI_MINAVAIL);
        if (timer_create(CLOCK_MONOTONIC, &ev, &timer_) == -1) return;
        armed_ = true;
        itimerspec its{};
        its.it_value.tv_sec = ms / 1000;
        its.it_value.tv_nsec = static_cast<long>(ms % 1000) * 1000000;
        timer_settime(timer_, 0, &its, nullptr);
    }
    ~Guard() {
        if (armed_) timer_delete(timer_);
    }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;

private:
    timer_t timer_{};
    bool armed_ = false;
};

}  // namespace

CallmuxLink::~CallmuxLink() { close(); }

void CallmuxLink::close() {
    if (h_ >= 0) name_close(h_);
    h_ = -1;
}

bool CallmuxLink::open(std::string& err) {
    close();
    // name_open() finds the channel the aggregator registered with
    // name_attach() and returns a connection id for MsgSend().
    {
        Guard g(timeout_ms_);
        h_ = name_open(kCallmuxName, 0);
    }
    if (h_ < 0) {
        err = std::string("name_open ") + kCallmuxName + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

bool CallmuxLink::roundtrip(const void* req, size_t n, void* reply, size_t rn) {
    if (h_ < 0) return false;
    // Synchronous send: this thread is blocked until the aggregator replies,
    // or until the timeout. The aggregator's channel is
    // _NTO_CHF_FIXED_PRIORITY, so our (low) priority is not lent to it.
    set_timeout(timeout_ms_);
    if (MsgSend(h_, req, n, reply, rn) == -1) {
        close();  // ETIMEDOUT, EPERM (refused), or the server is gone
        return false;
    }
    return true;
}

bool CallmuxLink::report(const BedReport& r, uint32_t* ack_flags) {
    EyeAck ack{-1, 0};
    if (!roundtrip(&r, sizeof r, &ack, sizeof ack) || ack.status != 0) return false;
    if (ack_flags) *ack_flags = ack.flags;
    return true;
}
bool CallmuxLink::hello(const EyeHello& h, EyeWelcome* w) {
    return roundtrip(&h, sizeof h, w, sizeof *w) && w->hdr.type == MSG_EYE_HELLO;
}
bool CallmuxLink::view_ref(const ViewRef& v) { return roundtrip(&v, sizeof v, nullptr, 0); }
bool CallmuxLink::staff(const StaffMsg& m) { return roundtrip(&m, sizeof m, nullptr, 0); }
bool CallmuxLink::board(BoardSnapshot& out) {
    MsgHeader q{MSG_BOARD_GET, 0, sizeof(MsgHeader)};
    return roundtrip(&q, sizeof q, &out, sizeof out) && out.hdr.type == MSG_BOARD_GET;
}

RelayLink::~RelayLink() { close(); }

void RelayLink::close() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
}

bool RelayLink::open(std::string& err) {
    close();
    {
        Guard g(timeout_ms_);
        fd_ = ::open(kNurseCallCtl, O_RDWR);
    }
    if (fd_ < 0) {
        err = std::string(kNurseCallCtl) + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

bool RelayLink::set(const NcSet& s, NcState& out) {
    if (fd_ < 0) return false;
    nc_devctl_u u;
    std::memset(&u, 0, sizeof u);
    u.set = s;
    const int rc = devctl_timed(fd_, DCMD_NC_SET, &u, sizeof u, timeout_ms_);
    if (rc != EOK) {  // ETIMEDOUT on a stopped relay
        close();
        return false;
    }
    out = u.state;
    return true;
}

bool RelayLink::kick() {
    if (fd_ < 0) return false;
    if (devctl_timed(fd_, DCMD_NC_KICK, nullptr, 0, timeout_ms_) != EOK) {
        close();
        return false;
    }
    return true;
}

bool RelayLink::get(NcState& out) {
    if (fd_ < 0) return false;
    if (devctl_timed(fd_, DCMD_NC_GET, &out, sizeof out, timeout_ms_) != EOK) {
        close();
        return false;
    }
    return true;
}

bool relay_status(std::string& out, int timeout_ms) {
    Guard g(timeout_ms);
    const int fd = ::open(kNurseCallStatus, O_RDONLY);
    if (fd < 0) return false;
    char buf[2048];
    const ssize_t n = ::read(fd, buf, sizeof buf);
    ::close(fd);
    if (n <= 0) return false;
    out.assign(buf, static_cast<size_t>(n));
    return true;
}

}  // namespace bw::plat
