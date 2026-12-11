#include "relay_bank.hpp"

#include <cstdio>
#include <cstring>

namespace bw {

RelayBank::RelayBank(int nbeds, uint32_t watchdog_ms, uint64_t start_ns, uint32_t boot_grace_ms)
    : nbeds_(nbeds < 1 ? 1 : (nbeds > kMaxBeds ? kMaxBeds : nbeds)),
      watchdog_ms_(watchdog_ms),
      start_ns_(start_ns),
      boot_grace_ms_(boot_grace_ms < watchdog_ms ? watchdog_ms : boot_grace_ms) {}

bool RelayBank::contact(int bed) const {
    if (bed < 1 || bed > nbeds_) return false;
    return failsafe_ || commanded_[bed - 1] != CallKind::None;
}

CallKind RelayBank::kind(int bed) const {
    if (bed < 1 || bed > nbeds_) return CallKind::None;
    if (failsafe_) return CallKind::MonitorLost;
    return commanded_[bed - 1];
}

uint64_t RelayBank::asserted_ns(int bed) const {
    if (bed < 1 || bed > nbeds_) return 0;
    return asserted_ns_[bed - 1];
}

bool RelayBank::set(int bed, CallKind k, uint64_t now) {
    if (bed < 1 || bed > nbeds_) return false;
    const bool before = contact(bed);
    const CallKind prev = commanded_[bed - 1];
    commanded_[bed - 1] = k;
    if (k != CallKind::None && (prev == CallKind::None || static_cast<int>(k) > static_cast<int>(prev)))
        asserted_ns_[bed - 1] = now;
    return contact(bed) != before;
}

bool RelayBank::kick(uint64_t now) {
    const bool was = failsafe_;
    last_kick_ns_ = now;
    kicked_ = true;
    failsafe_ = false;
    return was;
}

void RelayBank::force_failsafe(uint64_t now) {
    if (failsafe_) return;
    failsafe_ = true;
    for (int b = 0; b < nbeds_; ++b) asserted_ns_[b] = now;
}

bool RelayBank::check_watchdog(uint64_t now) {
    if (failsafe_) return false;
    const bool expired = kicked_ ? now - last_kick_ns_ >= static_cast<uint64_t>(watchdog_ms_) * 1000000ull
                                 : now >= start_ns_ && now - start_ns_ >= static_cast<uint64_t>(boot_grace_ms_) * 1000000ull;
    if (expired) {
        failsafe_ = true;
        for (int b = 0; b < nbeds_; ++b) asserted_ns_[b] = now;
        return true;
    }
    return false;
}

NcState RelayBank::state() const {
    NcState s;
    std::memset(&s, 0, sizeof s);
    s.nbeds = static_cast<uint8_t>(nbeds_);
    s.failsafe = failsafe_ ? 1 : 0;
    s.watchdog_ms = watchdog_ms_;
    s.booting = kicked_ ? 0 : 1;
    for (int b = 1; b <= nbeds_; ++b) {
        s.contact[b - 1] = contact(b) ? 1 : 0;
        s.kind[b - 1] = static_cast<uint8_t>(kind(b));
        s.commanded[b - 1] = static_cast<uint8_t>(commanded_[b - 1]);
        s.asserted_ns[b - 1] = asserted_ns_[b - 1];
    }
    return s;
}

std::string RelayBank::status_text(uint64_t now) const {
    std::string out;
    char line[128];
    std::snprintf(line, sizeof line, "nursecall: %d beds, watchdog %u ms, %s\n", nbeds_, watchdog_ms_,
                  failsafe_ ? (kicked_ ? "FAIL-SAFE: controller silent, all contacts closed"
                                       : "FAIL-SAFE: controller never started, all contacts closed")
                            : (kicked_ ? "controller alive" : "waiting for controller (boot grace)"));
    out += line;
    for (int b = 1; b <= nbeds_; ++b) {
        const bool c = contact(b);
        const double age = c && asserted_ns_[b - 1] ? (now - asserted_ns_[b - 1]) / 1e9 : 0.0;
        std::snprintf(line, sizeof line, "bed %2d  %-6s  %-15s  %s\n", b, c ? "CLOSED" : "open",
                      call_name(kind(b)), c ? (std::to_string(static_cast<int>(age)) + " s").c_str() : "");
        out += line;
    }
    return out;
}

}  // namespace bw
