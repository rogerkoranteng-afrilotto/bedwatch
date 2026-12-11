#include "eye_pipeline.hpp"

#include <chrono>
#include <cstring>

namespace bw {

EyePipeline::EyePipeline(const EyeConfig& cfg, PoseEngine& engine)
    : cfg_(cfg), engine_(engine), monitor_(cfg.thresholds), view_(cfg.view) {}

static BedReport blank(int bed, uint32_t seq, uint64_t t_capture_ns) {
    BedReport r;
    std::memset(&r, 0, sizeof r);
    init_header(r, MSG_BED_REPORT);
    r.bed = static_cast<uint8_t>(bed);
    r.seq = seq;
    r.t_capture_ns = t_capture_ns;
    return r;
}

void EyePipeline::welcome(const EyeWelcome& w) {
    if (w.armed) monitor_.force_arm();
    if (w.have_ref) {
        given_ref_.assign(w.edge, w.edge + kRefW * kRefH);
        ref_sent_ = true;  // the aggregator already has the setup reference
        if (frame_w_) view_.set_reference(given_ref_.data(), kRefW, kRefH);
    } else {
        ref_sent_ = false;  // a fresh aggregator: hand ours over once it is learned
    }
}

bool EyePipeline::take_reference(ViewRef& out) {
    if (ref_sent_ || !view_.has_reference()) return false;
    std::memset(&out, 0, sizeof out);
    init_header(out, MSG_VIEW_REF);
    out.bed = static_cast<uint8_t>(cfg_.bed);
    if (!view_.reference(out.edge, kRefW, kRefH)) return false;
    ref_sent_ = true;
    return true;
}

BedReport EyePipeline::process(const cv::Mat& bgr, uint64_t t_capture_ns, double t, uint32_t seq, bool repeated) {
    if (bgr.cols != frame_w_ || bgr.rows != frame_h_) {
        frame_w_ = bgr.cols;
        frame_h_ = bgr.rows;
        zone_ = {cfg_.zone[0] * frame_w_, cfg_.zone[1] * frame_h_, cfg_.zone[2] * frame_w_, cfg_.zone[3] * frame_h_};
        view_.reset_reference();
        if (!given_ref_.empty()) view_.set_reference(given_ref_.data(), kRefW, kRefH);
    }
    BedReport r = blank(cfg_.bed, seq, t_capture_ns);
    View v = view_.assess(bgr, t, repeated);

    const auto t0 = std::chrono::steady_clock::now();
    if (v == View::Ok) {
        last_pose_ = engine_.estimate(bgr, zone_, seq % static_cast<uint32_t>(cfg_.detect_every) == 0);
        reading_ = monitor_.update(last_pose_, zone_, t);
        if (reading_.unclear) v = View::Unclear;
        else if (reading_.lost) v = View::NotFound;
    } else {
        last_pose_ = Pose{};
        reading_ = monitor_.skip(t);
    }
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    r.infer_us = static_cast<uint16_t>(us > 65535 ? 65535 : us);

    r.posture = static_cast<uint8_t>(reading_.posture);
    r.view = static_cast<uint8_t>(v);
    r.stage = static_cast<uint8_t>(reading_.stage);
    r.armed = reading_.armed ? 1 : 0;
    r.person = last_pose_.present ? 1 : 0;
    r.trunk_deg = reading_.f.trunk_deg;
    r.knee_deg = reading_.f.knee_deg;
    r.stage_since_s = reading_.stage_since_s;
    const std::string why = v == View::Ok ? reading_.reason : view_name(v);
    std::strncpy(r.reason, why.c_str(), sizeof r.reason - 1);
    for (int j = 0; j < kKeypoints; ++j) r.kp[j] = zone_.relative(last_pose_.k[j]);
    if (!last_pose_.present)
        for (auto& k : r.kp) k.s = 0;
    return r;
}

BedReport EyePipeline::no_frame(uint64_t t_ns, double t, uint32_t seq) {
    BedReport r = blank(cfg_.bed, seq, t_ns);
    reading_ = monitor_.skip(t);
    r.posture = static_cast<uint8_t>(reading_.posture);
    r.view = static_cast<uint8_t>(View::NoCamera);
    r.stage = static_cast<uint8_t>(reading_.stage);
    r.armed = reading_.armed ? 1 : 0;
    std::strncpy(r.reason, "no frame from the camera", sizeof r.reason - 1);
    return r;
}

}  // namespace bw
