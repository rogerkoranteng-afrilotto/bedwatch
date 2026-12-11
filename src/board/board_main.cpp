// bw-board: the nurse-station board.
//
// A corridor of rooms, each with the dome lamp a nurse sees over the door,
// and a call queue in urgency order. It polls the aggregator (MsgSend
// MSG_BOARD_GET) ten times a second at low priority and sends staff actions
// back. The board raises nothing itself: if it dies, the relay contacts and
// the ward's own nurse-call system carry on.
//
//   bw-board [-w ward.conf] [-f fonts] [-W 1280 -H 720] [-s out.bmp -t seconds] [-p pause-min]
//            [-C bed | -K bed:key]   (test hooks: press the bed's number, then r / p / a)
#include <SDL.h>
#include <getopt.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "clock.hpp"
#include "config.hpp"
#include "draw.hpp"
#include "board_state.hpp"
#include "font.hpp"
#include "platform.hpp"

using namespace bw;
using board::Font;

namespace {

// Night-ward palette: low glare, warm dark ground, lamps carry the colour.
const SDL_Color kGround{25, 20, 29, 255};     // aubergine night
const SDL_Color kRoom{36, 28, 41, 255};       // room panel
const SDL_Color kRoomLit{44, 34, 50, 255};
const SDL_Color kRule{62, 50, 70, 255};
const SDL_Color kInk{237, 230, 239, 255};     // main text
const SDL_Color kInkDim{163, 150, 168, 255};
const SDL_Color kInkSoft{204, 194, 208, 255}; // secondary text that must still read at a distance
const SDL_Color kLampOff{78, 68, 84, 255};
const SDL_Color kWheat{232, 200, 114, 255};   // sat up
const SDL_Color kAmber{242, 158, 56, 255};    // getting out
const SDL_Color kRed{229, 72, 77, 255};       // out of bed
const SDL_Color kFloor{255, 59, 59, 255};     // on the floor
const SDL_Color kIce{191, 227, 242, 255};     // monitor silent
const SDL_Color kSteel{122, 156, 198, 255};   // can't see
const SDL_Color kFigure{218, 208, 222, 255};

SDL_Color call_colour(CallKind k) {
    switch (k) {
        case CallKind::Watch: return kWheat;
        case CallKind::CantSee: return kSteel;
        case CallKind::MonitorLost: return kIce;
        case CallKind::PreExit: return kAmber;
        case CallKind::Exit: return kRed;
        case CallKind::Fall: return kFloor;
        default: return kLampOff;
    }
}

std::string mmss(float s) {
    const int t = static_cast<int>(s);
    char b[16];
    snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60);
    return b;
}

struct Fonts {
    Font display, black, text, medium, mono;
};

struct Button {
    SDL_Rect rc;
    std::string label;
    StaffAction action;
    int value;
    bool primary;
    bool active;  // for the sensitivity segments
};

struct Board {
    SDL_Renderer* r = nullptr;
    Fonts f;
    WardConfig ward;
    int W = 1280, H = 720;
    BoardSnapshot snap{};
    bool connected = false;
    int selected = 0;  // tile index
    int mx = -1, my = -1;
    bool mouse_down = false;
    std::vector<Button> buttons;
    std::vector<std::pair<SDL_Rect, int>> room_hits;
    uint64_t t_ns = 0;
    int relay_failsafe = -1;  // from the relay's status text while the aggregator is unreachable; -1 = unknown
    bstate::Freshness fresh;
    int pause_min = 15;  // -p: length of a pause from this board (1..kMaxPauseMin)

    std::string label(int bed) const {
        const BedConfig* b = ward.bed(bed);
        return b ? b->label : "Bed " + std::to_string(bed);
    }
    bool blink(CallKind k, bool acked) const {
        if (acked) return true;
        const double hz = k == CallKind::Fall ? 3.0 : k == CallKind::Exit ? 1.6 : 0.0;
        if (hz == 0) return true;
        return std::fmod(t_ns / 1e9 * hz, 1.0) < 0.6;
    }

