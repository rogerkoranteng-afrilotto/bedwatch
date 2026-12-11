// What the board says about a bed and about its own data, kept free of SDL
// so the host tests can check the wording rules.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "protocol.hpp"

namespace bw::bstate {

// The bed's posture line when the eye is reporting and the view is accepted.
// The eye reports Empty when the model finds nobody in a view it otherwise
// accepts. That is not proof the bed is empty (covers, low light, a model
// miss), so the board never says "Bed empty": it says it cannot see a patient.
// `seen` is false for that case so the caller draws it in the can't-see colour.
inline std::string posture_line(Posture p, bool armed, bool& seen) {
    seen = !(p == Posture::Empty || p == Posture::Unknown);
    if (!seen) return armed ? "Can't see a patient  ·  watching" : "Can't see a patient  ·  not yet settled in bed";
    std::string now = posture_name(p);
    now[0] = static_cast<char>(toupper(now[0]));
    return now + (armed ? "  ·  watching" : "  ·  not yet settled in bed");
}

// The "Now:" line under a latched call. A patient who left the view (fell
// out of shot, walked off) is "can't see the patient", never "nobody in view"
// or "bed empty", which a nurse could read as the patient being safe elsewhere.
inline std::string now_line(Posture p, const char* reason, bool& seen) {
    seen = !(p == Posture::Empty || p == Posture::Unknown);
    if (!seen) return "Now: can't see the patient";
    std::string now = reason && reason[0] ? std::string(reason) : std::string(posture_name(p));
    now[0] = static_cast<char>(toupper(now[0]));
    return "Now: " + now;
}

// Tracks whether the board's own picture is current. Two ways it goes stale:
//  - the aggregator answers but its clock (snapshot t_now_ns) stops moving;
//  - the board itself did not run (starved by higher-priority work): the gap
//    between two of its own refreshes is long. It cannot draw while starved,
//    so it says so once it runs again, and keeps saying so for hold_ns.
struct Freshness {
    static constexpr uint64_t kStaleNs = 1500000000ull;   // 15 missed polls
    static constexpr uint64_t kHoldNs = 120000000000ull;  // keep the banner 2 min
    uint64_t last_poll_ns = 0;     // board's own clock at the previous refresh
    uint64_t last_change_ns = 0;   // board's clock when the snapshot clock last moved
    uint64_t last_snap_ns = 0;
    uint64_t gap_ns = 0;           // longest recent stall
    uint64_t gap_end_ns = 0;       // when it ended

    // Call on every refresh attempt; snap_ns = 0 when not connected.
    void refresh(uint64_t now, uint64_t snap_ns) {
        if (last_poll_ns && now - last_poll_ns > kStaleNs) note_gap(now, now - last_poll_ns);
        last_poll_ns = now;
        if (snap_ns == 0) return;
        if (snap_ns != last_snap_ns) {
            if (last_change_ns && now - last_change_ns > kStaleNs) note_gap(now, now - last_change_ns);
            last_snap_ns = snap_ns;
            last_change_ns = now;
        }
    }
    // Data not moving right now (aggregator stuck while answering).
    bool stale_now(uint64_t now) const { return last_change_ns && now - last_change_ns > kStaleNs; }
    uint64_t stale_for_ns(uint64_t now) const { return stale_now(now) ? now - last_change_ns : 0; }
    // A stall ended within the hold window.
    bool recent_gap(uint64_t now) const { return gap_end_ns && now - gap_end_ns < kHoldNs; }

private:
    void note_gap(uint64_t now, uint64_t g) {
        if (!recent_gap(now) || g > gap_ns) gap_ns = g;
        gap_end_ns = now;
    }
};

// A paused bed's clock. Under a minute the board turns it amber: the room is
// about to be watched again without anyone touching the board.
inline std::string countdown(float left_s) {
    const int t = left_s <= 0 ? 0 : static_cast<int>(left_s + 0.999f);  // never show 0:00 while still paused
    char b[24];
    snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60);
    return b;
}
inline bool rearm_soon(float left_s) { return left_s < 60.0f; }

// The line a freshly re-armed bed carries for its first minute, ahead of its
// posture line: how the pause ended and how long ago.
inline std::string rearm_line(RearmWhy why, float ago_s) {
    if (why == RearmWhy::None) return "";
    const int s = static_cast<int>(ago_s);
    return std::string(why == RearmWhy::Resumed ? "Re-armed by staff " : "Re-armed by itself ") +
           std::to_string(s) + " s ago";
}

// A state line too wide for its card goes onto two lines. The break is at the
// last "  ·  " separator where the first part still fits `avail` (as measured
// by `width`), else at the last space that fits; the separator dot itself is
// dropped. Returns the second line, leaving the first in `line`; "" when the
// whole line fits or nothing fits.
template <class Width>
inline std::string split_line(std::string& line, int avail, Width width) {
    if (width(line) <= avail) return "";
    static const std::string dot = "  \xc2\xb7  ";
    size_t cut = std::string::npos;
    for (size_t p = line.find(dot); p != std::string::npos; p = line.find(dot, p + 1))
        if (width(line.substr(0, p)) <= avail) cut = p;
    if (cut == std::string::npos) {
        for (size_t p = line.find(' '); p != std::string::npos; p = line.find(' ', p + 1)) {
            if (width(line.substr(0, p)) > avail) break;
            cut = p;
        }
    }
    if (cut == std::string::npos) return "";
    std::string rest = line.substr(cut + 1);
    line.erase(cut);
    line.erase(line.find_last_not_of(" \xc2\xb7") + 1);  // "a  ·" -> "a"
    const size_t from = rest.find_first_not_of(" \xc2\xb7");
    return from == std::string::npos ? "" : rest.substr(from);
}

}  // namespace bw::bstate
