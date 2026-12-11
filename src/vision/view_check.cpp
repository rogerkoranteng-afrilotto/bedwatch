#include "view_check.hpp"

#include <cmath>
#include <cstring>

#include <opencv2/imgproc.hpp>

namespace bw {

namespace {
cv::Mat edge_map(const cv::Mat& grey) {
    cv::Mat small, gx, gy, mag;
    cv::resize(grey, small, cv::Size(64, 48), 0, 0, cv::INTER_AREA);
    small.convertTo(small, CV_32F);
    cv::Sobel(small, gx, CV_32F, 1, 0);
    cv::Sobel(small, gy, CV_32F, 0, 1);
    cv::magnitude(gx, gy, mag);
    return mag;
}
}  // namespace

void ViewCheck::set_reference(const float* edge, int w, int h) {
    ref_ = cv::Mat(h, w, CV_32F, const_cast<float*>(edge)).clone();
    ref_done_ = true;
    ref_frames_ = 1;
    moved_since_ = -1;
    cv::createHanningWindow(window_, ref_.size(), CV_32F);
}

bool ViewCheck::reference(float* edge, int w, int h) const {
    if (!ref_done_ || ref_.cols != w || ref_.rows != h || !ref_.isContinuous()) return false;
    std::memcpy(edge, ref_.ptr<float>(0), sizeof(float) * static_cast<size_t>(w * h));
    return true;
}

View ViewCheck::assess(const cv::Mat& bgr, double t, bool repeated) {
    cv::Mat grey, small;
    if (bgr.channels() == 3) cv::cvtColor(bgr, grey, cv::COLOR_BGR2GRAY);
    else grey = bgr;
    cv::resize(grey, small, cv::Size(160, 120), 0, 0, cv::INTER_AREA);

    // A frozen camera first: everything below would happily keep judging the
    // same stuck picture as a fine view of a lying patient.
    const bool same = repeated || (!prev_small_.empty() && prev_small_.size() == small.size() &&
                                   cv::norm(small, prev_small_, cv::NORM_INF) == 0);
    small.copyTo(prev_small_);
    if (same) {
        if (frozen_since_ < 0) frozen_since_ = t;
        if (t - frozen_since_ >= p_.frozen_s) return View::Frozen;
    } else {
        frozen_since_ = -1;
    }

    s_.mean = static_cast<float>(cv::mean(small)[0]);
    s_.dark_fraction = static_cast<float>(cv::countNonZero(small < 24)) / static_cast<float>(small.total());
    cv::Mat lap;
    cv::Laplacian(small, lap, CV_16S);
    s_.detail = static_cast<float>(cv::mean(cv::abs(lap))[0]);
    s_.shift = 0;
    s_.response = 0;

    if (s_.mean < p_.dark_mean || s_.dark_fraction > p_.dark_fraction) {
        moved_since_ = -1;
        return View::Dark;
    }
    if (s_.detail < p_.blocked_detail) {
        moved_since_ = -1;
        return View::Blocked;
    }

    cv::Mat edges = edge_map(grey);
    if (!ref_done_) {
        if (ref_start_ < 0) ref_start_ = t;
        if (ref_.empty()) ref_ = cv::Mat::zeros(edges.size(), CV_32F);
        ref_ += edges;
        ++ref_frames_;
        if (t - ref_start_ >= p_.reference_s && ref_frames_ >= 3) {
            ref_ /= static_cast<float>(ref_frames_);
            ref_done_ = true;
            cv::createHanningWindow(window_, ref_.size(), CV_32F);
        }
        return View::Ok;
    }
    double response = 0;
    // phaseCorrelate() windows its inputs in place on OpenCV 4.10: hand it a copy.
    const cv::Point2d d = cv::phaseCorrelate(ref_.clone(), edges, window_, &response);
    s_.response = static_cast<float>(response);
    s_.shift = static_cast<float>(std::hypot(d.x, d.y));
    if (response > 0.05 && s_.shift > p_.moved_px) {
        if (moved_since_ < 0) moved_since_ = t;
        if (t - moved_since_ >= p_.moved_hold_s) return View::Moved;
    } else {
        moved_since_ = -1;
    }
    return View::Ok;
}

}  // namespace bw
