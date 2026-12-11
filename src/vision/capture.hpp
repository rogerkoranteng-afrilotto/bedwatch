// Where frames come from. The eye does not care, and nothing else ever sees one.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <opencv2/core.hpp>

namespace bw {

class Capture {
public:
    virtual ~Capture() = default;
    virtual bool open(const std::string& source, std::string& err) = 0;
    // Waits up to timeout_ms for the next frame. bgr is owned by the capture
    // and valid until the next call to next() or release().
    virtual bool next(cv::Mat& bgr, uint64_t& t_capture_ns, int timeout_ms) = 0;
    // Overwrite the frame buffer so nothing of it outlives the frame.
    virtual void release() = 0;
    virtual std::string describe() const = 0;
    // The last frame carried the same sensor timestamp as the one before it
    // (a stuck buffer). Captures without timestamps say false.
    virtual bool repeated() const { return false; }
};

// Video file played back at its own pace, as a camera would deliver it.
std::unique_ptr<Capture> make_file_capture(bool loop);
// QNX Sensor Framework camera via libcamapi in event mode (src/qnx/capture_camapi.cpp).
std::unique_ptr<Capture> make_camapi_capture();

}  // namespace bw
