#include "doctest.h"

#include <cstring>

#include "callmux.hpp"

using namespace bw;

namespace {
constexpr uint64_t S = 1000000000ull;
constexpr uint64_t MS = 1000000ull;

std::vector<BedConfig> three_beds() {
    std::vector<BedConfig> v;
    for (int i = 1; i <= 3; ++i) {
        BedConfig c;
        c.bed = i;
        c.deadline_ms = 1000;
        c.startup_grace_s = 5;
        v.push_back(c);
    }
    return v;
}

BedReport report(int bed, Stage s, View v = View::Ok, uint64_t cap = 0) {
    BedReport r;
    std::memset(&r, 0, sizeof r);
    init_header(r, MSG_BED_REPORT);
    r.bed = static_cast<uint8_t>(bed);
    r.stage = static_cast<uint8_t>(s);
    r.view = static_cast<uint8_t>(v);
    r.armed = 1;
    r.t_capture_ns = cap;
    return r;
}

StaffMsg staff(int bed, StaffAction a, int value = 0) {
    StaffMsg m{};
    init_header(m, MSG_STAFF_ACTION);
    m.bed = static_cast<uint8_t>(bed);
    m.action = static_cast<uint8_t>(a);
    m.value = static_cast<uint8_t>(value);
    return m;
}
}  // namespace

TEST_CASE("sensitivity decides which stage calls") {
    CHECK(patient_call(Stage::Watch, Sensitivity::SitUp) == CallKind::Watch);
    CHECK(patient_call(Stage::Watch, Sensitivity::Edge) == CallKind::None);
    CHECK(patient_call(Stage::PreExit, Sensitivity::Edge) == CallKind::PreExit);
    CHECK(patient_call(Stage::PreExit, Sensitivity::Exit) == CallKind::None);
    CHECK(patient_call(Stage::Exit, Sensitivity::Exit) == CallKind::Exit);
    CHECK(patient_call(Stage::Fall, Sensitivity::Exit) == CallKind::Fall);
}

TEST_CASE("a pre-exit report raises a call and the relay command carries the frame time") {
    CallMux m(three_beds(), 0);
    auto cmds = m.on_report(report(2, Stage::PreExit, View::Ok, 123), 1 * S);
    REQUIRE(cmds.size() == 1);
    CHECK(cmds[0].bed == 2);
    CHECK(cmds[0].kind == CallKind::PreExit);
    CHECK(cmds[0].t_capture_ns == 123);
}

TEST_CASE("patient calls latch until staff reset, and a reset with the patient still up stays quiet") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::Exit), 1 * S);
    // Patient goes back to bed on their own: the call stays.
    auto c = m.on_report(report(1, Stage::None), 2 * S);
    CHECK(c.empty());
    CHECK(m.call(1) == CallKind::Exit);
    // Staff reset at the bedside clears it.
    m.on_report(report(1, Stage::PreExit), 3 * S);
    c = m.on_staff(staff(1, StaffAction::Reset), 4 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::None);
    // Still at the edge with the nurse there: no re-call.
    CHECK(m.on_report(report(1, Stage::PreExit), 5 * S).empty());
    // Lies back in bed, then out again: calls again.
    m.on_report(report(1, Stage::None), 6 * S);
    c = m.on_report(report(1, Stage::PreExit), 7 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::PreExit);
}

TEST_CASE("a fall calls even after a reset") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::Exit), 1 * S);
    m.on_staff(staff(1, StaffAction::Reset), 2 * S);
    auto c = m.on_report(report(1, Stage::Fall), 3 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::Fall);
}

TEST_CASE("a clear at the edge still calls when the patient stands (review probe 1)") {
    CallMux m(three_beds(), 0);
    uint64_t t = 1 * S;
    for (; t < 3 * S; t += 100 * MS) m.on_report(report(1, Stage::PreExit), t);
    CHECK(m.call(1) == CallKind::PreExit);
    m.on_staff(staff(1, StaffAction::Reset), t);
    // "Stay there, I'll be back": quiet while they stay on the edge...
    for (; t < 10 * S; t += 100 * MS) CHECK(m.on_report(report(1, Stage::PreExit), t).empty());
    // ...then they stand up and walk off.
    std::vector<RelayCmd> c;
    for (; t < 12 * S && c.empty(); t += 100 * MS) c = m.on_report(report(1, Stage::Exit), t);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::Exit);
}

