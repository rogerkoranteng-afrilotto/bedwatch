// Camera frames from the QNX Sensor Framework through libcamapi, event mode.
//
// The sensor service delivers "frame ready" as a pulse on our private channel
// (camera_enable_viewfinder_event + SIGEV_PULSE_INIT); we wait for it with a
// kernel timeout (TimerTimeout), borrow the buffer, convert it to BGR into
// memory this process owns, and hand the buffer straight back. On QEMU, camera
// unit 2 is the file_camera that plays system/data/share/sensor/bedwatch-*.mov;
// on a Pi 5, unit 3 is Camera Module 3 and unit 5 a USB webcam.
//
// Pattern after gitlab.com/qnx/projects/camera-projects/applications/camera_example2_events.
#include <camera/camera_api.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/neutrino.h>
#include <time.h>

#include <cstring>

#include <opencv2/imgproc.hpp>

#include "capture.hpp"
#include "clock.hpp"

namespace bw {

namespace {

constexpr int PC_FRAME = _PULSE_CODE_MINAVAIL + 1;
constexpr int PC_STATUS = _PULSE_CODE_MINAVAIL + 2;

class CamapiCapture : public Capture {
public:
    ~CamapiCapture() override {
        if (handle_ != CAMERA_HANDLE_INVALID) {
            if (key_ != -1) camera_disable_event(handle_, key_);
            if (status_key_ != -1) camera_disable_event(handle_, status_key_);
            camera_stop_viewfinder(handle_);
            camera_close(handle_);
        }
        if (coid_ != -1) ConnectDetach(coid_);
        if (chid_ != -1) ChannelDestroy(chid_);
    }

    bool open(const std::string& source, std::string& err) override {
        unit_ = static_cast<camera_unit_t>(atoi(source.c_str()));
        // Read-only use of the camera: we never record, never write settings
        // other than the viewfinder format.
        const uint32_t mode = CAMERA_MODE_DREAD | CAMERA_MODE_PREAD | CAMERA_MODE_PWRITE;
        if (camera_open(unit_, mode, &handle_) != CAMERA_EOK || handle_ == CAMERA_HANDLE_INVALID) {
            err = "camera_open unit " + source + " failed";
            return false;
        }
        // Ask for a format we can convert cheaply; fall back to whatever it gives.
        for (camera_frametype_t ft : {CAMERA_FRAMETYPE_BGR8888, CAMERA_FRAMETYPE_RGB8888, CAMERA_FRAMETYPE_NV12,
                                      CAMERA_FRAMETYPE_YCBYCR}) {
            if (camera_set_vf_property(handle_, CAMERA_IMGPROP_FORMAT, ft) == CAMERA_EOK) break;
        }
        chid_ = ChannelCreate(_NTO_CHF_PRIVATE);
        coid_ = ConnectAttach(0, 0, chid_, _NTO_SIDE_CHANNEL, 0);
        if (chid_ < 0 || coid_ < 0) {
            err = std::string("channel: ") + strerror(errno);
            return false;
        }
        if (camera_start_viewfinder(handle_, nullptr, nullptr, nullptr) != CAMERA_EOK) {
            err = "camera_start_viewfinder failed";
            return false;
        }
        sigevent data_ev, status_ev;
        SIGEV_PULSE_INIT(&data_ev, coid_, SIGEV_PULSE_PRIO_INHERIT, PC_FRAME, nullptr);
        SIGEV_PULSE_INIT(&status_ev, coid_, SIGEV_PULSE_PRIO_INHERIT, PC_STATUS, nullptr);
        if (camera_enable_viewfinder_event(handle_, CAMERA_EVENTMODE_READONLY, &key_, &data_ev) != CAMERA_EOK ||
            camera_enable_status_event(handle_, &status_key_, &status_ev) != CAMERA_EOK) {
            err = "camera event setup failed";
            return false;
        }
        return true;
    }

