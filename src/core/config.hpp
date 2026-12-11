// The ward file: which beds exist, where each camera's bed is, and how
// sensitive each bed's alarm is. Read once at start-up by every process.
#pragma once

#include <string>
#include <vector>

#include "callmux.hpp"
#include "posture.hpp"

namespace bw {

struct WardConfig {
    std::string name = "ward";
    uint32_t watchdog_ms = 500;   // /dev/nursecall fails safe after this much controller silence
    std::vector<BedConfig> beds;
    const BedConfig* bed(int id) const;
};

// Returns false and sets err (with a line number) on any malformed line.
bool parse_ward(const std::string& text, WardConfig& out, std::string& err);
bool load_ward(const std::string& path, WardConfig& out, std::string& err);
bool parse_sensitivity(const std::string& s, Sensitivity& out);

// Posture thresholds as "key = value" lines (config/thresholds.conf). Unknown
// keys are errors so a typo cannot silently fall back to a default.
bool parse_thresholds(const std::string& text, Thresholds& out, std::string& err);
bool load_thresholds(const std::string& path, Thresholds& out, std::string& err);
std::string format_thresholds(const Thresholds& t);

}  // namespace bw