TEST_CASE("a clear while standing holds while they stand, and resets when they lie back") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::Exit), 1 * S);
    m.on_staff(staff(1, StaffAction::Reset), 2 * S);
    CHECK(m.on_report(report(1, Stage::Exit), 3 * S).empty());   // walking with the nurse
    CHECK(m.on_report(report(1, Stage::PreExit), 4 * S).empty()); // sits on the edge
    // Stands again from the edge: that is further than the edge, so it calls.
    auto c = m.on_report(report(1, Stage::Exit), 5 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::Exit);
}

TEST_CASE("a clear with the patient at the edge holds until they lie back, then the edge calls again") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::PreExit), 1 * S);
    m.on_staff(staff(1, StaffAction::Reset), 2 * S);
    CHECK(m.on_report(report(1, Stage::PreExit), 3 * S).empty());
    m.on_report(report(1, Stage::None), 4 * S);
    auto c = m.on_report(report(1, Stage::PreExit), 5 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::PreExit);
}

TEST_CASE("a silent bed is an alarm: the deadline raises MonitorLost and a report clears it") {
    CallMux m(three_beds(), 0);
    m.on_report(report(3, Stage::None), 1 * S);
    // The timer fires early relative to the last report: ignored.
    CHECK(m.on_deadline(3, 1 * S + 500 * MS).empty());
    auto c = m.on_deadline(3, 2 * S + 1 * MS);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::MonitorLost);
    c = m.on_report(report(3, Stage::None), 3 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::None);
}

TEST_CASE("a latched exit survives the eye going silent and coming back") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::Exit), 1 * S);
    m.on_deadline(1, 3 * S);
    CHECK(m.call(1) == CallKind::Exit);  // exit outranks monitor-lost
    m.on_report(report(1, Stage::None), 4 * S);
    CHECK(m.call(1) == CallKind::Exit);
}

TEST_CASE("a bed that never reports calls once start-up grace is over") {
    CallMux m(three_beds(), 0);
    CHECK(m.tick(4 * S).empty());
    auto c = m.tick(6 * S);
    CHECK(c.size() == 3);
    CHECK(m.call(2) == CallKind::MonitorLost);
}

TEST_CASE("a bad view must persist before it calls, and clears when the view does") {
    CallMux m(three_beds(), 0);
    // Ten reports a second, all dark.
    uint64_t t = 1 * S;
    for (; t < 3 * S; t += 100 * MS) CHECK(m.on_report(report(1, Stage::None, View::Dark), t).empty());
    auto c = m.on_report(report(1, Stage::None, View::Dark), t);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::CantSee);
    // The view comes back: the call clears within the window.
    bool cleared = false;
    for (int i = 0; i < 20 && !cleared; ++i) {
        t += 100 * MS;
        c = m.on_report(report(1, Stage::None, View::Ok), t);
        cleared = !c.empty() && c[0].kind == CallKind::None;
    }
    CHECK(cleared);
}

TEST_CASE("one clear frame in ten does not hide a covered lens (review probe 7)") {
    CallMux m(three_beds(), 0);
    bool called = false;
    for (int i = 0; i < 60; ++i) {
        const View v = i % 10 == 9 ? View::Ok : View::Blocked;
        m.on_report(report(1, Stage::None, v), 1 * S + static_cast<uint64_t>(i) * 100 * MS);
        called = called || m.call(1) == CallKind::CantSee;
    }
    CHECK(called);
    CHECK(m.call(1) == CallKind::CantSee);
}

TEST_CASE("a few bad frames do not call") {
    CallMux m(three_beds(), 0);
    for (int i = 0; i < 60; ++i) {
        const View v = i % 5 == 0 ? View::Dark : View::Ok;
        m.on_report(report(1, Stage::None, v), 1 * S + static_cast<uint64_t>(i) * 100 * MS);
        CHECK(m.call(1) == CallKind::None);
    }
}