    void header() {
        board::fill(r, {0, 0, W, 64}, kGround);
        f.display.draw(r, ward.name, 26, kInk, 24, 16);
        int x = 24 + f.display.width(ward.name, 26) + 18;
        // "Watched" means reporting and seeing: a silent or blind bed is not.
        int watched = 0, paused = 0;
        for (int i = 0; i < snap.nbeds; ++i) {
            const BedTile& t = snap.tiles[i];
            // A paused bed is not watched for getting up: it is counted apart, so a
            // pause shows in the header for as long as it lasts.
            watched += t.online && !t.paused && !t.lost_latched && static_cast<View>(t.view) == View::Ok ? 1 : 0;
            paused += t.paused ? 1 : 0;
        }
        std::string sub = !connected ? "beds watched: unknown"
                          : watched == snap.nbeds ? std::to_string(snap.nbeds) + " beds watched"
                          : std::to_string(watched) + " of " + std::to_string(snap.nbeds) + " beds watched";
        if (connected && paused) sub += "  ·  " + std::to_string(paused) + " paused, re-arming by itself";
        f.text.draw(r, sub, 17, connected && watched < snap.nbeds ? kAmber : kInkSoft, x, 24);
        time_t now = time(nullptr);
        char clk[12];
        strftime(clk, sizeof clk, "%H:%M:%S", localtime(&now));
        const int cw = f.mono.width(clk, 26);
        f.mono.draw(r, clk, 26, kInk, W - 24 - cw, 15);
        const bool bad = !connected || snap.relay_fault || snap.relay_failsafe;
        std::string relay = !connected            ? "aggregator unreachable"
                            : snap.relay_fault    ? "nurse-call relay not answering: check the corridor lamps"
                            : snap.relay_failsafe ? "relay in FAIL-SAFE: every lamp on"
                                                  : "nurse-call relay live";
        const SDL_Color rc = bad ? kAmber : kInkSoft;
        const int rw = f.text.width(relay, 16);
        f.text.draw(r, relay, 16, rc, W - 24 - cw - 22 - rw, 24);
        board::disc(r, W - 24 - cw - 22 - rw - 12, 34, 4, bad ? kAmber : kWheat);
        board::fill(r, {24, 63, W - 48, 1}, kRule);
    }

    void queue(SDL_Rect area) {
        f.medium.draw(r, "CALLS, MOST URGENT FIRST", 15, kInkDim, area.x, area.y);
        int y = area.y + 26;
        int shown = 0;
        for (int i = 0; i < snap.nbeds; ++i) {
            const BedTile& t = snap.tiles[snap.order[i]];
            CallKind k = static_cast<CallKind>(t.call);
            // A contact the relay holds closed against the board is listed as
            // the call the corridor is showing.
            const bool stray = t.relay_differs && t.relay_call > t.call;
            if (stray) k = static_cast<CallKind>(t.relay_call);
            if (k == CallKind::None) continue;
            const SDL_Color c = call_colour(k);
            const SDL_Rect row{area.x, y, area.w, 86};
            board::round_rect(r, row, 10, snap.order[i] == selected ? kRoomLit : kRoom);
            board::round_rect(r, {row.x, row.y, 8, row.h}, 4, blink(k, t.acked) ? c : board::mix(c, kRoom, 0.45f));
            f.black.draw(r, call_name(k), 25, c, row.x + 22, row.y + 12);
            std::string line = label(t.bed) + "  ·  " + (stray ? std::string("lamp on at the relay") : mmss(t.call_age_s));
            if (t.acked) line += "  ·  tone silenced";
            f.text.draw(r, line, 18, kInk, row.x + 22, row.y + 48);
            room_hits.push_back({row, snap.order[i]});
            y += 96;
            if (++shown == 6) break;
        }
        // Paused beds stay on the list under the calls, each with the clock to
        // its re-arm, so a bed on pause is never a bed nobody is thinking of.
        int held = 0;
        for (int i = 0; i < snap.nbeds && shown + held < 6; ++i) {
            const BedTile& t = snap.tiles[snap.order[i]];
            if (!t.paused || t.call != static_cast<uint8_t>(CallKind::None)) continue;
            const bool soon = bstate::rearm_soon(t.pause_left_s);
            const SDL_Rect row{area.x, y, area.w, 74};
            board::round_rect(r, row, 10, snap.order[i] == selected ? kRoomLit : kGround);
            board::round_frame(r, row, 10, 2, soon ? kAmber : kRule);
            f.black.draw(r, "PAUSED", 20, soon ? kAmber : kInkSoft, row.x + 22, row.y + 10);
            const std::string clock = bstate::countdown(t.pause_left_s);
            const int cw = f.mono.width(clock, 30);
            f.mono.draw(r, clock, 30, soon ? kAmber : kInk, row.x + row.w - 18 - cw, row.y + 18);
            f.text.draw(r, label(t.bed) + "  ·  re-arms by itself", 17, kInkSoft, row.x + 22, row.y + 42);
            room_hits.push_back({row, snap.order[i]});
            y += 84;
            ++held;
        }
        if (shown == 0 && held == 0) {
            f.display.draw(r, "All quiet.", 24, kInk, area.x, y + 6);
            f.text.draw(r, "Every bed is reporting and settled.", 16, kInkDim, area.x, y + 40);
        } else if (shown == 0) {
            f.text.draw(r, "No calls.", 16, kInkDim, area.x, y + 6);
        }
    }

