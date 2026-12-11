// RelayDriver + RelayPump + CallMux against an in-memory relay (the same
// RelayBank bw-nursecall runs), including a relay that hangs mid-request.
#include "doctest.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

#include "callmux.hpp"
#include "clock.hpp"
#include "relay_bank.hpp"
#include "relay_driver.hpp"
#include "relay_pump.hpp"

using namespace bw;

namespace {
constexpr uint64_t S = 1000000000ull;
constexpr uint64_t MS = 1000000ull;

// bw-nursecall in a box. `hang` makes the next request block after it has
// been received, the case a QNX REPLY timeout cannot release.
struct FakeRelay : RelayPort {
    RelayBank bank;
    uint64_t now = 0;
    bool up = true;
    std::mutex mu;
    std::condition_variable cv;
    bool hang = false;
    std::atomic<bool> hung{false};
    explicit FakeRelay(int n) : bank(n, 500, 0, 5000) {}

    bool open(std::string& err) override {
        if (!up) err = "no relay";
        conn = up;
        return up;
    }
    bool connected() const override { return conn; }
    void close() override { conn = false; }
    void maybe_hang() {
        std::unique_lock<std::mutex> lk(mu);
        if (!hang) return;
        hung = true;
        cv.wait(lk, [this] { return !hang; });
        hung = false;
    }
    bool set(const NcSet& s, NcState& out) override {
        maybe_hang();
        bank.set(s.bed, static_cast<CallKind>(s.kind), now);
        bank.kick(now);
        out = bank.state();
        return true;
    }
    bool kick() override {
        maybe_hang();
        bank.kick(now);
        return true;
    }
    bool get(NcState& out) override {
        maybe_hang();
        out = bank.state();
        return true;
    }
    void release() {
        std::lock_guard<std::mutex> lk(mu);
        hang = false;
        cv.notify_all();
    }
    bool conn = false;
};

std::vector<BedConfig> beds(int n) {
    std::vector<BedConfig> v;
    for (int i = 1; i <= n; ++i) {
        BedConfig c;
        c.bed = i;
        c.deadline_ms = 1000;
        c.startup_grace_s = 20;
        v.push_back(c);
    }
    return v;
}

BedReport fine(int bed, View v = View::Ok) {
    BedReport r;
    std::memset(&r, 0, sizeof r);
    init_header(r, MSG_BED_REPORT);
    r.bed = static_cast<uint8_t>(bed);
    r.stage = static_cast<uint8_t>(Stage::None);
    r.view = static_cast<uint8_t>(v);
    r.armed = 1;
    return r;
}

StaffMsg reset(int bed) {
    StaffMsg m{};
    init_header(m, MSG_STAFF_ACTION);
    m.bed = static_cast<uint8_t>(bed);
    m.action = static_cast<uint8_t>(StaffAction::Reset);
    return m;
}

// One aggregator tick, driver cycle run inline (deterministic).
void step(CallMux& mux, RelayPump& pump, RelayDriver& drv, FakeRelay& relay, uint64_t t) {
    relay.now = t;
    pump.pump(t);
    pump.apply(mux.tick(t));
    drv.cycle(t);
    pump.pump(t);
}
}  // namespace

TEST_CASE("a restarted aggregator reconciles every contact, system calls included (review N4)") {
    // The reviewer's live probe: the relay shows bed 1 CAN'T SEE and bed 2
    // MONITOR SILENT when the aggregator is killed; both eyes then report fine.
    FakeRelay relay(2);
    relay.bank.kick(0);
    relay.bank.set(1, CallKind::CantSee, 0);
    relay.bank.set(2, CallKind::MonitorLost, 0);
    relay.bank.check_watchdog(2 * S);  // the old aggregator is gone: fail-safe
    REQUIRE(relay.bank.failsafe());

    CallMux mux(beds(2), 3 * S);
    RelayDriver drv(relay, 100);
    RelayPump pump(mux, drv, 500);
    step(mux, pump, drv, relay, 3 * S);  // first answer: adopted
    CHECK(pump.adopted());
    CHECK(mux.restarted());
    CHECK(relay.bank.failsafe());  // held closed until every bed is known again

    uint64_t t = 3 * S + 200 * MS;
    pump.apply(mux.on_report(fine(1), t));
    pump.apply(mux.on_report(fine(2), t));
    for (; t < 6 * S; t += 100 * MS) {
        pump.apply(mux.on_report(fine(1), t));
        pump.apply(mux.on_report(fine(2), t));
        step(mux, pump, drv, relay, t);
    }
    CHECK_FALSE(relay.bank.failsafe());
    // Bed 1: the eye sees fine, so the CAN'T SEE contact is open again.
    CHECK_FALSE(relay.bank.contact(1));
    CHECK(mux.call(1) == CallKind::None);
    // Bed 2: nobody watched it while the aggregator was down. The board says
    // so, and the relay agrees with the board.
    CHECK(mux.call(2) == CallKind::MonitorLost);
    CHECK(relay.bank.contact(2));
    CHECK(mux.snapshot(t).tiles[1].relay_differs == 0);
    // "Clear call" opens it.
    pump.apply(mux.on_staff(reset(2), t));
    drv.cycle(t);
    CHECK_FALSE(relay.bank.contact(2));
    // Board and relay agree on every bed.
    step(mux, pump, drv, relay, t + 100 * MS);
    for (int b = 1; b <= 2; ++b) CHECK(static_cast<CallKind>(relay.bank.state().kind[b - 1]) == mux.call(b));
}