TEST_CASE("pause silences a bed for personal care and expires on its own") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::Exit), 1 * S);
    auto c = m.on_staff(staff(1, StaffAction::Pause, 1), 2 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::None);
    CHECK(m.on_report(report(1, Stage::Exit), 3 * S).empty());
    // Back in bed before the pause ends: nothing to say when it does.
    m.on_report(report(1, Stage::None), 50 * S);
    CHECK(m.on_report(report(1, Stage::None), 63 * S).empty());
    c = m.on_report(report(1, Stage::Exit), 64 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::Exit);
}

TEST_CASE("a pause that ends with the patient on the edge calls, and standing escalates (review probe 2)") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::None), 1 * S);
    m.on_staff(staff(1, StaffAction::Pause, 1), 2 * S);
    uint64_t t = 3 * S;
    for (; t < 62 * S; t += 100 * MS) CHECK(m.on_report(report(1, Stage::PreExit), t).empty());
    // The minute is up and the patient is still sitting on the edge.
    for (; t < 63 * S; t += 100 * MS) m.on_report(report(1, Stage::PreExit), t);
    CHECK(m.call(1) == CallKind::PreExit);
    for (; t < 68 * S; t += 100 * MS) m.on_report(report(1, Stage::Exit), t);
    CHECK(m.call(1) == CallKind::Exit);
}

TEST_CASE("resume ends a pause at once") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::None), 1 * S);
    m.on_staff(staff(1, StaffAction::Pause, 15), 2 * S);
    CHECK(m.on_report(report(1, Stage::PreExit), 3 * S).empty());
    auto c = m.on_staff(staff(1, StaffAction::Resume), 4 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::PreExit);
}

TEST_CASE("a pause runs out on its own: the bed re-arms and says so for a minute") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::None), 1 * S);
    m.on_staff(staff(1, StaffAction::Pause, 1), 2 * S);
    auto notes = m.take_pause_notes();
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].paused);
    CHECK(pause_note_line(notes[0]) == "bed 1 paused for care, re-arms by itself in 1 min");
    BedTile t = m.snapshot(32 * S).tiles[0];
    CHECK(t.paused == 1);
    CHECK(t.pause_left_s == doctest::Approx(30.0f));
    CHECK(t.rearm_why == 0);
    // Nobody touches the board. A minute after the pause the bed re-arms on
    // the next report or tick.
    for (uint64_t t = 2 * S; t < 62 * S; t += 100 * MS) m.on_report(report(1, Stage::None), t);
    m.tick(62 * S + 50 * MS);
    notes = m.take_pause_notes();
    REQUIRE(notes.size() == 1);
    CHECK_FALSE(notes[0].paused);
    CHECK(notes[0].why == RearmWhy::TimeUp);
    CHECK(pause_note_line(notes[0]) == "bed 1 re-armed: pause ran out, nobody pressed anything, nothing to call");
    t = m.snapshot(62 * S + 900 * MS).tiles[0];
    CHECK(t.paused == 0);
    CHECK(t.rearm_why == static_cast<uint8_t>(RearmWhy::TimeUp));
    CHECK(t.rearmed_ago_s == doctest::Approx(0.85f).epsilon(0.01));
    // The mark goes after a minute; the bed simply watches.
    CHECK(m.snapshot(123 * S).tiles[0].rearm_why == 0);
    CHECK(m.take_pause_notes().empty());
}

TEST_CASE("a bed that re-arms with the patient up calls in the same step, and the log says so") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::None), 1 * S);
    m.on_staff(staff(1, StaffAction::Pause, 1), 2 * S);
    m.take_pause_notes();
    for (uint64_t t = 3 * S; t < 62 * S; t += 100 * MS) CHECK(m.on_report(report(1, Stage::PreExit), t).empty());
    m.tick(62 * S + 50 * MS);  // beds 2 and 3 never reported: they call too, not the point here
    CHECK(m.call(1) == CallKind::PreExit);
    auto notes = m.take_pause_notes();
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].call_now == CallKind::PreExit);
    CHECK(pause_note_line(notes[0]).find(", calls ") != std::string::npos);
}

