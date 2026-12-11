// Posture of one patient relative to one bed, from 17 COCO keypoints.
//
// Everything here works on keypoint coordinates in image pixels plus the bed
// zone that was set up for the camera. No pixels, no model, no clock: the
// caller passes the frame time in, so the same code runs live in the eye and
// offline in the evaluation over saved keypoint tracks.
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <string>

#include "protocol.hpp"

namespace bw {

// COCO-17 joint order (what RTMPose emits).
enum Joint : int {
    NOSE = 0, L_EYE, R_EYE, L_EAR, R_EAR,
    L_SHOULDER, R_SHOULDER, L_ELBOW, R_ELBOW, L_WRIST, R_WRIST,
    L_HIP, R_HIP, L_KNEE, R_KNEE, L_ANKLE, R_ANKLE,
};

struct Kp {
    float x = 0, y = 0, s = 0;  // image pixels, confidence 0..1
};

struct Pose {
    bool present = false;       // a person box was found (or coasted)
    std::array<Kp, kKeypoints> k{};
};

// The bed as the camera sees it: an axis-aligned box in image pixels.
struct BedZone {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float width() const { return x1 - x0; }
    float height() const { return y1 - y0; }
    bool valid() const { return x1 > x0 + 1 && y1 > y0 + 1; }
    // Distance of (x, y) outside the box, 0 if inside.
    float outside(float x, float y) const;
    // Bed-relative coordinates: (0,0) top-left, (1,1) bottom-right.
    Keypoint2 relative(const Kp& p) const;
};

struct Thresholds {
    float min_joint_score = 0.30f;   // a joint below this was not seen
    int min_joints = 6;              // fewer visible joints = pose unclear
    float lying_trunk_deg = 55.0f;   // trunk this far from vertical = lying
    float upright_trunk_deg = 40.0f; // trunk this close to vertical = upright
    float hip_in_bed_tol = 0.30f;    // hips within this many torso lengths of the bed
    float feet_over_edge = 0.20f;    // ankles/knees this far outside the bed (torso lengths)
    float edge_drop = 0.70f;         // ankles this far below the hips = legs hanging off the mattress
    float knee_straight_deg = 150.0f;// knee angle above this = standing leg
    float stand_drop = 1.25f;        // ankles this far below the hips (torso lengths) = legs under the body
    float away_hip_out = 0.60f;      // hips this far from the bed = out of bed
    float floor_line = -0.20f;       // hips lower than this (bed heights from the zone's bottom edge) are on the floor, not the mattress
    float rise_min = 0.30f;          // hips lifted this far above their seated height (torso lengths) = rising to stand
    float hold_s = 0.40f;            // a posture must hold this long before it is committed
    float hold_exit_s = 0.25f;       // ...shorter for the postures that call
    float arm_s = 1.00f;             // settled in bed this long = alarm armed
    float disarm_empty_s = 10.0f;    // nobody in view this long AFTER the patient was seen getting up = disarmed
    float unclear_s = 1.50f;         // no readable pose this long while someone is there
    float lost_s = 5.0f;             // armed, patient last seen in bed, nobody in view this long = "can't find the patient"
};

// One frame's measurements, kept for the reason string and the evaluation.
struct Features {
    bool person = false;
    int visible = 0;
    bool torso = false;
    float trunk_deg = 0;   // 0 = upright, 90 = lying
    float knee_deg = 0;    // smaller of the visible knee angles, 0 if none
    float torso_px = 0;
    float hip_out = 0;     // hips outside the bed, torso lengths
    float feet_out = 0;    // furthest ankle/knee outside the bed, torso lengths
    float feet_drop = 0;   // lowest ankle below the hips, torso lengths
    float hip_below = 0;   // hips below the bed's lower edge, bed heights (negative = above it)
    float hip_x = 0, hip_y = 0;
    float hip_rise = 0;    // hips above their seated height, torso lengths (set by BedMonitor)
    bool seated_ref = false; // BedMonitor has seen where the hips rest on the mattress
    bool feet_seen = false;
};

Features measure(const Pose& pose, const BedZone& bed, const Thresholds& t);

// Single-frame posture from features; Unknown if the frame is ambiguous.
Posture classify(const Features& f, Posture previous, const Thresholds& t);

// Commits postures that hold, arms when the patient is settled in bed, and
// turns the committed posture into a bed-exit stage.
class BedMonitor {
public:
    explicit BedMonitor(Thresholds t = {}) : t_(t) {}

    struct Reading {
        Posture posture = Posture::Unknown;
        Stage stage = Stage::None;
        bool armed = false;
        bool unclear = false;     // a person is there but the pose has been unreadable for unclear_s
        bool lost = false;        // armed, but the patient has not been seen for lost_s and was
                                  // never seen getting up: the detector lost them, or they left unseen
        float stage_since_s = 0;
        Features f;
        std::string reason;
    };

    // Feed one frame. time_s must not go backwards.
    Reading update(const Pose& pose, const BedZone& bed, double time_s);
    // A frame we could not use (dark, blocked). Keeps timers honest.
    Reading skip(double time_s);

    const Thresholds& thresholds() const { return t_; }
    Posture posture() const { return committed_; }
    bool armed() const { return armed_; }

    // Staff cleared a "can't find the patient" call: forget the patient; the
    // bed re-arms when someone settles in it.
    void disarm();
    // A restarted eye, told by the aggregator that the bed was armed.
    void force_arm();

private:
    Thresholds t_;
    Posture committed_ = Posture::Unknown;
    Posture candidate_ = Posture::Unknown;
    double candidate_since_ = 0;
    double committed_since_ = 0;
    double settled_since_ = -1;
    double empty_since_ = -1;
    double unclear_since_ = -1;
    Posture last_seen_ = Posture::Unknown;  // last committed posture with someone in view
    float seat_y_ = 0;     // hip height while sitting in bed (EMA), image pixels
    bool seat_valid_ = false;
    bool armed_ = false;
    Stage stage_ = Stage::None;
    double stage_since_ = 0;
    Reading last_;
};

Stage stage_for(Posture p, bool armed);
std::string describe(Posture p, const Features& f);

}  // namespace bw
