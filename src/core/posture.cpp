#include "posture.hpp"

#include <algorithm>
#include <cmath>

namespace bw {

namespace {

constexpr float kRadToDeg = 57.2957795f;

bool seen(const Kp& p, const Thresholds& t) { return p.s >= t.min_joint_score; }

// Mean of whichever of the pair is visible. Returns false if neither is.
bool midpoint(const Kp& a, const Kp& b, const Thresholds& t, float& x, float& y) {
    const bool va = seen(a, t), vb = seen(b, t);
    if (va && vb) { x = (a.x + b.x) / 2; y = (a.y + b.y) / 2; return true; }
    if (va) { x = a.x; y = a.y; return true; }
    if (vb) { x = b.x; y = b.y; return true; }
    return false;
}

float joint_angle(const Kp& a, const Kp& mid, const Kp& b) {
    const float ux = a.x - mid.x, uy = a.y - mid.y;
    const float vx = b.x - mid.x, vy = b.y - mid.y;
    const float nu = std::hypot(ux, uy), nv = std::hypot(vx, vy);
    if (nu < 1e-3f || nv < 1e-3f) return 0;
    float c = (ux * vx + uy * vy) / (nu * nv);
    c = std::clamp(c, -1.0f, 1.0f);
    return std::acos(c) * kRadToDeg;
}

bool calls(Posture p) {
    return p == Posture::AtEdge || p == Posture::Standing || p == Posture::OutOfBed ||
           p == Posture::OnFloor;
}

// Supported by the bed: lying, sitting up, or sitting on the edge.
bool settled(Posture p) { return p == Posture::Lying || p == Posture::SittingUp || p == Posture::AtEdge; }

}  // namespace

float BedZone::outside(float x, float y) const {
    const float dx = std::max({x0 - x, 0.0f, x - x1});
    const float dy = std::max({y0 - y, 0.0f, y - y1});
    return std::hypot(dx, dy);
}

Keypoint2 BedZone::relative(const Kp& p) const {
    Keypoint2 r{};
    r.x = valid() ? (p.x - x0) / width() : 0;
    r.y = valid() ? (p.y - y0) / height() : 0;
    r.s = p.s;
    return r;
}

Features measure(const Pose& pose, const BedZone& bed, const Thresholds& t) {
    Features f;
    f.person = pose.present;
    if (!pose.present) return f;
    for (const Kp& p : pose.k) f.visible += seen(p, t) ? 1 : 0;

    float sx, sy, hx, hy;
    const bool sh = midpoint(pose.k[L_SHOULDER], pose.k[R_SHOULDER], t, sx, sy);
    const bool hp = midpoint(pose.k[L_HIP], pose.k[R_HIP], t, hx, hy);
    if (!sh || !hp) return f;
    f.torso_px = std::hypot(sx - hx, sy - hy);
    if (f.torso_px < 4.0f) return f;
    f.torso = true;
    f.hip_x = hx;
    f.hip_y = hy;

    // Angle of the hip->shoulder vector from image "up". Shoulders below the
    // hips (bent double, or head-down) reads as more than 90 degrees.
    f.trunk_deg = std::atan2(std::fabs(sx - hx), hy - sy) * kRadToDeg;

    float knee = 0;
    const int sides[2][3] = {{L_HIP, L_KNEE, L_ANKLE}, {R_HIP, R_KNEE, R_ANKLE}};
    for (const auto& s : sides) {
        const Kp &h = pose.k[s[0]], &k = pose.k[s[1]], &a = pose.k[s[2]];
        if (seen(h, t) && seen(k, t) && seen(a, t)) {
            const float ang = joint_angle(h, k, a);
            knee = knee == 0 ? ang : std::min(knee, ang);
        }
    }
    f.knee_deg = knee;

    f.hip_out = bed.valid() ? bed.outside(hx, hy) / f.torso_px : 0;
    f.hip_below = bed.valid() ? (hy - bed.y1) / bed.height() : 0;

    // Feet: ankles if we have them, knees otherwise.
    float out = 0, drop = -1e9f;
    bool any = false;
    for (int j : {L_ANKLE, R_ANKLE}) {
        const Kp& p = pose.k[j];
        if (!seen(p, t)) continue;
        any = true;
        out = std::max(out, bed.valid() ? bed.outside(p.x, p.y) / f.torso_px : 0.0f);
        drop = std::max(drop, (p.y - hy) / f.torso_px);
    }
    if (!any) {
        for (int j : {L_KNEE, R_KNEE}) {
            const Kp& p = pose.k[j];
            if (!seen(p, t)) continue;
            any = true;
            out = std::max(out, bed.valid() ? bed.outside(p.x, p.y) / f.torso_px : 0.0f);
        }
    }
    f.feet_seen = any;
    f.feet_out = out;
    f.feet_drop = drop > -1e8f ? drop : 0;
    return f;
}

Posture classify(const Features& f, Posture previous, const Thresholds& t) {
    if (!f.person || f.visible < t.min_joints || !f.torso) return Posture::Unknown;

    // The bed zone runs from the far side of the mattress down to where the
    // bed meets the floor. Hips at or below that line are on the floor.
    const bool low = f.hip_below > t.floor_line;
    if (f.trunk_deg >= t.lying_trunk_deg) {
        // Trunk level but ankles far below the hips: bent over on their feet
        // (picking something up, touching their toes), not lying down.
        // If we know where the hips rest on the mattress and they have not
        // lifted, this is leaning forward from the edge (reaching for the floor).
        if (f.feet_seen && f.feet_drop >= t.stand_drop) {
            if (f.seated_ref && f.hip_rise < t.rise_min && !low) return Posture::AtEdge;
            return low ? Posture::OutOfBed : Posture::Standing;
        }
        if (low) return Posture::OnFloor;
        if (f.hip_out <= t.hip_in_bed_tol) return Posture::Lying;
        return Posture::Unknown;  // bent over beside the bed: not enough to say
    }
    if (f.trunk_deg > t.upright_trunk_deg) {
        // Between upright and lying: keep what we had rather than flicker.
        return previous;
    }

    const bool legs_under = f.feet_seen && f.feet_drop >= t.stand_drop;
    const bool straight = f.knee_deg >= t.knee_straight_deg;
    // Standing: once the seated hip height is known, the hips must have lifted
    // from it (leg length in the image depends too much on the camera); before
    // that, legs straight and under the body.
    const bool standing_leg =
        f.seated_ref ? f.hip_rise >= t.rise_min && (!f.feet_seen || f.feet_drop >= t.edge_drop)
                     : legs_under && (straight || f.knee_deg == 0);

    if (f.hip_out >= t.away_hip_out) return Posture::OutOfBed;
    if (low) return Posture::OutOfBed;  // sitting or kneeling on the floor: not in bed
    if (f.hip_out > t.hip_in_bed_tol) return standing_leg ? Posture::Standing : Posture::AtEdge;
    if (standing_leg) return Posture::Standing;
    // Legs over the edge: feet outside the bed zone (camera looking along the
    // bed), or ankles hanging well below the hips (camera facing the long side,
    // where the feet stay inside the zone).
    if (f.feet_out > t.feet_over_edge) return Posture::AtEdge;
    if (f.feet_seen && f.feet_drop >= t.edge_drop) {
        // Hanging legs with a straight knee, and no seated height to compare
        // against yet: someone standing at the bedside, not sitting on it.
        if (!f.seated_ref && straight) return Posture::Standing;
        return Posture::AtEdge;
    }
    return Posture::SittingUp;
}

Stage stage_for(Posture p, bool armed) {
    if (p == Posture::OnFloor) return Stage::Fall;
    if (!armed) return Stage::None;
    switch (p) {
        case Posture::SittingUp: return Stage::Watch;
        case Posture::AtEdge: return Stage::PreExit;
        case Posture::Standing:
        case Posture::OutOfBed: return Stage::Exit;
        default: return Stage::None;
    }
}

std::string describe(Posture p, const Features&) {
    // Plain words for the nurse board. Angles stay in the report fields and
    // the service log, not in the sentence a nurse reads.
    switch (p) {
        case Posture::Lying: return "lying in bed";
        case Posture::SittingUp: return "sat up in bed";
        case Posture::AtEdge: return "legs over the edge of the bed";
        case Posture::Standing: return "standing at the bedside";
        case Posture::OutOfBed: return "up and away from the bed";
        case Posture::OnFloor: return "on the floor beside the bed";
        case Posture::Empty: return "nobody in view";
        default: return "assessing";
    }
}

BedMonitor::Reading BedMonitor::update(const Pose& pose, const BedZone& bed, double t) {
    Reading r;
    r.f = measure(pose, bed, t_);

    if (r.f.torso && seat_valid_) {
        r.f.hip_rise = (seat_y_ - r.f.hip_y) / r.f.torso_px;
        r.f.seated_ref = true;
    }
    Posture raw;
    if (!pose.present) {
        raw = Posture::Empty;
    } else {
        raw = classify(r.f, committed_, t_);
    }
    // Learn the seated hip height while the patient sits in bed, slowly, and
    // not from frames that are already rising.
    const bool sitting = committed_ == Posture::SittingUp || committed_ == Posture::AtEdge;
    if (sitting && (raw == Posture::SittingUp || raw == Posture::AtEdge) && r.f.torso &&
        r.f.hip_rise < t_.rise_min / 2) {
        seat_y_ = seat_valid_ ? 0.9f * seat_y_ + 0.1f * r.f.hip_y : r.f.hip_y;
        seat_valid_ = true;
    } else if (committed_ == Posture::Lying || committed_ == Posture::Empty || committed_ == Posture::OutOfBed) {
        seat_valid_ = false;
    }

    // A person we cannot read is not the same as an empty bed.
    if (pose.present && raw == Posture::Unknown) {
        if (unclear_since_ < 0) unclear_since_ = t;
    } else {
        unclear_since_ = -1;
    }

    if (raw != Posture::Unknown) {
        if (raw != candidate_) {
            candidate_ = raw;
            candidate_since_ = t;
        }
        const double hold = calls(candidate_) ? t_.hold_exit_s : t_.hold_s;
        if (candidate_ != committed_ && t - candidate_since_ >= hold) {
            committed_ = candidate_;
            committed_since_ = t;
        }
    }

    if (settled(committed_)) {
        if (settled_since_ < 0) settled_since_ = committed_since_;
        if (t - settled_since_ >= t_.arm_s) armed_ = true;
    } else {
        settled_since_ = -1;
    }
    if (committed_ != Posture::Empty && committed_ != Posture::Unknown) last_seen_ = committed_;
    bool lost = false;
    if (committed_ == Posture::Empty) {
        if (empty_since_ < 0) empty_since_ = t;
        // Nobody in view is only an empty bed if we saw them leave. If the
        // patient was last seen in (or on the edge of) the bed, the detector
        // has lost them, or they went without being seen: say so, stay armed.
        const bool left_seen = last_seen_ == Posture::Standing || last_seen_ == Posture::OutOfBed ||
                               last_seen_ == Posture::OnFloor;
        if (left_seen || !armed_) {
            if (t - empty_since_ >= t_.disarm_empty_s) armed_ = false;
        } else if (t - empty_since_ >= t_.lost_s) {
            lost = true;
        }
    } else {
        empty_since_ = -1;
    }

    const Stage s = stage_for(committed_, armed_);
    if (s != stage_) {
        stage_ = s;
        stage_since_ = t;
    }

    r.posture = committed_;
    r.stage = stage_;
    r.armed = armed_;
    r.unclear = unclear_since_ >= 0 && t - unclear_since_ >= t_.unclear_s;
    r.lost = lost;
    r.stage_since_s = static_cast<float>(t - stage_since_);
    r.reason = describe(committed_, r.f);
    last_ = r;
    return r;
}

void BedMonitor::disarm() {
    armed_ = false;
    settled_since_ = -1;
    empty_since_ = -1;
    last_seen_ = Posture::Unknown;
    stage_ = Stage::None;
    last_.armed = false;
    last_.lost = false;
    last_.stage = Stage::None;
}

void BedMonitor::force_arm() {
    armed_ = true;
    last_.armed = true;
}

BedMonitor::Reading BedMonitor::skip(double t) {
    Reading r = last_;
    r.f = Features{};
    r.stage_since_s = static_cast<float>(t - stage_since_);
    // The candidate does not advance on a frame we could not use.
    candidate_since_ = std::max(candidate_since_, t);
    return r;
}

}  // namespace bw
