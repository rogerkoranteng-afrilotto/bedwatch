// The aggregator's side of RelayDriver: called from its main (deadline)
// thread, never blocks on the relay.
//
//   apply(cmds)  CallMux decided: hand each contact to the driver at once
//   pump(now)    learn what the relay did, adopt its state the first time it
//                answers, raise or clear the board's relay fault, and decide
//                whether a relay in fail-safe may be kicked out of it yet
//
// Shared by the QNX and host servers so the restart and hang behaviour is
// the same code that the unit tests run.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "callmux.hpp"
#include "relay_driver.hpp"

namespace bw {

class RelayPump {
public:
    // stale_ms: no answered exchange for this long = relay fault.
    RelayPump(CallMux& mux, RelayDriver& driver, uint32_t stale_ms);

    void apply(const std::vector<RelayCmd>& cmds);
    // Returns lines for the log (adoption, fault raised / cleared).
    std::vector<std::string> pump(uint64_t now_ns);

    bool adopted() const { return adopted_; }
    bool fault() const { return fault_; }

private:
    CallMux& mux_;
    RelayDriver& driver_;
    uint32_t stale_ms_;
    bool adopted_ = false;
    bool fault_ = false;
};

}  // namespace bw