    // Draws only what the model was sure of. Without a confident torso
    // (a shoulder and a hip) there is no figure at all: a stray pair of legs
    // or a floating head would say something the eye did not see.
    void figure(const BedTile& t, SDL_Rect area, float x0, float y0, float x1, float y1, SDL_Color col) {
        constexpr float kSure = 0.5f;
        auto P = [&](int j, float& X, float& Y) {
            X = area.x + (t.kp[j].x - x0) / (x1 - x0) * area.w;
            Y = area.y + (t.kp[j].y - y0) / (y1 - y0) * area.h;
            return t.kp[j].s >= kSure && X > area.x - 40 && X < area.x + area.w + 40 && Y > area.y - 40 &&
                   Y < area.y + area.h + 40;
        };
        float ax, ay;
        const bool shoulder = P(5, ax, ay) || P(6, ax, ay);
        const bool hip = P(11, ax, ay) || P(12, ax, ay);
        int sure = 0;
        for (int j = 0; j < kKeypoints; ++j) sure += P(j, ax, ay) ? 1 : 0;
        if (!shoulder || !hip || sure < 6) return;
        static const int bones[][2] = {{5, 6}, {5, 7}, {7, 9}, {6, 8}, {8, 10}, {5, 11}, {6, 12}, {11, 12},
                                       {11, 13}, {13, 15}, {12, 14}, {14, 16}};
        for (auto& b : bones) {
            float ax, ay, bx, by;
            if (P(b[0], ax, ay) && P(b[1], bx, by)) board::line(r, ax, ay, bx, by, 3.0f, col);
        }
        float hx, hy;
        if (P(0, hx, hy) && shoulder) board::disc(r, hx, hy, 6, col);
    }

    // The posture as a pictogram, drawn from what the eye reported, so a
    // patient the eye says is in bed is never shown as an empty bed. Side view,
    // head at the pillow end; the floor is the bed's bottom edge.
    void glyph(Posture p, const SDL_Rect& bed, SDL_Color c) {
        const float u = static_cast<float>(bed.w), v = static_cast<float>(bed.h);
        const float bx = static_cast<float>(bed.x), by = static_cast<float>(bed.y), floor = by + v;
        const float hr = v * 0.13f, th = 7.0f;
        auto L = [&](float x0, float y0, float x1, float y1) { board::line(r, x0, y0, x1, y1, th, c); };
        auto upright = [&](float x, float feet_y, float hip_y, float sh_y) {
            L(x - u * 0.035f, feet_y, x, hip_y);
            L(x + u * 0.035f, feet_y, x, hip_y);
            L(x, hip_y, x, sh_y);
            L(x, sh_y + v * 0.08f, x + u * 0.07f, hip_y - v * 0.05f);  // arm
            board::disc(r, x, sh_y - hr * 1.25f, hr, c);
        };
        switch (p) {
            case Posture::Lying: {
                const float y = by + v * 0.36f;
                board::disc(r, bx + u * 0.12f, y, hr, c);
                L(bx + u * 0.12f + hr * 1.3f, y, bx + u * 0.58f, y);
                L(bx + u * 0.58f, y, bx + u * 0.9f, y + v * 0.06f);
                break;
            }
            case Posture::SittingUp: {
                const float hip_x = bx + u * 0.32f, hip_y = by + v * 0.40f;
                L(hip_x, hip_y, bx + u * 0.86f, hip_y);
                L(hip_x, hip_y, hip_x - u * 0.03f, by - v * 0.22f);
                board::disc(r, hip_x - u * 0.03f, by - v * 0.22f - hr * 1.25f, hr, c);
                break;
            }
            case Posture::AtEdge: {
                const float hip_x = bx + u * 0.9f, hip_y = by + v * 0.30f, knee_x = bx + u * 1.06f;
                L(hip_x, hip_y, knee_x, hip_y);
                L(knee_x, hip_y, knee_x, floor);
                L(hip_x, hip_y, hip_x - u * 0.02f, by - v * 0.24f);
                board::disc(r, hip_x - u * 0.02f, by - v * 0.24f - hr * 1.25f, hr, c);
                break;
            }
            case Posture::Standing:
            case Posture::OutOfBed: {
                const float x = bx + u * (p == Posture::Standing ? 1.1f : 1.22f);
                upright(x, floor, floor - v * 0.62f, floor - v * 1.18f);
                break;
            }
            case Posture::OnFloor: {
                const float y = floor - hr * 0.9f;
                L(bx + u * 0.62f, y, bx + u * 1.1f, y);
                board::disc(r, bx + u * 1.1f + hr * 1.3f, y - hr * 0.2f, hr, c);
                break;
            }
            default:
                break;
        }
    }

