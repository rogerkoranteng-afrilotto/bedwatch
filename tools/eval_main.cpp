// bw-eval: replay saved keypoint tracks through the same BedMonitor the eye
// runs, and score it against the labels.
//
//   bw-eval -l data/labels/gmdcsa24.csv -t data/tracks [-c thresholds.conf]
//           [-o eval/results.json] [-s dev|test|all] [-x clip-id] [-W] [-R]
//
//   -x  print a per-frame timeline for one clip (features, raw and held posture)
//   -W  sweep thresholds on the dev split only and print the best settings
//
//   -R  pad race: for every clip where the patient gets out of bed, when a
//       pressure pad would fire against when bedwatch calls (see pad_race())
//
// Lead time = labelled standing onset minus the time the call would have gone
// out. Positive means the call came before the patient was on their feet.
// An exit counts as called by whichever comes first: the exit rule at that
// sensitivity, or a floor call (reported separately as called_by_floor).
// Calls whose first frame comes before the patient is settled in bed
// (in_bed_from, labelled) are reported separately as calls while getting into
// bed; false calls are judged on the first call after in_bed_from, in clips
// where the patient stays in bed.
#include <getopt.h>
#include <stdio.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "callmux.hpp"
#include "config.hpp"
#include "posture.hpp"

using namespace bw;

