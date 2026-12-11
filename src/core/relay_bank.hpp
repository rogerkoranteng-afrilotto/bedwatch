// The nurse-call contact outputs, as the resource manager /dev/nursecall owns them.
//
// A ward nurse-call system takes a bed-exit alarm as a dry contact per bed: the
// contact closes, the corridor dome light over the door comes on, the station
// annunciates. This class is that bank of contacts plus the one rule a relay
// board must enforce on its own: if whoever drives it stops talking (the
// aggregator crashed, hung, or was starved), every contact closes. A silent
// controller must look like a call, never like a quiet ward.
#pragma once

#include <cstdint>
#include <string>

#include "protocol.hpp"

namespace bw {

class RelayBank {
public:
    // The watchdog runs from construction: if no controller kicks within
    // boot_grace_ms of start_ns, the bank fails safe exactly as it would if
    // a running controller went quiet. A controller that never starts is as
    // dangerous as one that died.
    RelayBank(int nbeds, uint32_t watchdog_ms, uint64_t start_ns = 0, uint32_t boot_grace_ms = 5000);

    // Command one bed's contact. Returns true if the physical contact changed.
    bool set(int bed, CallKind kind, uint64_t now_ns);
    // The aggregator is alive. Leaving fail-safe restores the commanded state:
    // returns true on that transition, and the caller must then drive every
    // contact again (contact(bed) for each), not only the one it was setting.
    bool kick(uint64_t now_ns);
    // Enter fail-safe now, as if the watchdog had expired (the resource
    // manager's watchdog thread found the handler wedged).
    void force_failsafe(uint64_t now_ns);
    // Call periodically. Returns true on the transition into fail-safe.
    bool check_watchdog(uint64_t now_ns);

    bool contact(int bed) const;      // what the relay is physically doing
    CallKind kind(int bed) const;     // why
    bool failsafe() const { return failsafe_; }
    int nbeds() const { return nbeds_; }
    uint32_t watchdog_ms() const { return watchdog_ms_; }
    uint64_t asserted_ns(int bed) const;

    NcState state() const;
    // Human-readable table: what `cat /dev/nursecall/status` prints.
    std::string status_text(uint64_t now_ns) const;

private:
    int nbeds_;
    uint32_t watchdog_ms_;
    uint64_t start_ns_;
    uint32_t boot_grace_ms_;
    uint64_t last_kick_ns_ = 0;
    bool kicked_ = false;
    bool failsafe_ = false;
    CallKind commanded_[kMaxBeds] = {};
    uint64_t asserted_ns_[kMaxBeds] = {};
};

}  // namespace bw