TEST_CASE("a restarted relay (all contacts open) is driven back to the calls") {
    FakeRelay relay(2);
    CallMux mux(beds(2), 0);
    RelayDriver drv(relay, 100);
    RelayPump pump(mux, drv, 500);
    step(mux, pump, drv, relay, 0);
    BedReport r = fine(1);
    r.stage = static_cast<uint8_t>(Stage::Exit);
    pump.apply(mux.on_report(r, 100 * MS));
    drv.cycle(100 * MS);
    CHECK(relay.bank.contact(1));
    relay.bank = RelayBank(2, 500, 200 * MS, 5000);  // bw-nursecall restarted by SLM
    step(mux, pump, drv, relay, 300 * MS);
    CHECK(relay.bank.contact(1));
}

TEST_CASE("nothing is sent before the relay's state has been read and adopted") {
    FakeRelay relay(1);
    relay.bank.kick(0);
    relay.bank.set(1, CallKind::Exit, 0);
    CallMux mux(beds(1), 0);
    RelayDriver drv(relay, 100);
    RelayPump pump(mux, drv, 500);
    pump.apply(mux.on_report(fine(1), 10 * MS));  // the new aggregator thinks bed 1 is quiet
    drv.cycle(20 * MS);
    CHECK(relay.bank.contact(1));  // the old call was not overwritten
    pump.pump(25 * MS);            // adopts; the driver may run before the next tick
    drv.cycle(25 * MS);
    CHECK(relay.bank.contact(1));  // ...and still is not, not even for one cycle
    step(mux, pump, drv, relay, 30 * MS);
    CHECK(mux.call(1) == CallKind::Exit);
    CHECK(relay.bank.contact(1));
}

TEST_CASE("a relay that hangs mid-request cannot stall the aggregator's decisions (review Q1)") {
    FakeRelay relay(2);
    CallMux mux(beds(2), now_ns());
    RelayDriver drv(relay, 20);
    RelayPump pump(mux, drv, 200);
    drv.start();
    // Let the driver adopt and run a few cycles.
    for (int i = 0; i < 50 && !pump.adopted(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        pump.pump(now_ns());
    }
    REQUIRE(pump.adopted());
    pump.apply(mux.on_report(fine(1), now_ns()));
    pump.apply(mux.on_report(fine(2), now_ns()));

    {
        std::lock_guard<std::mutex> lk(relay.mu);
        relay.hang = true;  // the relay receives the next request and never answers
    }
    for (int i = 0; i < 100 && !relay.hung; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(relay.hung);

    // Bed 2's eye goes silent. The deadline decision, the board snapshot and
    // the relay bookkeeping all complete at once, with the driver stuck.
    const uint64_t t0 = now_ns();
    const uint64_t later = t0 + 1500 * MS;
    auto cmds = mux.on_deadline(2, later);
    pump.apply(cmds);
    pump.pump(later);
    BoardSnapshot snap = mux.snapshot(later);
    const uint64_t took = now_ns() - t0;
    CHECK(took < 50 * MS);
    REQUIRE(cmds.size() == 1);
    CHECK(cmds[0].kind == CallKind::MonitorLost);
    CHECK(snap.relay_fault == 1);  // the board says the relay is not answering

    relay.release();
    // Once it answers again, the contact follows the call.
    bool closed = false;
    for (int i = 0; i < 100 && !closed; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        pump.pump(now_ns());
        std::lock_guard<std::mutex> lk(relay.mu);
        closed = relay.bank.contact(2);
    }
    CHECK(closed);
    for (int i = 0; i < 50 && pump.fault(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        pump.pump(now_ns());
    }
    CHECK_FALSE(pump.fault());
    drv.stop();
}