TEST_CASE("resume watching is marked as staff, not as the clock") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::None), 1 * S);
    m.on_staff(staff(1, StaffAction::Pause, 15), 2 * S);
    m.on_staff(staff(1, StaffAction::Resume), 5 * S);
    auto notes = m.take_pause_notes();
    REQUIRE(notes.size() == 2);
    CHECK(notes[1].why == RearmWhy::Resumed);
    CHECK(m.snapshot(6 * S).tiles[0].rearm_why == static_cast<uint8_t>(RearmWhy::Resumed));
    // A new pause clears the old mark.
    m.on_staff(staff(1, StaffAction::Pause, 15), 7 * S);
    CHECK(m.snapshot(8 * S).tiles[0].rearm_why == 0);
}

TEST_CASE("a pause is capped and never hides a silent monitor (review probe 3)") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::None), 1 * S);
    m.on_staff(staff(1, StaffAction::Pause, 255), 2 * S);
    CHECK(m.snapshot(3 * S).tiles[0].pause_left_s <= kMaxPauseMin * 60.0f);
    // The eye dies during the pause: MONITOR SILENT still calls.
    auto c = m.on_deadline(1, 5 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::MonitorLost);
    // 61 minutes later the pause is over even without a resume.
    m.on_report(report(1, Stage::PreExit), (2 + 61 * 60) * S);
    CHECK(m.call(1) == CallKind::PreExit);
}

TEST_CASE("ward-wide staff actions are limited to ack and resume (review probe 4)") {
    CallMux m(three_beds(), 0);
    for (int b = 1; b <= 3; ++b) m.on_report(report(b, Stage::PreExit), 1 * S);
    CHECK(m.on_staff(staff(0, StaffAction::Pause, 255), 2 * S).empty());
    CHECK(m.on_staff(staff(0, StaffAction::Reset), 2 * S).empty());
    for (int b = 1; b <= 3; ++b) CHECK(m.call(b) == CallKind::PreExit);
    m.on_staff(staff(0, StaffAction::Ack), 3 * S);
    for (int i = 0; i < 3; ++i) CHECK(m.snapshot(3 * S).tiles[i].acked == 1);
}

TEST_CASE("board order: most urgent first, oldest first within a priority") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::PreExit), 1 * S);
    m.on_report(report(3, Stage::PreExit), 2 * S);
    m.on_report(report(2, Stage::Exit), 3 * S);
    BoardSnapshot s = m.snapshot(4 * S);
    CHECK(s.nbeds == 3);
    CHECK(s.tiles[s.order[0]].bed == 2);
    CHECK(s.tiles[s.order[1]].bed == 1);
    CHECK(s.tiles[s.order[2]].bed == 3);
}

TEST_CASE("ack silences the tone until something more urgent happens") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::PreExit), 1 * S);
    m.on_staff(staff(1, StaffAction::Ack), 2 * S);
    CHECK(m.snapshot(2 * S).tiles[0].acked == 1);
    m.on_report(report(1, Stage::Exit), 3 * S);
    CHECK(m.snapshot(3 * S).tiles[0].acked == 0);
}

TEST_CASE("alert latency is measured from frame capture to relay assertion") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::Exit, View::Ok, 1 * S), 1 * S + 30 * MS);
    m.note_asserted(1, 1 * S + 42 * MS);
    CHECK(m.snapshot(2 * S).tiles[0].alert_latency_ms == doctest::Approx(42.0).epsilon(0.01));
}

TEST_CASE("sensitivity can be changed from the station") {
    CallMux m(three_beds(), 0);
    CHECK(m.on_report(report(1, Stage::Watch), 1 * S).empty());
    m.on_staff(staff(1, StaffAction::SetSensitivity, 1), 2 * S);
    CHECK(m.call(1) == CallKind::Watch);
}

namespace {
EyeHello hello(int bed, uint32_t pid) {
    EyeHello h{};
    init_header(h, MSG_EYE_HELLO);
    h.bed = static_cast<uint8_t>(bed);
    h.eye_pid = pid;
    return h;
}
BedReport from(uint32_t pid, BedReport r) {
    r.eye_pid = pid;
    return r;
}
}  // namespace

