#include "ipc_host.hpp"

#include <errno.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "platform.hpp"

namespace bw::host {

std::string rundir() {
    const char* env = std::getenv("BW_RUNDIR");
    std::string d = env && *env ? env : "/tmp/bedwatch-" + std::to_string(getuid());
    mkdir(d.c_str(), 0700);
    return d;
}

std::string sock_path(const std::string& name) { return rundir() + "/" + name + ".sock"; }

static bool make_addr(const std::string& name, sockaddr_un& a, std::string& err) {
    std::memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    const std::string p = sock_path(name);
    if (p.size() >= sizeof a.sun_path) {
        err = "socket path too long: " + p;
        return false;
    }
    std::memcpy(a.sun_path, p.c_str(), p.size() + 1);
    return true;
}

int listen_seqpacket(const std::string& name, std::string& err) {
    sockaddr_un a;
    if (!make_addr(name, a, err)) return -1;
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) { err = std::strerror(errno); return -1; }
    unlink(a.sun_path);
    if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) < 0 || listen(fd, 32) < 0) {
        err = std::string("bind/listen ") + a.sun_path + ": " + std::strerror(errno);
        ::close(fd);
        return -1;
    }
    return fd;
}

int connect_seqpacket(const std::string& name, std::string& err) {
    sockaddr_un a;
    if (!make_addr(name, a, err)) return -1;
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) { err = std::strerror(errno); return -1; }
    if (connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) {
        err = std::string("connect ") + a.sun_path + ": " + std::strerror(errno);
        ::close(fd);
        return -1;
    }
    return fd;
}

long roundtrip(int fd, const void* req, size_t n, void* reply, size_t rn, int timeout_ms) {
    if (send(fd, req, n, MSG_NOSIGNAL) != static_cast<ssize_t>(n)) return -1;
    pollfd p{fd, POLLIN, 0};
    if (poll(&p, 1, timeout_ms) <= 0) return -1;
    const ssize_t got = recv(fd, reply, rn, 0);
    return got <= 0 ? -1 : got;
}

}  // namespace bw::host

namespace bw::plat {

using namespace bw::host;

CallmuxLink::~CallmuxLink() { close(); }
void CallmuxLink::close() {
    if (h_ >= 0) ::close(h_);
    h_ = -1;
}
bool CallmuxLink::open(std::string& err) {
    close();
    h_ = connect_seqpacket(kCallmuxName, err);
    return h_ >= 0;
}
bool CallmuxLink::roundtrip(const void* req, size_t n, void* reply, size_t rn) {
    if (h_ < 0) return false;
    if (host::roundtrip(h_, req, n, reply, rn, timeout_ms_) < 0) {
        close();
        return false;
    }
    return true;
}
bool CallmuxLink::report(const BedReport& r, uint32_t* ack_flags) {
    EyeAck ack{-1, 0};
    if (!roundtrip(&r, sizeof r, &ack, sizeof ack) || ack.status != 0) {
        close();
        return false;
    }
    if (ack_flags) *ack_flags = ack.flags;
    return true;
}
bool CallmuxLink::hello(const EyeHello& h, EyeWelcome* w) {
    static EyeWelcome buf;
    EyeWelcome* out = w ? w : &buf;
    std::memset(out, 0, sizeof *out);
    // A refusal comes back as a 4-byte status, a welcome as the whole struct.
    if (h_ < 0) return false;
    const long got = host::roundtrip(h_, &h, sizeof h, out, sizeof *out, timeout_ms_);
    if (got != static_cast<long>(sizeof *out) || out->hdr.type != MSG_EYE_HELLO) {
        close();
        return false;
    }
    return true;
}
bool CallmuxLink::view_ref(const ViewRef& v) {
    int32_t status = -1;
    return roundtrip(&v, sizeof v, &status, sizeof status) && status == 0;
}
bool CallmuxLink::staff(const StaffMsg& m) {
    int32_t status = -1;
    return roundtrip(&m, sizeof m, &status, sizeof status) && status == 0;
}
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
    fd_ = connect_seqpacket("nursecall", err);
    return fd_ >= 0;
}
static bool nc(int& fd, int timeout_ms, int cmd, const NcSet* s, NcState* out) {
    if (fd < 0) return false;
    HostNcMsg m{};
    m.hdr = {MSG_HOST_NC, 0, sizeof m};
    m.cmd = cmd;
    if (s) m.set = *s;
    NcState st{};
    if (host::roundtrip(fd, &m, sizeof m, &st, sizeof st, timeout_ms) != static_cast<long>(sizeof st)) {
        ::close(fd);
        fd = -1;
        return false;
    }
    if (out) *out = st;
    return true;
}
bool relay_status(std::string& out, int) {
    // The host relay mirrors its status table to a file (nursecall_host.cpp).
    FILE* f = std::fopen((rundir() + "/nursecall.status").c_str(), "r");
    if (!f) return false;
    char buf[2048];
    const size_t n = std::fread(buf, 1, sizeof buf, f);
    std::fclose(f);
    out.assign(buf, n);
    return n > 0;
}

bool RelayLink::set(const NcSet& s, NcState& out) { return nc(fd_, timeout_ms_, kNcCmdSet, &s, &out); }
bool RelayLink::kick() { return nc(fd_, timeout_ms_, kNcCmdKick, nullptr, nullptr); }
bool RelayLink::get(NcState& out) { return nc(fd_, timeout_ms_, kNcCmdGet, nullptr, &out); }

}  // namespace bw::plat