    void room(const BedTile& t, int index, SDL_Rect rc) {
        // The lamp shows what the corridor shows: if the relay holds a contact
        // against the call for over a second, the relay wins.
        const bool stray = t.relay_differs != 0;
        const CallKind k = stray ? static_cast<CallKind>(t.relay_call) : static_cast<CallKind>(t.call);
        const SDL_Color c = call_colour(k);
        const bool calling = k != CallKind::None;
        board::round_rect(r, rc, 14, index == selected ? kRoomLit : kRoom);
        if (index == selected) board::round_frame(r, rc, 14, 2, kInkDim);
        // Dome lamp over the door.
        const float lx = rc.x + 30, ly = rc.y + 30;
        // A flashing lamp dims between flashes; it never looks switched off.
        const bool on = calling && blink(k, t.acked);
        if (on) board::disc(r, lx, ly, 20, board::mix(c, kRoom, 0.65f));
        board::disc(r, lx, ly, 12, !calling ? kLampOff : on ? c : board::mix(c, kRoom, 0.45f));
        f.display.draw(r, label(t.bed), 21, kInk, rc.x + 56, rc.y + 16);
        const std::string sens = std::string("calls when ") +
                                 sensitivity_name(static_cast<Sensitivity>(t.sensitivity));
        const int sw = f.text.width(sens, 16);
        board::round_rect(r, {rc.x + rc.w - sw - 32, rc.y + 16, sw + 18, 30}, 15, kGround);
        f.text.draw(r, sens, 16, kInkSoft, rc.x + rc.w - sw - 23, rc.y + 21);

        // The bed as the camera sees it, with the patient's pose: no picture.
        SDL_Rect area{rc.x + 24, rc.y + 60, rc.w - 48, rc.h - 112};
        const float x0 = -0.30f, x1 = 1.30f, y0 = -0.45f, y1 = 1.40f;
        {
            // Keep the camera's proportions so the figure is not stretched.
            const BedConfig* bc = ward.bed(t.bed);
            const float zw = bc ? (bc->zone[2] - bc->zone[0]) * 16.0f : 16, zh = bc ? (bc->zone[3] - bc->zone[1]) * 9.0f : 9;
            const float want = (x1 - x0) * zw / ((y1 - y0) * zh);  // width / height of the drawing
            if (area.w > area.h * want) { const int w = static_cast<int>(area.h * want); area.x += (area.w - w) / 2; area.w = w; }
            else { const int h = static_cast<int>(area.w / want); area.y += (area.h - h) / 2; area.h = h; }
        }
        auto X = [&](float u) { return static_cast<int>(area.x + (u - x0) / (x1 - x0) * area.w); };
        auto Y = [&](float v) { return static_cast<int>(area.y + (v - y0) / (y1 - y0) * area.h); };
        // The bed box exactly as set up for the camera (zone 0..1), so the
        // figure sits where the camera saw it relative to the bed.
        const SDL_Rect bed{X(0), Y(0), X(1) - X(0), Y(1) - Y(0)};
        board::round_rect(r, bed, 10, kGround);
        board::round_frame(r, bed, 10, 2, calling ? board::mix(c, kRule, 0.4f) : kRule);
        board::round_rect(r, {bed.x + 10, bed.y + 8, bed.w / 6, bed.h / 4}, 6, kRule);  // pillow
        board::fill(r, {X(-0.3f), Y(1), area.w, 1}, kRule);                               // floor line
        const bool offline = !t.online;
        const View view = static_cast<View>(t.view);
        const bool blind = !offline && view != View::Ok;
        const Posture posture = static_cast<Posture>(t.posture);
        const bool hush = t.paused && !calling;  // a call (a fall, a silent monitor) shows through a pause
        if (!offline && !blind && !hush && posture != Posture::Empty && posture != Posture::Unknown) {
            // The keypoints the model was sure of, faint, behind the posture
            // pictogram. The pictogram is what to read at a glance.
            figure(t, area, x0, y0, x1, y1, board::mix(kFigure, kRoom, 0.8f));
            glyph(posture, bed, calling ? board::mix(c, kInk, 0.35f) : kFigure);
        }

        // State line.
        std::string state;
        SDL_Color sc = kInk;
        if (stray) {
            state = std::string("Corridor lamp shows ") + call_name(k) + ", not called here: check the room";
            sc = kAmber;
        } else if (hush) {
            state = "Paused for care  ·  re-arms by itself in " + bstate::countdown(t.pause_left_s);
            if (bstate::rearm_soon(t.pause_left_s)) sc = kAmber;
        } else if (offline) {
            state = t.last_report_age_s < 0 ? "Starting" : "No report for " + std::to_string(static_cast<int>(t.last_report_age_s)) + " s";
            sc = kIce;
        } else if (t.lost_latched) {
            state = t.lost_for_s < 0
                        ? std::string("Silent across a restart: check patient, then clear")
                        : "Monitor off " + std::to_string(static_cast<int>(t.lost_for_s + 0.5f)) +
                              " s while armed: check patient, then clear";
            sc = kIce;
        } else if (blind) {
            state = view == View::NotFound ? std::string("Patient not seen since they were in bed: check them")
                                           : std::string("Can't see the bed: ") + view_name(view);
            sc = kSteel;
        } else if (calling) {
            // After a latched call the posture can differ from the call: label it as now.
            bool seen = true;
            state = bstate::now_line(posture, t.reason, seen);
            if (!seen) sc = kSteel;
        } else {
            bool seen = true;
            state = bstate::posture_line(posture, t.armed, seen);
            if (!seen) sc = kSteel;
        }
        if (t.paused && !hush) state += "  ·  paused, re-arms in " + bstate::countdown(t.pause_left_s);
        if (t.restarts && !offline) state += "  ·  monitor restarted " + std::to_string(t.restarts) + "x";
        // The live state is the line a nurse reads from across the station.
        const int avail = rc.w - 48;
        int size = 21;
        while (size > 17 && f.medium.width(state, size) > avail) --size;
        std::string second =
            bstate::split_line(state, avail, [&](const std::string& s) { return f.medium.width(s, size); });
        // Two lines stay at 17 or larger; only a part that still does not fit shrinks.
        while (size > 13 && (f.medium.width(state, size) > avail || f.medium.width(second, size) > avail)) --size;
        if (second.empty()) {
            f.medium.draw(r, state, size, sc, rc.x + 24, rc.y + rc.h - 44);
        } else {
            const int lh = f.medium.line_height(size);
            f.medium.draw(r, state, size, sc, rc.x + 24, rc.y + rc.h - 44 - lh / 2 - 2);
            f.medium.draw(r, second, size, sc, rc.x + 24, rc.y + rc.h - 44 + lh / 2 + 2);
        }

        if (hush && !offline) {
            // The pause and its clock fill the room: big enough to read from the corridor.
            const bool soon = bstate::rearm_soon(t.pause_left_s);
            const SDL_Color hc = soon ? kAmber : kInkSoft;
            board::hatch(r, area, 18, board::mix(kInkDim, kRoom, 0.8f));
            const std::string clock = "re-arms in " + bstate::countdown(t.pause_left_s);
            const int bw = std::max(f.black.width("PAUSED", 26), f.mono.width(clock, 30));
            board::round_rect(r, {area.x + area.w / 2 - bw / 2 - 18, area.y + area.h / 2 - 44, bw + 36, 92}, 8, kRoom);
            board::round_frame(r, {area.x + area.w / 2 - bw / 2 - 18, area.y + area.h / 2 - 44, bw + 36, 92}, 8, 2, soon ? kAmber : kRule);
            f.black.draw(r, "PAUSED", 26, hc, area.x + area.w / 2 - f.black.width("PAUSED", 26) / 2, area.y + area.h / 2 - 38);
            f.mono.draw(r, clock, 30, soon ? kAmber : kInk, area.x + area.w / 2 - f.mono.width(clock, 30) / 2, area.y + area.h / 2 - 4);
        } else if (offline || blind) {
            const SDL_Color hc = offline ? kIce : kSteel;
            board::hatch(r, area, 18, board::mix(hc, kRoom, 0.8f));
            const char* big = offline ? "MONITOR SILENT"
                              : view == View::NotFound ? "CAN'T FIND THE PATIENT"
                                                       : "CAN'T SEE THE BED";
            const int bw = f.black.width(big, 26);
            board::round_rect(r, {area.x + area.w / 2 - bw / 2 - 16, area.y + area.h / 2 - 24, bw + 32, 46}, 8, kRoom);
            f.black.draw(r, big, 26, hc, area.x + area.w / 2 - bw / 2, area.y + area.h / 2 - 18);
        }
        if (t.rearm_why) {
            // For a minute after a pause ends, the room says it is watched again and who did it.
            const std::string m = bstate::rearm_line(static_cast<RearmWhy>(t.rearm_why), t.rearmed_ago_s);
            const int mw = f.medium.width(m, 16);
            board::round_rect(r, {rc.x + 20, rc.y + 56, mw + 24, 30}, 15, kWheat);
            f.medium.draw(r, m, 16, kGround, rc.x + 32, rc.y + 61);
        }
        room_hits.push_back({rc, index});
    }

