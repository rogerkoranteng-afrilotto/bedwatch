#include "config.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>

namespace bw {

namespace {
std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\"");
    if (a == std::string::npos) return "";
    const size_t b = s.find_last_not_of(" \t\r\"");
    return s.substr(a, b - a + 1);
}
}  // namespace

const BedConfig* WardConfig::bed(int id) const {
    for (const auto& b : beds)
        if (b.bed == id) return &b;
    return nullptr;
}

bool parse_sensitivity(const std::string& s, Sensitivity& out) {
    if (s == "situp" || s == "1") out = Sensitivity::SitUp;
    else if (s == "edge" || s == "2") out = Sensitivity::Edge;
    else if (s == "exit" || s == "3") out = Sensitivity::Exit;
    else return false;
    return true;
}

bool parse_ward(const std::string& text, WardConfig& out, std::string& err) {
    std::istringstream in(text);
    std::string raw;
    int lineno = 0;
    BedConfig* cur = nullptr;
    auto fail = [&](const std::string& why) {
        err = "line " + std::to_string(lineno) + ": " + why;
        return false;
    };
    while (std::getline(in, raw)) {
        ++lineno;
        const size_t hash = raw.find('#');
        std::string line = trim(hash == std::string::npos ? raw : raw.substr(0, hash));
        if (line.empty()) continue;
        if (line.front() == '[') {
            int id = 0;
            if (std::sscanf(line.c_str(), "[bed %d]", &id) != 1) return fail("expected [bed N]");
            if (id < 1 || id > kMaxBeds) return fail("bed number must be 1.." + std::to_string(kMaxBeds));
            for (const auto& b : out.beds)
                if (b.bed == id) return fail("bed " + std::to_string(id) + " defined twice");
            out.beds.emplace_back();
            cur = &out.beds.back();
            cur->bed = id;
            cur->label = "Bed " + std::to_string(id);
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) return fail("expected key = value");
        const std::string key = trim(line.substr(0, eq));
        const std::string val = trim(line.substr(eq + 1));
        if (!cur) {
            if (key == "ward") out.name = val;
            else if (key == "watchdog_ms") out.watchdog_ms = static_cast<uint32_t>(std::stoul(val));
            else return fail("unknown ward key '" + key + "'");
            continue;
        }
        if (key == "label") cur->label = val;
        else if (key == "source") cur->source = val;
        else if (key == "zone") {
            float z[4];
            if (std::sscanf(val.c_str(), "%f %f %f %f", &z[0], &z[1], &z[2], &z[3]) != 4)
                return fail("zone needs four numbers: x0 y0 x1 y1 (fractions of the frame)");
            if (!(z[0] >= 0 && z[1] >= 0 && z[2] <= 1 && z[3] <= 1 && z[2] > z[0] && z[3] > z[1]))
                return fail("zone must satisfy 0 <= x0 < x1 <= 1 and 0 <= y0 < y1 <= 1");
            for (int i = 0; i < 4; ++i) cur->zone[i] = z[i];
        } else if (key == "sensitivity") {
            if (!parse_sensitivity(val, cur->sensitivity)) return fail("sensitivity is situp, edge or exit");
        } else if (key == "deadline_ms") {
            const long v = std::stol(val);
            if (v < 100 || v > 10000) return fail("deadline_ms must be 100..10000");
            cur->deadline_ms = static_cast<uint32_t>(v);
        } else if (key == "cant_see_s") {
            cur->cant_see_s = std::stof(val);
        } else if (key == "startup_grace_s") {
            cur->startup_grace_s = std::stof(val);
        } else if (key == "restart_grace_s") {
            cur->restart_grace_s = std::stof(val);
        } else if (key == "lost_latch_s") {
            cur->lost_latch_s = std::stof(val);
        } else if (key == "loop") {
            // Replay sources only: start the clip again at its end instead of exiting.
            if (val != "yes" && val != "no") return fail("loop is yes or no");
            cur->loop = val == "yes";
        } else {
            return fail("unknown bed key '" + key + "'");
        }
    }
    if (out.beds.empty()) {
        err = "no [bed N] sections";
        return false;
    }
    return true;
}

namespace {
struct TField {
    const char* key;
    float Thresholds::*f;
};
const TField kFields[] = {
    {"min_joint_score", &Thresholds::min_joint_score},   {"lying_trunk_deg", &Thresholds::lying_trunk_deg},
    {"upright_trunk_deg", &Thresholds::upright_trunk_deg}, {"hip_in_bed_tol", &Thresholds::hip_in_bed_tol},
    {"feet_over_edge", &Thresholds::feet_over_edge},     {"edge_drop", &Thresholds::edge_drop},
    {"knee_straight_deg", &Thresholds::knee_straight_deg},
    {"stand_drop", &Thresholds::stand_drop},             {"away_hip_out", &Thresholds::away_hip_out},
    {"floor_line", &Thresholds::floor_line},             {"rise_min", &Thresholds::rise_min},   {"hold_s", &Thresholds::hold_s},
    {"hold_exit_s", &Thresholds::hold_exit_s},           {"arm_s", &Thresholds::arm_s},
    {"disarm_empty_s", &Thresholds::disarm_empty_s},     {"unclear_s", &Thresholds::unclear_s},
    {"lost_s", &Thresholds::lost_s},
};
}  // namespace

bool parse_thresholds(const std::string& text, Thresholds& out, std::string& err) {
    std::istringstream in(text);
    std::string raw;
    int lineno = 0;
    while (std::getline(in, raw)) {
        ++lineno;
        const size_t hash = raw.find('#');
        std::string line = trim(hash == std::string::npos ? raw : raw.substr(0, hash));
        if (line.empty()) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            err = "line " + std::to_string(lineno) + ": expected key = value";
            return false;
        }
        const std::string key = trim(line.substr(0, eq));
        const std::string val = trim(line.substr(eq + 1));
        if (key == "min_joints") {
            out.min_joints = std::stoi(val);
            continue;
        }
        bool found = false;
        for (const auto& f : kFields) {
            if (key == f.key) {
                out.*(f.f) = std::stof(val);
                found = true;
            }
        }
        if (!found) {
            err = "line " + std::to_string(lineno) + ": unknown threshold '" + key + "'";
            return false;
        }
    }
    return true;
}

bool load_thresholds(const std::string& path, Thresholds& out, std::string& err) {
    std::ifstream f(path);
    if (!f) {
        err = "cannot open " + path;
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    return parse_thresholds(ss.str(), out, err);
}

std::string format_thresholds(const Thresholds& t) {
    std::string s;
    char line[96];
    std::snprintf(line, sizeof line, "min_joints = %d\n", t.min_joints);
    s += line;
    for (const auto& f : kFields) {
        std::snprintf(line, sizeof line, "%s = %.3f\n", f.key, static_cast<double>(t.*(f.f)));
        s += line;
    }
    return s;
}

bool load_ward(const std::string& path, WardConfig& out, std::string& err) {
    std::ifstream f(path);
    if (!f) {
        err = "cannot open " + path;
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    return parse_ward(ss.str(), out, err);
}

}  // namespace bw