    bool next(cv::Mat& bgr, uint64_t& t_ns, int timeout_ms) override {
        // One absolute deadline for the whole call: a stream of status pulses
        // must not keep re-arming a relative timeout and hold us here.
        const uint64_t deadline = now_ns() + static_cast<uint64_t>(timeout_ms) * 1000000ull;
        for (;;) {
            uint64_t abs_ns = deadline;
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE | TIMER_ABSTIME, nullptr, &abs_ns, nullptr);
            struct _pulse p;
            if (MsgReceivePulse(chid_, &p, sizeof p, nullptr) == -1) return false;  // ETIMEDOUT: no frame
            if (p.code == PC_STATUS) continue;  // connect/disconnect/dropped frame notices
            if (p.code != PC_FRAME) continue;
            t_ns = now_ns();
            camera_buffer_t buf;
            if (camera_get_viewfinder_buffers(handle_, key_, &buf, nullptr) != CAMERA_EOK) return false;
            // A sensor pipeline that keeps re-delivering one buffer shows up
            // as an unchanged frame timestamp (ViewCheck turns it into Frozen).
            repeated_ = have_ts_ && buf.frametimestamp == last_ts_;
            last_ts_ = buf.frametimestamp;
            have_ts_ = true;
            const bool ok = convert(buf);
            camera_return_buffer(handle_, &buf);  // the sensor service's memory goes straight back
            if (!ok) return false;
            bgr = frame_;
            return true;
        }
    }

    void release() override {
        if (!frame_.empty()) frame_.setTo(cv::Scalar::all(0));
    }

    std::string describe() const override { return "camera unit " + std::to_string(static_cast<int>(unit_)); }
    bool repeated() const override { return repeated_; }

private:
    bool convert(const camera_buffer_t& b) {
        switch (b.frametype) {
            case CAMERA_FRAMETYPE_BGR8888: {
                const auto& d = b.framedesc.bgr8888;
                cv::Mat src(d.height, d.width, CV_8UC4, b.framebuf, d.stride);
                cv::cvtColor(src, frame_, cv::COLOR_BGRA2BGR);
                return true;
            }
            case CAMERA_FRAMETYPE_RGB8888: {
                const auto& d = b.framedesc.rgb8888;
                cv::Mat src(d.height, d.width, CV_8UC4, b.framebuf, d.stride);
                cv::cvtColor(src, frame_, cv::COLOR_RGBA2BGR);
                return true;
            }
            case CAMERA_FRAMETYPE_NV12: {
                const auto& d = b.framedesc.nv12;
                // Y plane then interleaved UV at uv_offset; repack to one block for OpenCV.
                nv12_.create(d.height * 3 / 2, d.width, CV_8UC1);
                for (uint32_t y = 0; y < d.height; ++y)
                    std::memcpy(nv12_.ptr(y), b.framebuf + y * d.stride, d.width);
                for (uint32_t y = 0; y < d.height / 2; ++y)
                    std::memcpy(nv12_.ptr(d.height + y), b.framebuf + d.uv_offset + y * d.uv_stride, d.width);
                cv::cvtColor(nv12_, frame_, cv::COLOR_YUV2BGR_NV12);
                nv12_.setTo(0);
                return true;
            }
            case CAMERA_FRAMETYPE_YCBYCR: {
                const auto& d = b.framedesc.ycbycr;
                cv::Mat src(d.height, d.width, CV_8UC2, b.framebuf, d.stride);
                cv::cvtColor(src, frame_, cv::COLOR_YUV2BGR_YUY2);
                return true;
            }
            default:
                return false;
        }
    }

    camera_unit_t unit_ = CAMERA_UNIT_NONE;
    camera_handle_t handle_ = CAMERA_HANDLE_INVALID;
    camera_eventkey_t key_ = -1, status_key_ = -1;
    int chid_ = -1, coid_ = -1;
    cv::Mat frame_, nv12_;
    int64_t last_ts_ = 0;  // camera_buffer_t::frametimestamp, microseconds
    bool have_ts_ = false, repeated_ = false;
};

}  // namespace

std::unique_ptr<Capture> make_camapi_capture() { return std::make_unique<CamapiCapture>(); }

}  // namespace bw