    void actions(SDL_Rect bar) {
        buttons.clear();
        if (snap.nbeds == 0) return;
        const BedTile& t = snap.tiles[selected];
        const CallKind k = static_cast<CallKind>(t.call);
        board::fill(r, {bar.x, bar.y - 12, bar.w, 1}, kRule);
        f.medium.draw(r, label(t.bed), 17, kInk, bar.x, bar.y + 16);
        int x = bar.x + f.medium.width(label(t.bed), 17) + 24;
        auto add = [&](const std::string& l, StaffAction a, int v, bool primary, bool active, int w) {
            buttons.push_back({{x, bar.y + 4, w, 44}, l, a, v, primary, active});
            x += w + 10;
        };
        // "Clear call" clears the latched call only. The bed stays armed: if the
        // patient goes further than they were when it was cleared, it calls again.
        add("Clear call", StaffAction::Reset, 0, k != CallKind::None || t.relay_differs, false, 132);
        add("Silence tone", StaffAction::Ack, 0, false, false, 132);
        if (t.paused) add("Resume watching", StaffAction::Resume, 0, false, false, 160);
        else {
            const std::string l = "Pause " + std::to_string(pause_min) + " min for care";
            add(l, StaffAction::Pause, pause_min, false, false, f.medium.width(l, 16) + 36);
        }
        x += 18;
        f.text.draw(r, "Call when", 15, kInkSoft, x, bar.y + 17);
        x += f.text.width("Call when", 15) + 10;
        add("sits up", StaffAction::SetSensitivity, 1, false, t.sensitivity == 1, 92);
        x -= 10;
        add("legs over edge", StaffAction::SetSensitivity, 2, false, t.sensitivity == 2, 140);
        x -= 10;
        add("stands", StaffAction::SetSensitivity, 3, false, t.sensitivity == 3, 86);
        for (const Button& b : buttons) {
            const bool hover = mx >= b.rc.x && mx < b.rc.x + b.rc.w && my >= b.rc.y && my < b.rc.y + b.rc.h;
            const bool press = hover && mouse_down;
            SDL_Rect rc = b.rc;
            if (press) rc.y += 1;
            if (b.primary) {
                board::round_rect(r, rc, 10, press ? kInkDim : kInk);
                f.medium.draw(r, b.label, 16, kGround, rc.x + (rc.w - f.medium.width(b.label, 16)) / 2, rc.y + 12);
            } else if (b.action == StaffAction::SetSensitivity) {
                board::round_rect(r, rc, 0, b.active ? kRoomLit : kRoom);
                board::round_frame(r, rc, 0, b.active ? 2 : 1, b.active ? kInk : kRule);
                f.text.draw(r, b.label, 15, b.active ? kInk : kInkSoft, rc.x + (rc.w - f.text.width(b.label, 15)) / 2, rc.y + 13);
            } else {
                board::round_rect(r, rc, 10, hover ? kRoomLit : kRoom);
                board::round_frame(r, rc, 10, 2, hover ? kInkDim : kRule);
                f.medium.draw(r, b.label, 16, kInk, rc.x + (rc.w - f.medium.width(b.label, 16)) / 2, rc.y + 12);
            }
        }
    }