TEST_CASE("restarts are counted by a new eye process, not by reconnects") {
    CallMux m(three_beds(), 0);
    m.on_hello(hello(2, 100), 7, 1 * S);
    // The same eye reconnecting after send timeouts (aggregator stalled).
    m.on_hello(hello(2, 100), 8, 5 * S);
    m.on_hello(hello(2, 100), 9, 9 * S);
    CHECK(m.snapshot(10 * S).tiles[1].restarts == 0);
    m.on_hello(hello(2, 101), 10, 12 * S);
    CHECK(m.snapshot(13 * S).tiles[1].restarts == 1);
}

TEST_CASE("each eye connection is bound to its bed and pid (review probe 5)") {
    CallMux m(three_beds(), 0);
    CHECK(m.admit_hello(11, hello(1, 100)) == CallMux::Hello::Ok);
    m.on_hello(hello(1, 100), 11, 1 * S);
    m.on_hello(hello(2, 200), 12, 1 * S);
    CHECK(m.admit_report(11, from(100, report(1, Stage::None))));
    // Eye 2 sends reports stamped bed 1: refused, so bed 1 cannot look alive.
    CHECK_FALSE(m.admit_report(12, from(200, report(1, Stage::None))));
    // A report with the right bed but another pid is refused too.
    CHECK_FALSE(m.admit_report(11, from(999, report(1, Stage::None))));
    // An eye connection cannot also claim a second bed.
    CHECK(m.admit_hello(12, hello(3, 200)) == CallMux::Hello::ConnTaken);
    // Staff actions only from connections that are not eyes.
    CHECK_FALSE(m.admit_staff(11));
    CHECK(m.admit_staff(40));
    m.on_disconnect(11);
    CHECK_FALSE(m.admit_report(11, from(100, report(1, Stage::None))));
}

TEST_CASE("staff uid check fails closed without -B") {
    // -B 1203: only the board's uid, not the aggregator's own or anyone else's.
    CHECK(staff_uid_ok(1203, 1201, 1203));
    CHECK_FALSE(staff_uid_ok(1203, 1201, 1201));
    CHECK_FALSE(staff_uid_ok(1203, 1201, 1000));
    // No -B: only the aggregator's own uid; the login (1000) and root are refused.
    CHECK(staff_uid_ok(-1, 1201, 1201));
    CHECK_FALSE(staff_uid_ok(-1, 1201, 1000));
    CHECK_FALSE(staff_uid_ok(-1, 1201, 0));
    CHECK_FALSE(staff_uid_ok(-1, -1, -1));
}

TEST_CASE("a second eye cannot take over a bed that is reporting") {
    CallMux m(three_beds(), 0);
    m.on_hello(hello(1, 100), 11, 1 * S);
    m.on_report(from(100, report(1, Stage::None)), 1 * S + 100 * MS);
    CHECK(m.admit_hello(12, hello(1, 300)) == CallMux::Hello::BedTaken);
    // Once the bed has gone silent a replacement eye is welcome.
    m.on_deadline(1, 3 * S);
    CHECK(m.admit_hello(12, hello(1, 300)) == CallMux::Hello::Ok);
}

TEST_CASE("an armed bed that loses its eye keeps calling until cleared (review probe 6)") {
    CallMux m(three_beds(), 0);
    m.on_hello(hello(1, 100), 11, 1 * S);
    m.on_report(from(100, report(1, Stage::None)), 2 * S);  // armed, lying
    m.on_deadline(1, 3 * S + 1 * MS);
    CHECK(m.call(1) == CallKind::MonitorLost);
    // Ten seconds later a fresh eye comes up and sees an empty, unarmed bed.
    m.on_hello(hello(1, 101), 12, 12 * S);
    BedReport r = from(101, report(1, Stage::None));
    r.armed = 0;
    m.on_report(r, 12 * S + 100 * MS);
    CHECK(m.call(1) == CallKind::MonitorLost);
    CHECK(m.snapshot(13 * S).tiles[0].lost_latched == 1);
    m.on_report(r, 20 * S);
    CHECK(m.call(1) == CallKind::MonitorLost);
    // A nurse checks the patient and clears it.
    auto c = m.on_staff(staff(1, StaffAction::Reset), 21 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::None);
}

