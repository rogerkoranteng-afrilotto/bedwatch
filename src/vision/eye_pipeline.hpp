// One bed camera's per-frame work, independent of where frames come from:
// view check -> pose -> posture state machine -> BedReport.
// The frame is borrowed for the duration of process() and not kept.
#pragma once

#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "pose_engine.hpp"
#include "posture.hpp"
#include "protocol.hpp"
#include "view_check.hpp"

namespace bw {

struct EyeConfig {
    int bed = 1;
    float zone[4] = {0, 0, 1, 1};  // bed box, fractions of the frame
    int detect_every = 3;          // detector on 1 frame in N, track in between
    Thresholds thresholds;
    ViewParams view;
};

class EyePipeline {
public:
    EyePipeline(const EyeConfig& cfg, PoseEngine& engine);
    BedReport process(const cv::Mat& bgr, uint64_t t_capture_ns, double t_s, uint32_t seq, bool repeated = false);
    // A frame never arrived (capture timeout): report NoCamera without a pose.
    BedReport no_frame(uint64_t t_ns, double t_s, uint32_t seq);
    // What the aggregator remembered about this bed when we said hello.
    void welcome(const EyeWelcome& w);
    // Staff cleared "can't find the patient".
    void disarm() { monitor_.disarm(); }
    // True once, when a freshly learned view reference is ready to hand over.
    bool take_reference(ViewRef& out);
    const BedZone& zone() const { return zone_; }
    const Pose& last_pose() const { return last_pose_; }
    const BedMonitor::Reading& last_reading() const { return reading_; }

private:
    EyeConfig cfg_;
    PoseEngine& engine_;
    BedMonitor monitor_;
    ViewCheck view_;
    BedZone zone_;
    int frame_w_ = 0, frame_h_ = 0;
    Pose last_pose_;
    BedMonitor::Reading reading_;
    std::vector<float> given_ref_;  // from the aggregator, applied at the first frame
    bool ref_sent_ = false;
};

}  // namespace bw
