// Drives /dev/nursecall from a thread of its own.
//
// The aggregator's main thread owns every bed's deadline. It must never wait
// on the relay: on QNX a resource manager's channel carries _NTO_CHF_UNBLOCK,
// so a client that is REPLY-blocked on it (the relay received the devctl and
// then wedged) is not released by a TimerTimeout; the kernel only sends the
// relay an unblock pulse that a wedged relay will never read. So the main
// thread only records what each contact should be (want(), a mutex and a
// condition variable, never a kernel call to the relay), and this driver's
// thread does the talking. A relay that hangs mid-request stalls this thread
// alone; the main thread sees the exchanges stop (view().last_ok_ns), keeps
// deciding, and the board says "relay not answering". The relay's own
// watchdog then sees no kicks and closes every contact.
//
// What the driver does each cycle (every period_ms, or at once on want()):
//   read the relay's state (DCMD_NC_GET) when it has none fresher,
//   send DCMD_NC_SET for every bed whose commanded kind differs from what
//   the aggregator wants (so a restarted aggregator, or a restarted relay,
//   converges on its own: nothing is "dirty", every cycle compares),
//   kick the watchdog, unless told to hold a fail-safe relay where it is.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "protocol.hpp"

namespace bw {

// The relay as the driver sees it. plat::RelayLink implements it on each OS;
// tests use a fake that can hang.
class RelayPort {
public:
    virtual ~RelayPort() = default;
    virtual bool open(std::string& err) = 0;
    virtual bool connected() const = 0;
    virtual void close() = 0;
    virtual bool set(const NcSet& s, NcState& out) = 0;
    virtual bool kick() = 0;
    virtual bool get(NcState& out) = 0;
};

class RelayDriver {
public:
    // period_ms: kick interval (well inside the relay's watchdog).
    // on_start runs first on the driver thread (QNX: set its priority).
    RelayDriver(RelayPort& port, uint32_t period_ms, std::function<void()> on_start = {});
    ~RelayDriver();
    RelayDriver(const RelayDriver&) = delete;
    RelayDriver& operator=(const RelayDriver&) = delete;

    void start();
    // Ask for the next cycle to stop (the thread may be stuck in a relay call;
    // the destructor waits for it).
    void stop();

    // What a bed's contact should be. Never blocks on the relay.
    void want(int bed, CallKind kind, uint64_t t_capture_ns);
    // While true, a relay that is in fail-safe is not kicked out of it: its
    // contacts stay closed until the aggregator knows every bed again.
    void hold_failsafe(bool hold);

    struct View {
        bool known = false;        // at least one exchange has succeeded
        uint64_t last_ok_ns = 0;   // CLOCK_MONOTONIC of the last answered request
        uint64_t busy_since_ns = 0;// a request is outstanding since then (0 = idle)
        NcState state{};           // the relay's state as last read
        NcState first{};           // the relay's state at the first read, before this
                                   // driver sent or kicked anything (what to adopt)
        std::vector<std::pair<int, uint64_t>> asserted;  // (bed, asserted_ns) since the last view
        std::string error;         // last failure, for the log
    };
    // A copy of what the driver last learned; clears `asserted`. Never blocks
    // on the relay.
    View take();

    // One cycle on the calling thread. For tests; start() runs it in a loop.
    void cycle(uint64_t now_ns);

private:
    void run();

    RelayPort& port_;
    uint32_t period_ms_;
    std::function<void()> on_start_;
    std::thread thread_;

    std::mutex mu_;
    std::condition_variable cv_;
    bool stop_ = false;
    bool poke_ = false;
    bool hold_ = false;
    bool have_want_[kMaxBeds] = {};
    CallKind want_[kMaxBeds] = {};
    uint64_t capture_[kMaxBeds] = {};
    View view_;
    // Driver-thread only.
    NcState st_{};
    bool st_fresh_ = false;
    uint64_t last_get_ns_ = 0;
};

}  // namespace bw