TEST_CASE("a short hiccup of the same armed eye clears by itself") {
    CallMux m(three_beds(), 0);
    m.on_hello(hello(1, 100), 11, 1 * S);
    m.on_report(from(100, report(1, Stage::None)), 2 * S);
    m.on_deadline(1, 3 * S + 1 * MS);
    CHECK(m.call(1) == CallKind::MonitorLost);
    m.on_report(from(100, report(1, Stage::None)), 4 * S);  // 2 s gap, still armed
    CHECK(m.call(1) == CallKind::None);
}

TEST_CASE("an unarmed bed's silence clears when the eye returns") {
    CallMux m(three_beds(), 0);
    BedReport r = report(1, Stage::None);
    r.armed = 0;
    m.on_report(r, 2 * S);
    m.on_deadline(1, 3 * S + 1 * MS);
    m.on_report(r, 20 * S);
    CHECK(m.call(1) == CallKind::None);
}

TEST_CASE("a restarted eye is told the bed was armed and gets the setup view back") {
    CallMux m(three_beds(), 0);
    m.on_hello(hello(1, 100), 11, 1 * S);
    ViewRef v{};
    init_header(v, MSG_VIEW_REF);
    v.bed = 1;
    v.eye_pid = 100;
    for (int i = 0; i < kRefW * kRefH; ++i) v.edge[i] = static_cast<float>(i);
    m.on_view_ref(v);
    // A later reference (camera knocked, eye restarted) does not replace it.
    ViewRef knocked = v;
    knocked.edge[0] = -1;
    m.on_view_ref(knocked);
    m.on_report(from(100, report(1, Stage::None)), 2 * S);
    EyeWelcome w;
    m.on_hello(hello(1, 101), 12, 5 * S, &w);
    CHECK(w.armed == 1);
    CHECK(w.have_ref == 1);
    CHECK(w.edge[0] == 0.0f);
    CHECK(w.edge[100] == 100.0f);
}

TEST_CASE("clearing a can't-find-the-patient call tells the eye to forget the patient") {
    CallMux m(three_beds(), 0);
    uint64_t t = 1 * S;
    for (; t < 4 * S; t += 100 * MS) m.on_report(report(1, Stage::None, View::NotFound), t);
    CHECK(m.call(1) == CallKind::CantSee);
    m.on_staff(staff(1, StaffAction::Reset), t);
    uint32_t flags = 0;
    m.on_report(report(1, Stage::None, View::Ok), t + 100 * MS, &flags);
    CHECK((flags & ACK_DISARM) != 0);
    CHECK(m.call(1) == CallKind::None);
    m.on_report(report(1, Stage::None, View::Ok), t + 200 * MS, &flags);
    CHECK(flags == 0);  // sent once
}

TEST_CASE("clearing an ordinary call does not disarm the eye") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::PreExit), 1 * S);
    m.on_staff(staff(1, StaffAction::Reset), 2 * S);
    uint32_t flags = 0;
    m.on_report(report(1, Stage::PreExit), 3 * S, &flags);
    CHECK(flags == 0);
}

TEST_CASE("a restarted aggregator adopts the calls the relay still shows (review probe 10)") {
    CallMux m(three_beds(), 0);
    NcState st{};
    st.nbeds = 3;
    st.commanded[1] = static_cast<uint8_t>(CallKind::Exit);
    st.commanded[2] = static_cast<uint8_t>(CallKind::MonitorLost);
    m.adopt(st, 0);
    m.on_report(report(2, Stage::None), 1 * S);
    CHECK(m.call(2) == CallKind::Exit);
    // Nobody watched bed 3 while the old aggregator was down: it stays until cleared.
    m.on_report(report(3, Stage::None), 1 * S);
    CHECK(m.call(3) == CallKind::MonitorLost);
    CHECK(m.snapshot(1 * S).tiles[2].lost_for_s < 0);  // the board says "before a restart", not "0 s"
    auto c = m.on_staff(staff(2, StaffAction::Reset), 2 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::None);
    c = m.on_staff(staff(3, StaffAction::Reset), 2 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::None);
}

TEST_CASE("an adopted can't-see contact is held until the eye reports, then follows it") {
    CallMux m(three_beds(), 0);
    NcState st{};
    st.nbeds = 3;
    st.commanded[0] = static_cast<uint8_t>(CallKind::CantSee);
    m.adopt(st, 0);
    m.tick(100 * MS);
    CHECK(m.call(1) == CallKind::CantSee);
    auto c = m.on_report(report(1, Stage::None, View::Ok), 500 * MS);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::None);
}

