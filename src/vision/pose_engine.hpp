// The only code that ever looks at a picture of a patient.
//
// YOLOX-tiny (Apache-2.0, Megvii) finds people (and, once at setup, the bed);
// RTMPose-t (Apache-2.0, OpenMMLab) reads 17 joints from the patient's box.
// Both run on ONNX Runtime's CPU provider, which QNX 8.0 ships as the
// `onnxruntime` apk. estimate() keeps no reference to the frame it was given.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "posture.hpp"

namespace bw {

struct Box {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, score = 0;
    int cls = -1;
    float area() const { return (x1 - x0) * (y1 - y0); }
};

// Pure helpers, unit-tested without a model.
cv::Mat letterbox(const cv::Mat& bgr, int size, float& ratio);
std::vector<Box> decode_yolox(const float* out, int anchors, int stride_row, int input, float ratio,
                              float score_min, int want_cls);
std::vector<Box> nms(std::vector<Box> boxes, float iou);
// MMPose top-down crop: pad 1.25, fix aspect to the model input. 2x3 forward warp.
cv::Mat crop_affine(const Box& b, int in_w, int in_h, float padding = 1.25f);
void decode_simcc(const float* sx, int nx, const float* sy, int ny, int joints, float split, float* xy, float* score);
// The patient is the person on the bed, not the largest person in the room.
int pick_patient(const std::vector<Box>& people, const BedZone& bed);

class PoseEngine {
public:
    PoseEngine();
    ~PoseEngine();
    bool load(const std::string& model_dir, int threads, std::string& err);
    // One detector and one pose run on a black frame: ONNX Runtime does its
    // lazy set-up on the first Run(), which took over 2 s with four eyes
    // starting at once on the QEMU target. Done before HAM starts watching.
    // Returns the time it took, in ms.
    double warm_up();

    // One frame in, one pose out. detect=false reuses the last box (tracking
    // between detector runs); the detector runs anyway if the track is lost.
    Pose estimate(const cv::Mat& bgr, const BedZone& bed, bool detect = true);
    // Setup only: the most confident COCO "bed" in the frame.
    bool find_bed(const cv::Mat& bgr, Box& out);

    float detect_ms() const { return detect_ms_; }
    float pose_ms() const { return pose_ms_; }
    bool detector_ran() const { return detector_ran_; }

private:
    std::vector<Box> detect(const cv::Mat& bgr, int want_cls, float score_min);
    bool keypoints(const cv::Mat& bgr, const Box& b, Pose& out);

    struct Impl;
    std::unique_ptr<Impl> impl_;
    Box last_box_;
    bool have_box_ = false;
    int coasting_ = 0;
    float detect_ms_ = 0, pose_ms_ = 0;
    bool detector_ran_ = false;
};

}  // namespace bw
