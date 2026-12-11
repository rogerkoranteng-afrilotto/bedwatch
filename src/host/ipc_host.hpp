// Host adapter only. AF_UNIX SOCK_SEQPACKET stands in for QNX channels:
// message boundaries are kept, and every request gets exactly one reply, which
// is the MsgSend()/MsgReceive()/MsgReply() shape the QNX build uses.
#pragma once

#include <cstdint>
#include <string>

#include "protocol.hpp"

namespace bw::host {

std::string rundir();  // $BW_RUNDIR, else /tmp/bedwatch-<uid>; created 0700
std::string sock_path(const std::string& name);
int listen_seqpacket(const std::string& name, std::string& err);
int connect_seqpacket(const std::string& name, std::string& err);
// Blocking send + receive of one reply, with a timeout. Returns reply bytes or -1.
long roundtrip(int fd, const void* req, size_t n, void* reply, size_t rn, int timeout_ms);

// What devctl() on /dev/nursecall/ctl becomes on the host.
constexpr uint16_t MSG_HOST_NC = 0x0310;
struct HostNcMsg {
    MsgHeader hdr;
    int32_t cmd;  // kNcCmdSet / kNcCmdKick / kNcCmdGet
    int32_t pad;
    NcSet set;
};

}  // namespace bw::host