    // The board cannot draw while it is starved, so a frozen picture looks
    // current. When its data stops moving, or once it runs again after a
    // stall, it says so across the top: do not trust what was on screen.
    bool stale_banner() {
        const bool now_stale = fresh.stale_now(t_ns);
        if (!now_stale && !fresh.recent_gap(t_ns)) return false;
        std::string msg;
        if (now_stale) {
            msg = "BOARD NOT UPDATING for " + std::to_string(static_cast<int>(fresh.stale_for_ns(t_ns) / 1000000000ull)) +
                  " s: check the rooms and the corridor lamps";
        } else {
            const int ago = static_cast<int>((t_ns - fresh.gap_end_ns) / 1000000000ull);
            msg = "This screen froze for " + std::to_string(static_cast<int>((fresh.gap_ns + 500000000ull) / 1000000000ull)) +
                  " s, " + std::to_string(ago) + " s ago: what it showed then was out of date";
        }
        board::round_rect(r, {24, 74, W - 48, 40}, 8, kAmber);
        f.medium.draw(r, msg, 18, kGround, 40, 83);
        return true;
    }

    void frame() {
        t_ns = now_ns();
        room_hits.clear();
        SDL_SetRenderDrawColor(r, kGround.r, kGround.g, kGround.b, 255);
        SDL_RenderClear(r);
        header();
        if (!connected) {
            f.black.draw(r, "NOT CONNECTED TO THE NURSE-CALL AGGREGATOR", 26, kAmber, 24, 120);
            f.text.draw(r, "This screen cannot show the beds. It reconnects by itself.", 18, kInk, 24, 164);
            // What the relay itself says (/dev/nursecall/status): the one source
            // that does not depend on the aggregator.
            std::string relay_line = "Relay state unknown: check the corridor lamps.";
            if (relay_failsafe == 1) relay_line = "Relay in FAIL-SAFE: every bed's call contact is closed. Check every room.";
            else if (relay_failsafe == 0) relay_line = "Relay is still driven; the corridor lamps show the calls.";
            f.medium.draw(r, relay_line, 18, relay_failsafe == 1 ? kAmber : kInk, 24, 200);
            return;
        }
        if (selected >= snap.nbeds) selected = 0;
        const int top = stale_banner() ? 124 : 84;
        const int left = 392;
        queue({24, top, left - 24, H - top - 96});
        const int n = snap.nbeds;
        const int cols = n <= 4 ? 2 : 4, rows = (n + cols - 1) / cols;
        const int gx = left + 24, gy = top, gw = W - gx - 24, gh = H - gy - 100;
        const int cw = (gw - (cols - 1) * 16) / cols, ch = (gh - (rows - 1) * 16) / rows;
        for (int i = 0; i < n; ++i)
            room(snap.tiles[i], i, {gx + (i % cols) * (cw + 16), gy + (i / cols) * (ch + 16), cw, ch});
        actions({24, H - 64, W - 48, 56});
    }

