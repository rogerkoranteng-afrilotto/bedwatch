#include "relay_pump.hpp"

#include <cstdio>

namespace bw {

RelayPump::RelayPump(CallMux& mux, RelayDriver& driver, uint32_t stale_ms)
    : mux_(mux), driver_(driver), stale_ms_(stale_ms) {
    // Until the relay's state has been read and adopted, a relay already in
    // fail-safe stays there: every contact closed is the safe answer to "the
    // aggregator does not know yet".
    driver_.hold_failsafe(true);
}

void RelayPump::apply(const std::vector<RelayCmd>& cmds) {
    // Before adoption nothing is sent: the relay's commanded state is the
    // only record of what the previous aggregator was calling, and it must be
    // read before it is overwritten. pump() sends every bed once adopted.
    if (!adopted_) return;
    for (const auto& c : cmds) driver_.want(c.bed, c.kind, c.t_capture_ns);
}

std::vector<std::string> RelayPump::pump(uint64_t now) {
    std::vector<std::string> log;
    char line[160];
    RelayDriver::View v = driver_.take();
    const bool was_adopted = adopted_;
    if (!adopted_ && v.known) {
        mux_.adopt(v.first, now);
        adopted_ = true;
        if (mux_.restarted()) {
            std::snprintf(line, sizeof line, "relay was already driven: aggregator restart, first-report grace %u ms",
                          mux_.nbeds() ? mux_.grace_ms(0) : 0);
            log.emplace_back(line);
        }
        for (int b = 1; b <= v.first.nbeds && b <= kMaxBeds; ++b) {
            const auto k = static_cast<CallKind>(v.first.commanded[b - 1]);
            if (k == CallKind::None) continue;
            std::snprintf(line, sizeof line, "bed %d: relay was calling %s at the restart; taken over (%s)", b,
                          call_name(k),
                          k == CallKind::MonitorLost ? "stays until cleared"
                          : k == CallKind::CantSee   ? "held until the eye reports"
                                                     : "latched until cleared");
            log.emplace_back(line);
        }
    }
    const bool adopted_now = adopted_ && !was_adopted;
    if (v.known) mux_.note_relay(v.state, now);
    for (const auto& a : v.asserted) mux_.note_asserted(a.first, a.second);

    const bool fault = !v.known || now - v.last_ok_ns > static_cast<uint64_t>(stale_ms_) * 1000000ull;
    if (fault != fault_) {
        if (fault)
            std::snprintf(line, sizeof line, "relay not answering%s%s: decisions continue, board shows a relay fault",
                          v.error.empty() ? "" : ": ", v.error.c_str());
        else
            std::snprintf(line, sizeof line, "relay answering: every contact follows the board again");
        log.emplace_back(line);
        fault_ = fault;
    }
    mux_.set_relay_fault(fault_);

    // On the round that adopts, CallMux has not settled the adopted state
    // yet (its calls still read None): the caller's next tick() does, and
    // apply() sends it. Sending call() now would open the adopted contacts.
    if (adopted_ && !adopted_now) {
        for (int i = 0; i < mux_.nbeds(); ++i) {
            const int bed = mux_.config(i).bed;
            driver_.want(bed, mux_.call(bed), 0);
        }
        driver_.hold_failsafe(mux_.restarted() && !mux_.all_known(now));
    }
    return log;
}

}  // namespace bw
