// Built instead of capture_file.cpp when the eye has no video-file input
// (QNX default: frames come only from the camera service through camapi).
#include "capture.hpp"

namespace bw {

std::unique_ptr<Capture> make_file_capture(bool) { return nullptr; }

}  // namespace bw
