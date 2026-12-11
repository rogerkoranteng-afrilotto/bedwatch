// Can this camera see the bed? Graded on every frame before any pose is trusted.
//
//   Dark     mean brightness and the share of near-black pixels
//   Blocked  almost no edges anywhere: a covered lens, a curtain, condensation
//   Moved    the room has shifted against a reference taken at setup, so
//            the bed zone no longer points at the bed
//   Frozen   the camera keeps handing over the same picture (a stuck buffer or
//            a hung sensor pipeline): a real sensor never repeats a frame
//            byte for byte, and camapi frames carry a timestamp that must move
//
// The reference is a 64x48 edge-magnitude map, used for phase correlation.
// It is not a picture of anyone: it goes to the aggregator once, so an eye
// restarted after the camera was knocked compares against the setup view
// instead of learning the knocked view as the truth. It is never written.
#pragma once

#include <opencv2/core.hpp>

#include "protocol.hpp"

namespace bw {

struct ViewParams {
    float dark_mean = 28.0f;        // 0..255 mean of the grey frame
    float dark_fraction = 0.80f;    // share of pixels below 24
    float blocked_detail = 2.0f;    // mean |Laplacian| on the 160x120 grey frame
    float moved_px = 4.0f;          // shift on the 64x48 edge map (~6% of the frame)
    float moved_hold_s = 2.0f;      // shift must persist this long
    float reference_s = 1.0f;       // learn the reference over the first usable second
    float frozen_s = 3.0f;          // identical frames this long = frozen camera
};

struct ViewStats {
    float mean = 0, dark_fraction = 0, detail = 0, shift = 0, response = 0;
};

class ViewCheck {
public:
    explicit ViewCheck(ViewParams p = {}) : p_(p) {}
    // repeated: the capture says this frame carries the same sensor timestamp
    // as the one before.
    View assess(const cv::Mat& bgr, double t, bool repeated = false);
    const ViewStats& stats() const { return s_; }
    void reset_reference() { ref_frames_ = 0; ref_ = cv::Mat(); ref_done_ = false; ref_start_ = -1; moved_since_ = -1; }
    // Use a reference learned earlier (by an eye that ran before this one).
    void set_reference(const float* edge, int w, int h);
    bool has_reference() const { return ref_done_; }
    // Copies the learned reference (w*h floats). False until it is learned.
    bool reference(float* edge, int w, int h) const;

private:
    ViewParams p_;
    ViewStats s_;
    cv::Mat ref_;       // 64x48 CV_32F edge map, accumulated
    int ref_frames_ = 0;
    double ref_start_ = -1;
    bool ref_done_ = false;
    double moved_since_ = -1;
    double frozen_since_ = -1;
    cv::Mat prev_small_;
    cv::Mat window_;
};

}  // namespace bw
