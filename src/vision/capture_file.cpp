#include <time.h>

#include <algorithm>

#include <opencv2/videoio.hpp>

#include "capture.hpp"
#include "clock.hpp"

namespace bw {

namespace {

class FileCapture : public Capture {
public:
    explicit FileCapture(bool loop) : loop_(loop) {}

    bool open(const std::string& source, std::string& err) override {
        path_ = source;
        if (!cap_.open(source)) {
            err = "cannot open video " + source;
            return false;
        }
        start_ns_ = now_ns();
        return true;
    }

    bool next(cv::Mat& bgr, uint64_t& t_ns, int timeout_ms) override {
        if (!cap_.read(frame_)) {
            if (!loop_) return false;
            // Rewind on the open handle: the eye may already be sealed, and a
            // sealed eye must not need to open anything again.
            cap_.set(cv::CAP_PROP_POS_FRAMES, 0);
            offset_ms_ += last_ms_ + 40;
            if (!cap_.read(frame_)) return false;
        }
        last_ms_ = cap_.get(cv::CAP_PROP_POS_MSEC);
        // Deliver at the clip's own pace, like a camera.
        const uint64_t due = start_ns_ + static_cast<uint64_t>((offset_ms_ + last_ms_) * 1e6);
        const uint64_t now = now_ns();
        if (due > now) {
            const uint64_t wait = std::min<uint64_t>(due - now, static_cast<uint64_t>(timeout_ms) * 1000000ull);
            timespec ts{static_cast<time_t>(wait / 1000000000ull), static_cast<long>(wait % 1000000000ull)};
            nanosleep(&ts, nullptr);
        }
        t_ns = now_ns();
        bgr = frame_;
        return true;
    }

    void release() override {
        if (!frame_.empty()) frame_.setTo(cv::Scalar::all(0));
    }

    std::string describe() const override {
        const size_t slash = path_.rfind('/');
        return slash == std::string::npos ? path_ : path_.substr(slash + 1);
    }

private:
    bool loop_;
    std::string path_;
    cv::VideoCapture cap_;
    cv::Mat frame_;
    uint64_t start_ns_ = 0;
    double offset_ms_ = 0, last_ms_ = 0;
};

}  // namespace

std::unique_ptr<Capture> make_file_capture(bool loop) { return std::make_unique<FileCapture>(loop); }

#ifndef __QNX__
std::unique_ptr<Capture> make_camapi_capture() { return nullptr; }
#endif

}  // namespace bw