namespace {

struct Frame {
    double t;
    int view;
    Pose pose;
};

struct Track {
    std::string id;
    BedZone bed;
    std::string bed_source;
    std::vector<Frame> frames;
    int w = 0, h = 0;
    double duration() const { return frames.empty() ? 0 : frames.back().t - frames.front().t; }
};

struct Label {
    std::string clip, split, category;
    double exit_t = -1;     // standing onset
    double fall_t = -1;     // falling onset
    double in_bed_from = 0; // when the patient is settled in bed
    int gt_max = 0;         // highest in-bed posture: 1 lying, 2 sat up, 3 legs over the edge
    std::string notes;
    bool is_exit() const { return category == "exit" || category == "exit+fall"; }
    bool is_fall() const { return category == "fall" || category == "exit+fall"; }
};

std::vector<std::string> split_csv(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false;
    for (char c : line) {
        if (c == '"') quoted = !quoted;
        else if (c == ',' && !quoted) { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}

bool load_track(const std::string& path, const std::string& id, Track& tr) {
    std::ifstream f(path);
    if (!f) return false;
    tr.id = id;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        if (line[0] == '#') {
            float a, b, c, d;
            if (std::sscanf(line.c_str(), "# bed_px: %f %f %f %f", &a, &b, &c, &d) == 4) tr.bed = {a, b, c, d};
            int w, h;
            if (std::sscanf(line.c_str(), "# size: %d %d", &w, &h) == 2) { tr.w = w; tr.h = h; }
            char src[32];
            if (std::sscanf(line.c_str(), "# bed_source: %31s", src) == 1) tr.bed_source = src;
            continue;
        }
        if (line[0] == 't') continue;  // column header
        auto v = split_csv(line);
        if (v.size() < 7 + 3 * kKeypoints) continue;
        Frame fr;
        fr.t = std::stod(v[0]);
        fr.pose.present = v[1] == "1";
        fr.view = std::stoi(v[2]);
        for (int j = 0; j < kKeypoints; ++j) {
            fr.pose.k[j].x = std::stof(v[7 + 3 * j]);
            fr.pose.k[j].y = std::stof(v[8 + 3 * j]);
            fr.pose.k[j].s = std::stof(v[9 + 3 * j]);
        }
        tr.frames.push_back(fr);
    }
    return !tr.frames.empty();
}

std::vector<Label> load_labels(const std::string& path) {
    std::vector<Label> out;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#' || line.rfind("clip,", 0) == 0) continue;
        auto v = split_csv(line);
        if (v.size() < 4) continue;
        Label l;
        l.clip = v[0];
        l.split = v[1];
        l.category = v[2];
        auto d = [&](size_t i, double def) { return v.size() > i && !v[i].empty() ? std::stod(v[i]) : def; };
        l.exit_t = d(3, -1);
        l.fall_t = d(4, -1);
        l.in_bed_from = d(5, 0);
        const std::string g = v.size() > 6 ? v[6] : "";
        l.gt_max = g == "lying" ? 1 : g == "situp" ? 2 : g == "edge" ? 3 : 0;
        l.notes = v.size() > 7 ? v[7] : "";
        out.push_back(l);
    }
    return out;
}

const Sensitivity kSens[3] = {Sensitivity::SitUp, Sensitivity::Edge, Sensitivity::Exit};
const char* kSensKey[3] = {"situp", "edge", "exit"};

struct Replay {
    double first[3] = {-1, -1, -1};  // first call time per sensitivity
    std::vector<double> onsets[3];   // every rise into a call, per sensitivity
    double fall = -1;
    double armed_at = -1;
    double unclear_s = 0, unusable_s = 0;
    double lost_at = -1, lost_s = 0; // "can't find the patient" (armed, not seen for lost_s)
};

Replay replay(const Track& tr, const Thresholds& th, bool print = false) {
    BedMonitor m(th);
    Replay r;
    bool calling_[3] = {false, false, false};
    double prev_t = tr.frames.empty() ? 0 : tr.frames.front().t;
    for (const Frame& fr : tr.frames) {
        const double dt = fr.t - prev_t;
        prev_t = fr.t;
        BedMonitor::Reading rd;
        if (fr.view != static_cast<int>(View::Ok)) {
            rd = m.skip(fr.t);
            r.unusable_s += dt;
        } else {
            rd = m.update(fr.pose, tr.bed, fr.t);
            if (rd.unclear) r.unclear_s += dt;
        }
        if (rd.armed && r.armed_at < 0) r.armed_at = fr.t;
        if (rd.lost) {
            if (r.lost_at < 0) r.lost_at = fr.t;
            r.lost_s += dt;
        }
        // Bed-exit calls and floor calls are scored separately.
        for (int s = 0; s < 3; ++s) {
            const bool calling = rd.stage != Stage::Fall && patient_call(rd.stage, kSens[s]) != CallKind::None;
            if (calling && r.first[s] < 0) r.first[s] = fr.t;
            if (calling && (calling_[s] == false)) r.onsets[s].push_back(fr.t);
            calling_[s] = calling;
        }
        if (rd.stage == Stage::Fall && r.fall < 0) r.fall = fr.t;
        if (print) {
            const Posture raw = classify(rd.f, rd.posture, th);
            std::printf("%6.2f v%d %s trunk %5.1f knee %5.1f hip_out %5.2f feet_out %5.2f drop %5.2f below %5.2f  raw %-12s held %-12s %s %s\n",
                        fr.t, fr.view, fr.pose.present ? "P" : "-", rd.f.trunk_deg, rd.f.knee_deg, rd.f.hip_out,
                        rd.f.feet_out, rd.f.feet_drop, rd.f.hip_below, posture_name(raw), posture_name(rd.posture),
                        rd.armed ? "armed" : "     ", stage_name(rd.stage));
        }
    }
    return r;
}

struct SensStats {
    std::vector<double> leads;    // exits called within the window
    int exits = 0, missed = 0, before_standing = 0;
    int by_floor = 0;       // exits whose first call was the floor call, not this setting's exit rule
    int at_arming = 0;      // exits called within 0.2 s of arming: the patient was already on the edge when watching began
    int getting_in = 0;     // stay clips with a call before the patient was settled (getting into bed)
    int false_calls = 0;    // stay clips: call for a posture that never happened
    int calls_no_exit = 0;  // stay clips: any call (including ones the setting asks for)
    int other_calls = 0;    // never-in-bed clips: should be zero (alarm not armed)
    double stay_s = 0;
};

struct Summary {
    SensStats s[3];
    int stay_clips = 0, falls = 0, falls_called = 0, floor_false = 0, other_clips = 0, floor_other = 0;
    int lost_stay = 0;        // stay clips with a "can't find the patient" state
    double lost_stay_s = 0;
    std::vector<double> fall_delays;
    int excluded = 0;
};

double median(std::vector<double> v) {
    if (v.empty()) return NAN;
    std::sort(v.begin(), v.end());
    const size_t n = v.size();
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}

constexpr double kLateWindow = 3.0;  // a call this long after standing still counts as a (late) detection

struct ClipResult {
    const Label* label;
    const Track* track;
    Replay r;
};

void accumulate(Summary& sum, const ClipResult& c) {
    const Label& l = *c.label;
    const Replay& r = c.r;
    if (l.category == "excluded" || l.category == "nobed") { ++sum.excluded; return; }
    if (l.is_exit()) {
        for (int s = 0; s < 3; ++s) {
            SensStats& st = sum.s[s];
            ++st.exits;
            // Whatever call comes first gets a nurse to the bed: an exit call, or
            // a floor call if the patient went straight to the floor.
            double first = r.first[s];
            bool floor = false;
            if (r.fall >= 0 && (first < 0 || r.fall < first)) { first = r.fall; floor = true; }
            if (first >= 0 && first <= l.exit_t + kLateWindow) {
                st.leads.push_back(l.exit_t - first);
                if (first < l.exit_t) ++st.before_standing;
                if (floor) ++st.by_floor;
                if (!floor && r.armed_at >= 0 && first - r.armed_at < 0.2) ++st.at_arming;
            } else {
                ++st.missed;
            }
        }
    }
    if (l.category == "stay" || l.category == "enter") {
        ++sum.stay_clips;
        const double in_bed = c.track->duration() - l.in_bed_from;
        // A call is false when the posture it stands for never happened:
        // "sits up" needs at least sitting up, "edge" needs legs over the side,
        // "stands" needs standing (which no stay clip has).
        const int trigger[3] = {2, 3, 4};
        for (int s = 0; s < 3; ++s) {
            SensStats& st = sum.s[s];
            st.stay_s += in_bed;
            double t = -1;
            bool early = false;
            for (double o : r.onsets[s]) {
                if (o < l.in_bed_from) early = true;
                else if (t < 0) t = o;
            }
            if (early) ++st.getting_in;
            if (t < 0) continue;
            ++st.calls_no_exit;
            if (trigger[s] > l.gt_max) ++st.false_calls;
        }
        if (r.fall >= 0) ++sum.floor_false;
        if (r.lost_at >= 0) {
            ++sum.lost_stay;
            sum.lost_stay_s += r.lost_s;
        }
    }
    if (l.is_fall()) {
        ++sum.falls;
        if (r.fall >= 0) {
            ++sum.falls_called;
            if (l.fall_t >= 0) sum.fall_delays.push_back(r.fall - l.fall_t);
        }
    }
    if (l.category == "other") {
        ++sum.other_clips;
        if (r.fall >= 0) ++sum.floor_other;
        for (int s = 1; s < 3; ++s)
            if (r.first[s] >= 0) ++sum.s[s].other_calls;
    }
}

std::string num(double v, int p = 2) {
    if (std::isnan(v)) return "null";
    char b[32];
    std::snprintf(b, sizeof b, "%.*f", p, v);
    return b;
}

std::string summary_json(const Summary& sum) {
    std::ostringstream o;
    o << "{";
    for (int s = 0; s < 3; ++s) {
        const SensStats& st = sum.s[s];
        const double hours = st.stay_s / 3600.0;
        std::vector<double> leads = st.leads;
        std::sort(leads.begin(), leads.end());
        o << "\"" << kSensKey[s] << "\": {\"exits\": " << st.exits << ", \"called\": " << st.leads.size()
          << ", \"called_before_standing\": " << st.before_standing << ", \"called_by_floor\": " << st.by_floor
          << ", \"called_at_arming\": " << st.at_arming << ", \"missed\": " << st.missed
          << ", \"median_lead_s\": " << num(median(st.leads)) << ", \"min_lead_s\": "
          << num(leads.empty() ? NAN : leads.front()) << ", \"max_lead_s\": " << num(leads.empty() ? NAN : leads.back())
          << ", \"leads_s\": [";
        for (size_t i = 0; i < leads.size(); ++i) o << (i ? ", " : "") << num(leads[i]);
        o << "], \"false_calls\": " << st.false_calls << ", \"in_bed_observed_s\": " << num(st.stay_s, 1)
          << ", \"false_calls_per_12h\": " << num(hours > 0 ? st.false_calls / hours * 12.0 : NAN, 1)
          << ", \"calls_in_stay_clips\": " << st.calls_no_exit
          << ", \"stay_clips_called_while_getting_into_bed\": " << st.getting_in
          << ", \"calls_never_in_bed\": " << st.other_calls << "}, ";
    }
    o << "\"stay_clips\": " << sum.stay_clips << ", \"other_clips\": " << sum.other_clips
      << ", \"falls\": " << sum.falls << ", \"falls_called\": " << sum.falls_called
      << ", \"median_fall_delay_s\": " << num(median(sum.fall_delays)) << ", \"floor_calls_without_fall\": "
      << sum.floor_false << ", \"floor_calls_never_in_bed\": " << sum.floor_other
      << ", \"stay_clips_patient_not_found\": " << sum.lost_stay << ", \"patient_not_found_s\": " << num(sum.lost_stay_s, 1)
      << ", \"excluded\": " << sum.excluded << "}";
    return o.str();
}

void print_summary(const char* name, const Summary& sum) {
    std::printf("== %s: %d exits, %d stay-in-bed clips, %d falls, %d excluded\n", name, sum.s[0].exits, sum.stay_clips,
                sum.falls, sum.excluded);
    for (int s = 0; s < 3; ++s) {
        const SensStats& st = sum.s[s];
        std::printf("   %-6s called %zu/%d (%d before standing, %d at arming, %d by floor call), median lead %s s, false %d / calls %d in %.1f min in bed, getting-into-bed %d, never-in-bed calls %d\n",
                    kSensKey[s], st.leads.size(), st.exits, st.before_standing, st.at_arming, st.by_floor,
                    num(median(st.leads)).c_str(), st.false_calls, st.calls_no_exit, st.stay_s / 60, st.getting_in,
                    st.other_calls);
    }
    std::printf("   falls called %d/%d (median delay %s s), floor calls: in-bed clips %d, never-in-bed clips %d; patient not found in %d stay clips (%.1f s)\n",
                sum.falls_called, sum.falls, num(median(sum.fall_delays)).c_str(), sum.floor_false, sum.floor_other,
                sum.lost_stay, sum.lost_stay_s);
}

// When would a pressure pad have fired? A bed-exit pad alarms once the
// patient's weight is off the mattress. We take that as the dataset's own
// standing onset (exit_t, GMDCSA24's per-clip class timings) and give the pad
// no delay of its own: real pads add a configurable 0-2 s hold before they
// sound, so this is the pad at its fastest. bedwatch's time is the first call
// the replay raises at a sensitivity (the exit rule there, or a floor call if
// that came first), the same rule as the lead times in results.json.
void pad_race(const std::vector<ClipResult>& results, const char* where) {
    std::printf("PAD RACE on %s: pressure pad (fires at the labelled standing onset, no pad delay) vs bedwatch\n", where);
    std::printf("%-11s %-5s %9s %16s %10s %14s %10s\n", "clip", "split", "pad fires", "bw: legs over", "ahead", "bw: sits up", "ahead");
    std::vector<double> ahead[2], held_out[2];
    for (const ClipResult& c : results) {
        if (!c.label->is_exit()) continue;
        std::printf("%-11s %-5s %8.2fs", c.label->clip.c_str(), c.label->split.c_str(), c.label->exit_t);
        for (int s : {1, 0}) {
            double first = c.r.first[s];
            if (c.r.fall >= 0 && (first < 0 || c.r.fall < first)) first = c.r.fall;
            if (first >= 0 && first <= c.label->exit_t + kLateWindow) {
                const double lead = c.label->exit_t - first;
                ahead[s].push_back(lead);
                if (c.label->split == "test") held_out[s].push_back(lead);
                std::printf(" %15.2fs %+9.2fs", first, lead);
            } else {
                std::printf(" %16s %10s", "no call", "-");
            }
        }
        std::printf("\n");
    }
    auto line = [](const char* what, int s, std::vector<double> v) {
        if (v.empty()) return;
        std::sort(v.begin(), v.end());
        int before = 0;
        for (double x : v) before += x > 0 ? 1 : 0;
        std::printf("%s, \"%s\": %d of %zu called before the pad, median %.2f s ahead (min %+.2f, max %+.2f)\n", what,
                    s == 1 ? "legs over the edge" : "sits up", before, v.size(), median(v), v.front(), v.back());
    };
    for (int s : {1, 0}) line("held-out clips", s, held_out[s]);
    for (int s : {1, 0}) line("all exit clips", s, ahead[s]);
}

}  // namespace

