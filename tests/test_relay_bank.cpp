#include "doctest.h"

#include "relay_bank.hpp"

using namespace bw;

namespace {
constexpr uint64_t MS = 1000000ull;
}

TEST_CASE("contacts close on a call and open when it clears") {
    RelayBank r(4, 500);
    r.kick(0);
    CHECK(r.set(2, CallKind::PreExit, 10 * MS));
    CHECK(r.contact(2));
    CHECK_FALSE(r.contact(1));
    CHECK(r.asserted_ns(2) == 10 * MS);
    // Escalation keeps the contact closed (no physical change) but restamps.
    CHECK_FALSE(r.set(2, CallKind::Exit, 20 * MS));
    CHECK(r.asserted_ns(2) == 20 * MS);
    CHECK(r.set(2, CallKind::None, 30 * MS));
    CHECK_FALSE(r.contact(2));
}

TEST_CASE("the watchdog closes every contact when the controller goes silent") {
    RelayBank r(3, 500);
    r.kick(0);
    CHECK_FALSE(r.check_watchdog(499 * MS));
    CHECK(r.check_watchdog(500 * MS));
    CHECK(r.failsafe());
    for (int b = 1; b <= 3; ++b) {
        CHECK(r.contact(b));
        CHECK(r.kind(b) == CallKind::MonitorLost);
    }
    CHECK_FALSE(r.check_watchdog(600 * MS));  // only reports the transition once
    // Controller comes back: commanded state restored.
    r.set(1, CallKind::Exit, 700 * MS);
    r.kick(700 * MS);
    CHECK_FALSE(r.failsafe());
    CHECK(r.contact(1));
    CHECK_FALSE(r.contact(2));
}

TEST_CASE("out-of-range beds are refused") {
    RelayBank r(2, 500);
    CHECK_FALSE(r.set(0, CallKind::Exit, 0));
    CHECK_FALSE(r.set(3, CallKind::Exit, 0));
    CHECK_FALSE(r.contact(3));
}

TEST_CASE("status text names every bed") {
    RelayBank r(2, 500);
    r.kick(0);
    r.set(2, CallKind::Fall, 0);
    const std::string s = r.status_text(3000 * MS);
    CHECK(s.find("bed  1  open") != std::string::npos);
    CHECK(s.find("bed  2  CLOSED  ON THE FLOOR") != std::string::npos);
}

TEST_CASE("a controller that never starts fails safe after the boot grace (review probe 8)") {
    RelayBank r(4, 500, 1000 * MS, 5000);
    CHECK_FALSE(r.check_watchdog(1000 * MS));
    CHECK_FALSE(r.check_watchdog(5999 * MS));
    CHECK(r.state().booting == 1);
    CHECK(r.check_watchdog(6000 * MS));
    CHECK(r.failsafe());
    for (int b = 1; b <= 4; ++b) CHECK(r.contact(b));
    CHECK(r.status_text(7000 * MS).find("never started") != std::string::npos);
    // The controller finally arrives: fail-safe clears.
    r.kick(8000 * MS);
    CHECK_FALSE(r.failsafe());
    CHECK(r.state().booting == 0);
    CHECK_FALSE(r.contact(1));
}

TEST_CASE("the boot grace is never shorter than the watchdog") {
    RelayBank r(1, 2000, 0, 100);
    CHECK_FALSE(r.check_watchdog(1999 * MS));
    CHECK(r.check_watchdog(2000 * MS));
}

TEST_CASE("state carries the commanded kinds underneath a fail-safe") {
    RelayBank r(2, 500);
    r.kick(0);
    r.set(2, CallKind::Exit, 10 * MS);
    r.check_watchdog(600 * MS);
    const NcState s = r.state();
    CHECK(s.failsafe == 1);
    CHECK(s.kind[0] == static_cast<uint8_t>(CallKind::MonitorLost));
    CHECK(s.commanded[0] == static_cast<uint8_t>(CallKind::None));
    CHECK(s.commanded[1] == static_cast<uint8_t>(CallKind::Exit));
}

TEST_CASE("leaving fail-safe tells the caller to re-drive every contact (review Q4)") {
    RelayBank r(3, 500);
    CHECK_FALSE(r.kick(0));
    r.set(1, CallKind::Exit, 10 * MS);
    CHECK(r.check_watchdog(600 * MS));
    r.set(1, CallKind::None, 700 * MS);  // commanded open while every contact is forced closed
    CHECK(r.contact(1));
    CHECK(r.kick(800 * MS));  // the transition: the resource manager drives all beds now
    CHECK_FALSE(r.contact(1));
    CHECK_FALSE(r.kick(900 * MS));
    r.force_failsafe(950 * MS);
    CHECK(r.failsafe());
    CHECK(r.contact(2));
}
