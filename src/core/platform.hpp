// The thin seam between the portable core and the operating system.
//
// Implemented twice:
//   src/qnx/   name_open()+MsgSend() to the aggregator, open()+devctl() on
//              /dev/nursecall/ctl, TraceEvent() user events for tracelogger,
//              slog2 for logs, pthread_setschedparam(SCHED_FIFO) for priority.
//   src/host/  the same calls over AF_UNIX SOCK_SEQPACKET (one request, one
//              reply, like MsgSend), a CSV trace file, and stderr. It exists
//              so the whole ward runs end to end on a Linux machine for tests.
//
// The two servers (aggregator, nurse-call resource manager) are not behind
// this seam: each has its own main per OS, because a QNX resource manager and
// a MsgReceive() loop with timer pulses are the point of the QNX build.
#pragma once

#include <cstdint>
#include <string>

#include "protocol.hpp"
#include "relay_driver.hpp"

namespace bw::plat {

// Name the aggregator registers with name_attach() (QNX) or its socket (host).
constexpr const char* kCallmuxName = "bedwatch-callmux";
// Resource manager paths.
constexpr const char* kNurseCallCtl = "/dev/nursecall/ctl";
constexpr const char* kNurseCallStatus = "/dev/nursecall/status";

// ---- tracing: one user event per pipeline stage -----------------------------
// On QNX these are TraceEvent(_NTO_TRACE_INSERTUSRSTREVENT, id, "...") and
// show up in tracelogger .kev files; tools/call_latency.py pairs them up.
enum TraceId : int {
    TR_FRAME = 700,          // eye: frame arrived from the camera
    TR_POSE = 701,           // eye: pose inference done
    TR_REPORT_SENT = 702,    // eye: report handed to MsgSend
    TR_REPORT_RX = 703,      // callmux: report received
    TR_RELAY_CMD = 704,      // callmux: devctl to /dev/nursecall issued
    TR_RELAY_ASSERTED = 705, // nursecall: contact state changed
    TR_DEADLINE = 706,       // callmux: a bed's deadline timer fired
    TR_FAILSAFE = 707,       // nursecall: watchdog expired
};
void trace_init(const char* process);
// bed, seq and the capture time are embedded in the string so the host can
// pair events across processes without pids.
void trace(int id, int bed, uint32_t seq, uint64_t t_capture_ns, const char* text = "");

// ---- logging -------------------------------------------------------------------
enum Severity { LOG_ERROR = 2, LOG_WARN = 4, LOG_INFO = 5, LOG_DEBUG = 7 };
void log_init(const char* process);
void logf(int severity, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

// ---- scheduling -----------------------------------------------------------------
// SCHED_FIFO at `priority` for the calling thread. Returns false (with the
// reason) if the OS refused; callers log it and carry on.
bool set_fifo(int priority, std::string& err);

// ---- aggregator client ---------------------------------------------------------
class CallmuxLink {
public:
    ~CallmuxLink();
    CallmuxLink(const CallmuxLink&) = delete;
    CallmuxLink& operator=(const CallmuxLink&) = delete;

    // Every request (and the connect) gives up after timeout_ms: a stopped or
    // wedged aggregator must not freeze its clients. QNX: TimerTimeout() on
    // SEND|REPLY; host: poll().
    explicit CallmuxLink(int timeout_ms) : timeout_ms_(timeout_ms) {}
    bool open(std::string& err);
    bool connected() const { return h_ >= 0; }
    void close();
    // Each is one synchronous request/reply. False = the aggregator is gone
    // (or refused the request, or did not answer in time).
    bool report(const BedReport& r, uint32_t* ack_flags = nullptr);
    bool hello(const EyeHello& h, EyeWelcome* welcome);
    bool view_ref(const ViewRef& v);
    bool board(BoardSnapshot& out);
    bool staff(const StaffMsg& m);

private:
    bool roundtrip(const void* req, size_t n, void* reply, size_t rn);
    int h_ = -1;  // QNX: connection id from name_open(); host: socket fd
    int timeout_ms_ = 1000;
};

// ---- /dev/nursecall client (the aggregator is the only legitimate one) -------------
// In bw-callmux only RelayDriver's thread calls it (src/core/relay_driver.hpp).
class RelayLink : public RelayPort {
public:
    explicit RelayLink(int timeout_ms) : timeout_ms_(timeout_ms) {}
    ~RelayLink() override;
    RelayLink(const RelayLink&) = delete;
    RelayLink& operator=(const RelayLink&) = delete;

    bool open(std::string& err) override;
    bool connected() const override { return fd_ >= 0; }
    void close() override;
    bool set(const NcSet& s, NcState& out) override;
    bool kick() override;
    bool get(NcState& out) override;

private:
    int fd_ = -1;
    int timeout_ms_ = 250;
};

// The relay's own status text (`cat /dev/nursecall/status`), read with a
// time limit. For screens that must say something when the aggregator is gone.
bool relay_status(std::string& out, int timeout_ms);

}  // namespace bw::plat