    void click(int x, int y, plat::CallmuxLink& link) {
        for (const Button& b : buttons) {
            if (x >= b.rc.x && x < b.rc.x + b.rc.w && y >= b.rc.y && y < b.rc.y + b.rc.h) {
                send(b.action, b.value, link);
                return;
            }
        }
        for (auto& h : room_hits)
            if (x >= h.first.x && x < h.first.x + h.first.w && y >= h.first.y && y < h.first.y + h.first.h)
                selected = h.second;
    }

    void send(StaffAction a, int value, plat::CallmuxLink& link) {
        if (!connected || selected >= snap.nbeds) return;
        StaffMsg m{};
        init_header(m, MSG_STAFF_ACTION);
        m.bed = snap.tiles[selected].bed;
        m.action = static_cast<uint8_t>(a);
        m.value = static_cast<uint8_t>(value);
        link.staff(m);
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::string ward_path = "config/ward.conf", fonts = "assets/fonts", shot;
    int W = 1280, H = 720;
    double shot_after = 3.0;
    int clear_bed = 0;  // -C <bed>: test hook, presses "<bed>" then "r" (Clear call) once connected
    char hook_key = 'r';  // -K <bed>:<key>: the same hook with another key ("p" = the pause button)
    int pause_min = 15;
    int c;
    while ((c = getopt(argc, argv, "w:f:W:H:s:t:C:K:p:")) != -1) {
        switch (c) {
            case 'w': ward_path = optarg; break;
            case 'f': fonts = optarg; break;
            case 'W': W = atoi(optarg); break;
            case 'H': H = atoi(optarg); break;
            case 's': shot = optarg; break;
            case 't': shot_after = atof(optarg); break;
            case 'C': clear_bed = atoi(optarg); break;
            case 'K': {
                const char* colon = strchr(optarg, ':');
                clear_bed = atoi(optarg);
                hook_key = colon && colon[1] ? colon[1] : 'r';
                if (hook_key != 'r' && hook_key != 'p' && hook_key != 'a') return 2;
                break;
            }
            case 'p': pause_min = std::max(1, std::min(kMaxPauseMin, atoi(optarg))); break;
            default: return 2;
        }
    }
    plat::log_init("bw-board");
    // SDL wants a private runtime dir. Under SLM or `su` it is often unset or
    // points at another user's dir ("XDG_RUNTIME_DIR is invalid"): make our own.
    {
        const char* x = getenv("XDG_RUNTIME_DIR");
        struct stat st {};
        if (!x || stat(x, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid()) {
            static char dir[64];
            snprintf(dir, sizeof dir, "/tmp/bw-board-%d", (int)getuid());
            mkdir(dir, 0700);
            setenv("XDG_RUNTIME_DIR", dir, 1);
        }
    }
    Board b;
    b.W = W;
    b.H = H;
    b.pause_min = pause_min;
    std::string err;
    if (!load_ward(ward_path, b.ward, err)) {
        plat::logf(plat::LOG_ERROR, "%s: %s", ward_path.c_str(), err.c_str());
        return 1;
    }
    if (!b.f.display.load(fonts + "/RedHatDisplay-Bold.ttf") || !b.f.black.load(fonts + "/RedHatDisplay-Black.ttf") ||
        !b.f.text.load(fonts + "/RedHatText-Regular.ttf") || !b.f.medium.load(fonts + "/RedHatText-Medium.ttf") ||
        !b.f.mono.load(fonts + "/RedHatMono-Medium.ttf")) {
        plat::logf(plat::LOG_ERROR, "fonts missing in %s", fonts.c_str());
        return 1;
    }

    SDL_Window* win = nullptr;
    SDL_Surface* surf = nullptr;
    if (shot.empty()) {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            plat::logf(plat::LOG_ERROR, "SDL_Init: %s", SDL_GetError());
            return 1;
        }
        win = SDL_CreateWindow("bedwatch: nurse station", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, 0);
        b.r = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!b.r) b.r = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    } else {
        // Headless screenshot of the live system: software renderer to a surface.
        surf = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ARGB8888);
        b.r = SDL_CreateSoftwareRenderer(surf);
    }
    if (!b.r) {
        plat::logf(plat::LOG_ERROR, "renderer: %s", SDL_GetError());
        return 1;
    }

    plat::CallmuxLink link(1000);  // a stopped aggregator shows the offline screen, not a frozen one
    uint64_t next_poll = 0;
    const uint64_t t0 = now_ns();
    for (;;) {
        const uint64_t now = now_ns();
        if (now >= next_poll) {
            if (!link.connected()) link.open(err);
            b.connected = link.connected() && link.board(b.snap);
            b.fresh.refresh(now, b.connected ? b.snap.t_now_ns : 0);
            if (!b.connected) {
                std::string text;
                b.relay_failsafe = plat::relay_status(text, 300) ? (text.find("FAIL-SAFE") != std::string::npos ? 1 : 0) : -1;
            }
            next_poll = now + 100000000ull;
        }
        if (clear_bed > 0 && b.connected && b.snap.nbeds > 0) {
            // Scripted input: the same key events a keyboard sends ("<bed>", then "r"),
            // through the same handler and the same StaffMsg as the Clear call button.
            const StaffAction act = hook_key == 'p' ? StaffAction::Pause : hook_key == 'a' ? StaffAction::Ack : StaffAction::Reset;
            plat::logf(plat::LOG_INFO, "test hook: key '%c' on bed %d", hook_key, clear_bed);
            if (win) {
                SDL_Event k{};
                k.type = SDL_KEYDOWN;
                k.key.keysym.sym = SDLK_1 + (clear_bed - 1);
                SDL_PushEvent(&k);
                k.key.keysym.sym = static_cast<SDL_Keycode>(hook_key);  // SDLK_r / SDLK_p / SDLK_a are their ASCII letters
                SDL_PushEvent(&k);
            } else if (clear_bed <= b.snap.nbeds) {
                b.selected = clear_bed - 1;
                b.send(act, act == StaffAction::Pause ? b.pause_min : 0, link);
            }
            clear_bed = 0;
        }
        if (win) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) return 0;
                if (e.type == SDL_MOUSEMOTION) { b.mx = e.motion.x; b.my = e.motion.y; }
                if (e.type == SDL_MOUSEBUTTONDOWN) b.mouse_down = true;
                if (e.type == SDL_MOUSEBUTTONUP) { b.mouse_down = false; b.click(e.button.x, e.button.y, link); }
                if (e.type == SDL_KEYDOWN) {
                    const SDL_Keycode k = e.key.keysym.sym;
                    if (k >= SDLK_1 && k <= SDLK_9 && k - SDLK_1 < b.snap.nbeds) b.selected = k - SDLK_1;
                    if (k == SDLK_r) b.send(StaffAction::Reset, 0, link);
                    if (k == SDLK_a) b.send(StaffAction::Ack, 0, link);
                    if (k == SDLK_p) b.send(StaffAction::Pause, b.pause_min, link);
                    if (k == SDLK_ESCAPE) return 0;
                }
            }
        }
        b.frame();
        if (win) {
            SDL_RenderPresent(b.r);
        } else {
            SDL_RenderPresent(b.r);
            if ((now - t0) / 1e9 >= shot_after) {
                SDL_SaveBMP(surf, shot.c_str());
                plat::logf(plat::LOG_INFO, "wrote %s", shot.c_str());
                return 0;
            }
            usleep(50000);
        }
    }
}
