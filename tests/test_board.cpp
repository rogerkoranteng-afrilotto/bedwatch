#include "doctest.h"

#include "board_state.hpp"

using namespace bw;
using bstate::Freshness;

TEST_CASE("the board never says a bed is empty when it just cannot see a patient (review3 3.2)") {
    bool seen = true;
    std::string s = bstate::posture_line(Posture::Empty, false, seen);
    CHECK_FALSE(seen);
    CHECK(s.find("mpty") == std::string::npos);
    CHECK(s.find("Can't see a patient") == 0);
    s = bstate::posture_line(Posture::Empty, true, seen);
    CHECK_FALSE(seen);
    CHECK(s.find("mpty") == std::string::npos);
    bstate::posture_line(Posture::Unknown, true, seen);
    CHECK_FALSE(seen);
    s = bstate::posture_line(Posture::Lying, true, seen);
    CHECK(seen);
    CHECK(s == "Lying  ·  watching");
}

TEST_CASE("stale banner: snapshot clock stops moving while the aggregator answers") {
    Freshness f;
    const uint64_t ms = 1000000ull;
    uint64_t t = 1000 * ms, snap = 5;
    for (int i = 0; i < 10; ++i) { f.refresh(t, ++snap); t += 100 * ms; }
    CHECK_FALSE(f.stale_now(t));
    for (int i = 0; i < 20; ++i) { f.refresh(t, snap); t += 100 * ms; }  // same clock, 2 s
    CHECK(f.stale_now(t));
    CHECK(f.stale_for_ns(t) >= 1500 * ms);
    f.refresh(t, ++snap);
    CHECK_FALSE(f.stale_now(t));
    CHECK(f.recent_gap(t));  // the stall is still reported after it ends
}

TEST_CASE("stale banner: the board itself was starved, reported once it runs again, then times out") {
    Freshness f;
    const uint64_t ms = 1000000ull;
    uint64_t t = 1000 * ms, snap = 1;
    for (int i = 0; i < 5; ++i) { f.refresh(t, ++snap); t += 100 * ms; }
    CHECK_FALSE(f.recent_gap(t));
    t += 8000 * ms;  // starved 8 s: no refresh ran
    f.refresh(t, ++snap);
    CHECK(f.recent_gap(t));
    CHECK(f.gap_ns >= 8000 * ms);
    CHECK_FALSE(f.stale_now(t));
    const uint64_t end = t + Freshness::kHoldNs + 1;
    while (t < end) { t += 100 * ms; f.refresh(t, ++snap); }  // running normally for the hold time
    CHECK_FALSE(f.recent_gap(t));
}

TEST_CASE("no banner before the first snapshot or while simply disconnected for a moment") {
    Freshness f;
    CHECK_FALSE(f.stale_now(5000000000ull));
    CHECK_FALSE(f.recent_gap(5000000000ull));
}

TEST_CASE("under a call, a patient out of view is 'can't see the patient', not 'nobody in view'") {
    bool seen = true;
    CHECK(bstate::now_line(Posture::Empty, "nobody in view", seen) == "Now: can't see the patient");
    CHECK_FALSE(seen);
    CHECK(bstate::now_line(Posture::AtEdge, "legs over the edge of the bed", seen) == "Now: Legs over the edge of the bed");
    CHECK(seen);
}

TEST_CASE("a state line wider than its card breaks at a space and drops the separator dot") {
    auto chars = [](const std::string& s) { return static_cast<int>(s.size()); };
    std::string line = "Monitor off 36 s while armed: check patient, then clear  \xc2\xb7  monitor restarted 1x";
    const std::string second = bstate::split_line(line, 60, chars);
    CHECK(line == "Monitor off 36 s while armed: check patient, then clear");
    CHECK(second == "monitor restarted 1x");

    std::string fits = "Lying  \xc2\xb7  watching";
    CHECK(bstate::split_line(fits, 60, chars).empty());
    CHECK(fits == "Lying  \xc2\xb7  watching");

    // The separator wins over a later space that would also fit.
    std::string pref = "Monitor off 36 s  \xc2\xb7  monitor restarted 1x";
    CHECK(bstate::split_line(pref, 35, chars) == "monitor restarted 1x");
    CHECK(pref == "Monitor off 36 s");

    std::string one_word = "Unbreakable";
    CHECK(bstate::split_line(one_word, 4, chars).empty());
}

TEST_CASE("a paused bed's clock never reads 0:00 while it is still paused, and goes amber in its last minute") {
    CHECK(bw::bstate::countdown(899.2f) == "15:00");
    CHECK(bw::bstate::countdown(59.01f) == "1:00");
    CHECK(bw::bstate::countdown(0.2f) == "0:01");
    CHECK(bw::bstate::countdown(0.0f) == "0:00");
    CHECK_FALSE(bw::bstate::rearm_soon(60.0f));
    CHECK(bw::bstate::rearm_soon(59.9f));
}

TEST_CASE("a re-armed bed says who re-armed it") {
    CHECK(bw::bstate::rearm_line(bw::RearmWhy::TimeUp, 12.7f) == "Re-armed by itself 12 s ago");
    CHECK(bw::bstate::rearm_line(bw::RearmWhy::Resumed, 3.0f) == "Re-armed by staff 3 s ago");
    CHECK(bw::bstate::rearm_line(bw::RearmWhy::None, 3.0f).empty());
}