int main(int argc, char** argv) {
    std::string zones_path = "data/labels/zones.csv";
    std::string labels_path = "data/labels/gmdcsa24.csv", tracks = "data/tracks", th_path, out_path, only, one;
    bool sweep = false, race = false;
    int c;
    while ((c = getopt(argc, argv, "l:t:c:o:s:x:Wz:R")) != -1) {
        switch (c) {
            case 'l': labels_path = optarg; break;
            case 't': tracks = optarg; break;
            case 'c': th_path = optarg; break;
            case 'o': out_path = optarg; break;
            case 's': only = optarg; break;
            case 'x': one = optarg; break;
            case 'W': sweep = true; break;
            case 'R': race = true; break;
            case 'z': zones_path = optarg; break;
            default: return 2;
        }
    }
    Thresholds th;
    std::string err;
    if (!th_path.empty() && !load_thresholds(th_path, th, err)) {
        std::fprintf(stderr, "bw-eval: %s\n", err.c_str());
        return 1;
    }
    std::vector<Label> labels = load_labels(labels_path);
    if (labels.empty()) {
        std::fprintf(stderr, "bw-eval: no labels in %s\n", labels_path.c_str());
        return 1;
    }
    // One bed zone per camera view (tools/make_zones.py), not the per-clip detection.
    std::map<std::string, std::array<float, 4>> zones;
    {
        std::ifstream zf(zones_path);
        std::string ln;
        while (std::getline(zf, ln)) {
            auto v = split_csv(ln);
            if (v.size() < 5 || v[0] == "clip" || v[1].empty()) continue;
            zones[v[0]] = {std::stof(v[1]), std::stof(v[2]), std::stof(v[3]), std::stof(v[4])};
        }
    }
    std::map<std::string, Track> trackmap;
    for (const Label& l : labels) {
        Track t;
        if (load_track(tracks + "/" + l.clip + ".csv", l.clip, t)) {
            auto z = zones.find(l.clip);
            if (z != zones.end() && t.w > 0) {
                t.bed = {z->second[0] * t.w, z->second[1] * t.h, z->second[2] * t.w, z->second[3] * t.h};
                t.bed_source = "view";
            }
            trackmap[l.clip] = std::move(t);
        }
        else if (!race || l.is_exit()) std::fprintf(stderr, "bw-eval: no track for %s\n", l.clip.c_str());  // the race needs exits only
    }

    if (!one.empty()) {
        auto it = trackmap.find(one);
        if (it == trackmap.end()) return 1;
        std::printf("%s bed %.0f %.0f %.0f %.0f (%s)\n", one.c_str(), it->second.bed.x0, it->second.bed.y0,
                    it->second.bed.x1, it->second.bed.y1, it->second.bed_source.c_str());
        replay(it->second, th, true);
        return 0;
    }

    auto run = [&](const Thresholds& t, const std::string& split, std::vector<ClipResult>* keep) {
        Summary sum;
        for (const Label& l : labels) {
            if (split != "all" && l.split != split) continue;
            auto it = trackmap.find(l.clip);
            if (it == trackmap.end()) continue;
            ClipResult cr{&l, &it->second, replay(it->second, t)};
            accumulate(sum, cr);
            if (keep) keep->push_back(cr);
        }
        return sum;
    };

    if (sweep) {
        // Dev split only. Objective, most important first: no exit missed at
        // any sensitivity and as many falls called as possible; then exits
        // called at "edge" before standing; then fewest false calls and calls
        // for people who were never in bed; then the longest median lead.
        // (The first version of this objective did not count misses at the
        // "stands" setting or missed falls; a wider grid found settings that
        // traded both away for fewer nuisance calls, so they are now counted.)
        // The grid reaches past the previous optimum on every parameter that
        // sat on an edge. upright_trunk_deg stops at 50: it must stay below
        // lying_trunk_deg (55) or the in-between band that holds the last
        // posture disappears.
        struct Best { double score = -1e9; Thresholds t; } best;
        const std::vector<float> g_edge{0.3f, 0.4f, 0.5f, 0.7f, 0.9f}, g_drop{0.9f, 1.0f, 1.25f, 1.5f, 1.8f},
            g_up{30.0f, 40.0f, 45.0f, 50.0f}, g_hold{0.2f, 0.3f, 0.5f, 0.7f, 0.9f}, g_rise{0.2f, 0.3f, 0.45f},
            g_floor{-0.50f, -0.40f, -0.30f, -0.20f, -0.10f};
        std::vector<std::pair<double, Thresholds>> all;
        for (float edge : g_edge)
          for (float drop : g_drop)
            for (float upright : g_up)
              for (float hold : g_hold)
                for (float rise : g_rise)
                  for (float floor : g_floor) {
                            Thresholds t = th;
                            t.edge_drop = edge;
                            t.stand_drop = drop;
                            t.upright_trunk_deg = upright;
                            t.hold_exit_s = hold;
                            t.rise_min = rise;
                            t.floor_line = floor;
                            Summary s = run(t, "dev", nullptr);
                            const SensStats& e = s.s[1];
                            const double lead = median(e.leads);
                            const int missed = s.s[0].missed + s.s[1].missed + s.s[2].missed;
                            const double score = -300.0 * missed + 50.0 * s.falls_called + 100.0 * e.before_standing -
                                                 40.0 * (e.false_calls + s.s[2].false_calls) -
                                                 40.0 * (e.other_calls + s.s[2].other_calls) - 30.0 * s.floor_false +
                                                 (std::isnan(lead) ? 0 : lead);
                            all.push_back({score, t});
                            if (score > best.score) { best.score = score; best.t = t; }
                        }
        // How flat is the top? Settings within 0.5 of the best differ only in lead time.
        int ties = 0, near = 0;
        for (auto& a : all) {
            if (a.first == best.score) ++ties;
            if (a.first >= best.score - 0.5) ++near;
        }
        auto edge_of = [](const std::vector<float>& g, float v) {
            return v == g.front() ? " (lowest in grid)" : v == g.back() ? " (highest in grid)" : "";
        };
        std::printf("# %zu settings tried; %d tie the best score, %d are within 0.5 of it\n", all.size(), ties, near);
        std::printf("# edge_drop %.2f%s, stand_drop %.2f%s, upright_trunk_deg %.0f%s, hold_exit_s %.2f%s, rise_min %.2f%s, floor_line %.2f%s\n",
                    best.t.edge_drop, edge_of(g_edge, best.t.edge_drop), best.t.stand_drop, edge_of(g_drop, best.t.stand_drop),
                    best.t.upright_trunk_deg, edge_of(g_up, best.t.upright_trunk_deg), best.t.hold_exit_s,
                    edge_of(g_hold, best.t.hold_exit_s), best.t.rise_min, edge_of(g_rise, best.t.rise_min),
                    best.t.floor_line, edge_of(g_floor, best.t.floor_line));
        std::printf("# best on dev (score %.1f)\n%s", best.score, format_thresholds(best.t).c_str());
        print_summary("dev with best", run(best.t, "dev", nullptr));
        return 0;
    }

    if (race) {
        std::vector<ClipResult> results;
        run(th, only.empty() ? "all" : only, &results);
        pad_race(results, tracks.c_str());
        return 0;
    }

    std::vector<ClipResult> results;
    std::ostringstream js;
    js << "{\n  \"dataset\": \"GMDCSA24 (Alam et al. 2024, MIT licence), cam: single wall camera per room\",\n";
    js << "  \"thresholds\": {";
    {
        std::istringstream in(format_thresholds(th));
        std::string ln;
        bool first = true;
        while (std::getline(in, ln)) {
            const size_t eq = ln.find(" = ");
            js << (first ? "" : ", ") << "\"" << ln.substr(0, eq) << "\": " << ln.substr(eq + 3);
            first = false;
        }
    }
    js << "},\n  \"late_window_s\": " << kLateWindow << ",\n  \"splits\": {\n";
    const std::vector<std::string> splits = only.empty() ? std::vector<std::string>{"dev", "test", "all"}
                                                         : std::vector<std::string>{only};
    for (size_t i = 0; i < splits.size(); ++i) {
        const bool keep = splits[i] == "all" || splits.size() == 1;
        Summary s = run(th, splits[i], keep ? &results : nullptr);
        print_summary(splits[i].c_str(), s);
        js << "    \"" << splits[i] << "\": " << summary_json(s) << (i + 1 < splits.size() ? ",\n" : "\n");
    }
    js << "  },\n  \"clips\": [\n";
    for (size_t i = 0; i < results.size(); ++i) {
        const ClipResult& cr = results[i];
        js << "    {\"clip\": \"" << cr.label->clip << "\", \"split\": \"" << cr.label->split << "\", \"category\": \""
           << cr.label->category << "\", \"exit_t\": " << num(cr.label->exit_t < 0 ? NAN : cr.label->exit_t)
           << ", \"fall_t\": " << num(cr.label->fall_t < 0 ? NAN : cr.label->fall_t)
           << ", \"bed_zone\": \"" << cr.track->bed_source << "\", \"armed_at\": " << num(cr.r.armed_at < 0 ? NAN : cr.r.armed_at)
           << ", \"call_situp\": " << num(cr.r.first[0] < 0 ? NAN : cr.r.first[0])
           << ", \"call_edge\": " << num(cr.r.first[1] < 0 ? NAN : cr.r.first[1])
           << ", \"call_exit\": " << num(cr.r.first[2] < 0 ? NAN : cr.r.first[2])
           << ", \"call_floor\": " << num(cr.r.fall < 0 ? NAN : cr.r.fall)
           << ", \"edge_calls\": " << cr.r.onsets[1].size()
           << ", \"in_bed_from\": " << num(cr.label->in_bed_from)
           << ", \"not_found_from\": " << num(cr.r.lost_at < 0 ? NAN : cr.r.lost_at)
           << ", \"duration_s\": " << num(cr.track->duration())
           << ", \"unusable_s\": " << num(cr.r.unusable_s) << "}" << (i + 1 < results.size() ? ",\n" : "\n");
    }
    js << "  ]\n}\n";
    if (!out_path.empty()) {
        std::ofstream o(out_path);
        o << js.str();
        std::printf("wrote %s\n", out_path.c_str());
    }
    return 0;
}