TEST_CASE("after an aggregator restart a dead eye calls within the short grace, not the boot grace (review N5)") {
    CallMux m(three_beds(), 0);  // startup_grace_s 5 in these beds; restart_grace_s 2
    NcState st{};
    st.nbeds = 3;
    st.booting = 0;  // the relay has been driven before: this is a restart
    m.adopt(st, 0);
    CHECK(m.restarted());
    CHECK(m.grace_ms(0) == 2000);
    m.on_report(report(1, Stage::None), 500 * MS);
    m.on_report(report(2, Stage::None), 500 * MS);
    CHECK_FALSE(m.all_known(1 * S));
    m.tick(1900 * MS);
    CHECK(m.call(3) == CallKind::None);
    m.tick(2100 * MS);
    CHECK(m.call(3) == CallKind::MonitorLost);
    CHECK(m.all_known(2100 * MS));
}

TEST_CASE("a cold boot keeps the long first-report grace") {
    CallMux m(three_beds(), 0);
    NcState st{};
    st.nbeds = 3;
    st.booting = 1;
    m.adopt(st, 0);
    CHECK_FALSE(m.restarted());
    m.tick(3 * S);
    CHECK(m.call(3) == CallKind::None);
}

TEST_CASE("a fall during a pause for care still calls (review N1)") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::None), 1 * S);
    m.on_staff(staff(1, StaffAction::Pause, 30), 2 * S);
    // Getting up during care stays quiet...
    CHECK(m.on_report(report(1, Stage::Exit), 3 * S).empty());
    CHECK(m.call(1) == CallKind::None);
    // ...a fall does not, and it stays latched.
    auto c = m.on_report(report(1, Stage::Fall), 4 * S);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::Fall);
    m.on_report(report(1, Stage::None), 5 * S);
    CHECK(m.call(1) == CallKind::Fall);
    m.on_staff(staff(1, StaffAction::Reset), 6 * S);
    m.on_report(report(1, Stage::None), 7 * S);
    CHECK(m.call(1) == CallKind::None);
}

TEST_CASE("a clear at the edge survives a one-frame sit-up, but not a settled one (review N2)") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::PreExit), 1 * S);
    m.on_staff(staff(1, StaffAction::Reset), 2 * S);
    m.on_report(report(1, Stage::Watch), 2100 * MS);  // one sit-up frame
    CHECK(m.on_report(report(1, Stage::PreExit), 2200 * MS).empty());
    CHECK(m.call(1) == CallKind::None);
    // Sitting up for longer than the hold is a new start: the edge calls again.
    m.on_report(report(1, Stage::Watch), 3 * S);
    m.on_report(report(1, Stage::Watch), 6100 * MS);
    auto c = m.on_report(report(1, Stage::PreExit), 6200 * MS);
    REQUIRE(c.size() == 1);
    CHECK(c[0].kind == CallKind::PreExit);
}

TEST_CASE("the board shows a contact that disagrees with the call for over a second") {
    CallMux m(three_beds(), 0);
    m.on_report(report(1, Stage::None), 100 * MS);
    NcState st{};
    st.nbeds = 3;
    st.contact[0] = 1;
    st.kind[0] = static_cast<uint8_t>(CallKind::MonitorLost);
    m.note_relay(st, 200 * MS);
    auto snap = m.snapshot(500 * MS);
    CHECK(snap.tiles[0].relay_differs == 0);  // a command may still be on its way
    m.note_relay(st, 1300 * MS);
    snap = m.snapshot(1300 * MS);
    CHECK(snap.tiles[0].relay_differs == 1);
    CHECK(snap.tiles[0].relay_call == static_cast<uint8_t>(CallKind::MonitorLost));
    CHECK(snap.order[0] == 0);  // ranked as the call it is
    st.contact[0] = 0;
    st.kind[0] = 0;
    m.note_relay(st, 1400 * MS);
    CHECK(m.snapshot(1400 * MS).tiles[0].relay_differs == 0);
}
