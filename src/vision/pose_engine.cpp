#include "pose_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include <onnxruntime_cxx_api.h>
#include <opencv2/core/utility.hpp>
#include <opencv2/imgproc.hpp>

namespace bw {

namespace {

constexpr int kDetSize = 416;
constexpr int kPoseW = 192, kPoseH = 256;
constexpr int kCocoPerson = 0, kCocoBed = 59;
constexpr int kCoastFrames = 6;
const float kMean[3] = {123.675f, 116.28f, 103.53f};
const float kStd[3] = {58.395f, 57.12f, 57.375f};

float ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

float iou(const Box& a, const Box& b) {
    const float ix = std::max(0.0f, std::min(a.x1, b.x1) - std::max(a.x0, b.x0));
    const float iy = std::max(0.0f, std::min(a.y1, b.y1) - std::max(a.y0, b.y0));
    const float inter = ix * iy;
    const float u = a.area() + b.area() - inter;
    return u > 0 ? inter / u : 0;
}

}  // namespace

cv::Mat letterbox(const cv::Mat& bgr, int size, float& ratio) {
    ratio = std::min(static_cast<float>(size) / bgr.cols, static_cast<float>(size) / bgr.rows);
    const int w = static_cast<int>(std::lround(bgr.cols * ratio));
    const int h = static_cast<int>(std::lround(bgr.rows * ratio));
    cv::Mat canvas(size, size, CV_8UC3, cv::Scalar(114, 114, 114));
    cv::Mat resized;
    cv::resize(bgr, resized, cv::Size(w, h), 0, 0, cv::INTER_LINEAR);
    resized.copyTo(canvas(cv::Rect(0, 0, w, h)));  // YOLOX pads bottom-right only
    return canvas;
}

std::vector<Box> decode_yolox(const float* out, int anchors, int row, int input, float ratio,
                              float score_min, int want_cls) {
    std::vector<Box> boxes;
    int a = 0;
    for (int stride : {8, 16, 32}) {
        const int g = input / stride;
        for (int gy = 0; gy < g; ++gy) {
            for (int gx = 0; gx < g; ++gx, ++a) {
                if (a >= anchors) return boxes;
                const float* r = out + static_cast<size_t>(a) * row;
                const float obj = r[4];
                if (obj < score_min) continue;
                const float score = obj * r[5 + want_cls];
                if (score < score_min) continue;
                const float cx = (r[0] + gx) * stride, cy = (r[1] + gy) * stride;
                const float w = std::exp(r[2]) * stride, h = std::exp(r[3]) * stride;
                Box b;
                b.x0 = (cx - w / 2) / ratio;
                b.y0 = (cy - h / 2) / ratio;
                b.x1 = (cx + w / 2) / ratio;
                b.y1 = (cy + h / 2) / ratio;
                b.score = score;
                b.cls = want_cls;
                boxes.push_back(b);
            }
        }
    }
    return boxes;
}

std::vector<Box> nms(std::vector<Box> boxes, float thr) {
    std::sort(boxes.begin(), boxes.end(), [](const Box& a, const Box& b) { return a.score > b.score; });
    std::vector<Box> keep;
    for (const Box& b : boxes) {
        bool ok = true;
        for (const Box& k : keep)
            if (iou(b, k) > thr) { ok = false; break; }
        if (ok) keep.push_back(b);
    }
    return keep;
}

cv::Mat crop_affine(const Box& b, int in_w, int in_h, float padding) {
    const float cx = (b.x0 + b.x1) / 2, cy = (b.y0 + b.y1) / 2;
    float w = std::max(1.0f, b.x1 - b.x0) * padding, h = std::max(1.0f, b.y1 - b.y0) * padding;
    const float aspect = static_cast<float>(in_w) / in_h;
    if (w > h * aspect) h = w / aspect;
    else w = h * aspect;
    const cv::Point2f src[3] = {{cx, cy}, {cx, cy - h / 2}, {cx - w / 2, cy}};
    const cv::Point2f dst[3] = {{in_w / 2.0f, in_h / 2.0f}, {in_w / 2.0f, 0}, {0, in_h / 2.0f}};
    return cv::getAffineTransform(src, dst);
}

void decode_simcc(const float* sx, int nx, const float* sy, int ny, int joints, float split, float* xy,
                  float* score) {
    for (int j = 0; j < joints; ++j) {
        const float* rx = sx + static_cast<size_t>(j) * nx;
        const float* ry = sy + static_cast<size_t>(j) * ny;
        const int ix = static_cast<int>(std::max_element(rx, rx + nx) - rx);
        const int iy = static_cast<int>(std::max_element(ry, ry + ny) - ry);
        const float s = std::min(rx[ix], ry[iy]);
        score[j] = std::clamp(s, 0.0f, 1.0f);
        xy[2 * j] = s > 0 ? ix / split : 0;
        xy[2 * j + 1] = s > 0 ? iy / split : 0;
    }
}

int pick_patient(const std::vector<Box>& people, const BedZone& bed) {
    if (people.empty()) return -1;
    int best = -1;
    float best_overlap = 0;
    if (bed.valid()) {
        const Box bb{bed.x0, bed.y0, bed.x1, bed.y1, 1, -1};
        for (size_t i = 0; i < people.size(); ++i) {
            const Box& p = people[i];
            const float ix = std::max(0.0f, std::min(p.x1, bb.x1) - std::max(p.x0, bb.x0));
            const float iy = std::max(0.0f, std::min(p.y1, bb.y1) - std::max(p.y0, bb.y0));
            const float ov = ix * iy;
            if (ov > best_overlap) { best_overlap = ov; best = static_cast<int>(i); }
        }
    }
    if (best >= 0) return best;
    // Nobody on the bed: the largest person (most likely the patient, nearest the camera).
    best = 0;
    for (size_t i = 1; i < people.size(); ++i)
        if (people[i].area() > people[best].area()) best = static_cast<int>(i);
    return best;
}

struct PoseEngine::Impl {
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "bedwatch"};
    std::unique_ptr<Ort::Session> det, pose;
    Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    std::string det_in, det_out, pose_in, pose_x, pose_y;
    std::vector<float> det_buf, pose_buf;
};

PoseEngine::PoseEngine() : impl_(std::make_unique<Impl>()) {}
PoseEngine::~PoseEngine() = default;

bool PoseEngine::load(const std::string& dir, int threads, std::string& err) {
    try {
        Ort::SessionOptions so;
        so.SetIntraOpNumThreads(threads);
        cv::setNumThreads(1);  // resize/warp are tiny; keep OpenCV off the inference cores
        so.SetInterOpNumThreads(1);
        // ORT's pool threads busy-wait for work by default. The eye runs at
        // SCHED_FIFO 12, so on QNX four spinning eyes held every CPU and starved
        // everything at priority 10 and below (sshd, the shell) on the QEMU target.
        // Without spinning they block between frames.
        so.AddConfigEntry("session.intra_op.allow_spinning", "0");
        so.AddConfigEntry("session.inter_op.allow_spinning", "0");
        so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        impl_->det = std::make_unique<Ort::Session>(impl_->env, (dir + "/yolox_tiny.onnx").c_str(), so);
        impl_->pose = std::make_unique<Ort::Session>(impl_->env, (dir + "/rtmpose-t-body7.onnx").c_str(), so);
        Ort::AllocatorWithDefaultOptions alloc;
        impl_->det_in = impl_->det->GetInputNameAllocated(0, alloc).get();
        impl_->det_out = impl_->det->GetOutputNameAllocated(0, alloc).get();
        impl_->pose_in = impl_->pose->GetInputNameAllocated(0, alloc).get();
        for (size_t i = 0; i < impl_->pose->GetOutputCount(); ++i) {
            const std::string n = impl_->pose->GetOutputNameAllocated(i, alloc).get();
            if (n == "simcc_x") impl_->pose_x = n;
            if (n == "simcc_y") impl_->pose_y = n;
        }
        if (impl_->pose_x.empty() || impl_->pose_y.empty()) {
            err = "pose model has no simcc_x/simcc_y outputs";
            return false;
        }
    } catch (const Ort::Exception& e) {
        err = e.what();
        return false;
    }
    impl_->det_buf.resize(3 * kDetSize * kDetSize);
    impl_->pose_buf.resize(3 * kPoseW * kPoseH);
    return true;
}

double PoseEngine::warm_up() {
    const auto t0 = std::chrono::steady_clock::now();
    cv::Mat black(kDetSize, kDetSize, CV_8UC3, cv::Scalar::all(0));
    detect(black, 0, 1.0f);
    Box b;
    b.x0 = 0;
    b.y0 = 0;
    b.x1 = kDetSize / 2.0f;
    b.y1 = static_cast<float>(kDetSize);
    b.score = 1.0f;
    b.cls = 0;
    Pose p;
    keypoints(black, b, p);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

std::vector<Box> PoseEngine::detect(const cv::Mat& bgr, int want_cls, float score_min) {
    float ratio = 1;
    cv::Mat canvas = letterbox(bgr, kDetSize, ratio);
    // Raw BGR 0..255, CHW, no normalisation (official YOLOX export).
    float* d = impl_->det_buf.data();
    const int plane = kDetSize * kDetSize;
    for (int y = 0; y < kDetSize; ++y) {
        const uint8_t* row = canvas.ptr<uint8_t>(y);
        for (int x = 0; x < kDetSize; ++x) {
            d[y * kDetSize + x] = row[3 * x];
            d[plane + y * kDetSize + x] = row[3 * x + 1];
            d[2 * plane + y * kDetSize + x] = row[3 * x + 2];
        }
    }
    canvas.release();
    const int64_t shape[4] = {1, 3, kDetSize, kDetSize};
    Ort::Value in = Ort::Value::CreateTensor<float>(impl_->mem, d, impl_->det_buf.size(), shape, 4);
    const char* in_names[] = {impl_->det_in.c_str()};
    const char* out_names[] = {impl_->det_out.c_str()};
    auto out = impl_->det->Run(Ort::RunOptions{nullptr}, in_names, &in, 1, out_names, 1);
    const auto info = out[0].GetTensorTypeAndShapeInfo();
    const auto dims = info.GetShape();  // (1, 3549, 85)
    const float* raw = out[0].GetTensorData<float>();
    return nms(decode_yolox(raw, static_cast<int>(dims[1]), static_cast<int>(dims[2]), kDetSize, ratio, score_min,
                            want_cls),
               0.45f);
}

bool PoseEngine::keypoints(const cv::Mat& bgr, const Box& b, Pose& out) {
    const cv::Mat fwd = crop_affine(b, kPoseW, kPoseH);
    cv::Mat crop;
    cv::warpAffine(bgr, crop, fwd, cv::Size(kPoseW, kPoseH), cv::INTER_LINEAR);
    float* d = impl_->pose_buf.data();
    const int plane = kPoseW * kPoseH;
    for (int y = 0; y < kPoseH; ++y) {
        const uint8_t* row = crop.ptr<uint8_t>(y);
        for (int x = 0; x < kPoseW; ++x) {
            // BGR in memory -> RGB planes, ImageNet mean/std.
            d[y * kPoseW + x] = (row[3 * x + 2] - kMean[0]) / kStd[0];
            d[plane + y * kPoseW + x] = (row[3 * x + 1] - kMean[1]) / kStd[1];
            d[2 * plane + y * kPoseW + x] = (row[3 * x] - kMean[2]) / kStd[2];
        }
    }
    crop.release();
    const int64_t shape[4] = {1, 3, kPoseH, kPoseW};
    Ort::Value in = Ort::Value::CreateTensor<float>(impl_->mem, d, impl_->pose_buf.size(), shape, 4);
    const char* in_names[] = {impl_->pose_in.c_str()};
    const char* out_names[] = {impl_->pose_x.c_str(), impl_->pose_y.c_str()};
    auto outs = impl_->pose->Run(Ort::RunOptions{nullptr}, in_names, &in, 1, out_names, 2);
    const auto dx = outs[0].GetTensorTypeAndShapeInfo().GetShape();
    const auto dy = outs[1].GetTensorTypeAndShapeInfo().GetShape();
    float xy[2 * kKeypoints], sc[kKeypoints];
    decode_simcc(outs[0].GetTensorData<float>(), static_cast<int>(dx[2]), outs[1].GetTensorData<float>(),
                 static_cast<int>(dy[2]), kKeypoints, 2.0f, xy, sc);
    cv::Mat inv;
    cv::invertAffineTransform(fwd, inv);
    const double* m = inv.ptr<double>(0);
    const double* m2 = inv.ptr<double>(1);
    float med[kKeypoints];
    for (int j = 0; j < kKeypoints; ++j) {
        out.k[j].x = static_cast<float>(m[0] * xy[2 * j] + m[1] * xy[2 * j + 1] + m[2]);
        out.k[j].y = static_cast<float>(m2[0] * xy[2 * j] + m2[1] * xy[2 * j + 1] + m2[2]);
        out.k[j].s = sc[j];
        med[j] = sc[j];
    }
    std::nth_element(med, med + kKeypoints / 2, med + kKeypoints);
    return med[kKeypoints / 2] >= 0.15f;
}

Pose PoseEngine::estimate(const cv::Mat& bgr, const BedZone& bed, bool want_detect) {
    Pose out;
    detector_ran_ = false;
    detect_ms_ = pose_ms_ = 0;
    Box box;
    bool have = false;
    bool coasted = false;
    if (want_detect || !have_box_) {
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<Box> people = detect(bgr, kCocoPerson, 0.25f);
        detect_ms_ = ms_since(t0);
        detector_ran_ = true;
        const int i = pick_patient(people, bed);
        if (i >= 0) {
            box = people[i];
            have = true;
            coasting_ = 0;
        }
    } else {
        box = last_box_;
        have = true;
    }
    if (!have && have_box_ && coasting_ < kCoastFrames) {
        // The detector loses people the moment they lie down or fall: re-read
        // the last box, widened, for a few frames before giving up.
        ++coasting_;
        const float pw = (last_box_.x1 - last_box_.x0) * 0.2f, ph = (last_box_.y1 - last_box_.y0) * 0.2f;
        box = {std::max(0.0f, last_box_.x0 - pw), std::max(0.0f, last_box_.y0 - ph),
               std::min<float>(bgr.cols, last_box_.x1 + pw), std::min<float>(bgr.rows, last_box_.y1 + ph), 0, 0};
        have = true;
        coasted = true;
    }
    if (!have) {
        have_box_ = false;
        return out;
    }
    const auto t1 = std::chrono::steady_clock::now();
    const bool ok = keypoints(bgr, box, out);
    pose_ms_ = ms_since(t1);
    if (!ok && (coasted || !detector_ran_)) {
        // The coast or the track landed on nothing: do not invent a person.
        have_box_ = false;
        out = Pose{};
        return out;
    }
    out.present = true;
    // Seed the next frame with a box around the joints we are sure of.
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    int n = 0;
    for (const Kp& k : out.k) {
        if (k.s < 0.3f) continue;
        x0 = std::min(x0, k.x); y0 = std::min(y0, k.y);
        x1 = std::max(x1, k.x); y1 = std::max(y1, k.y);
        ++n;
    }
    if (n >= 4) {
        const float px = std::max(12.0f, (x1 - x0) * 0.12f), py = std::max(12.0f, (y1 - y0) * 0.12f);
        last_box_ = {std::max(0.0f, x0 - px), std::max(0.0f, y0 - py), std::min<float>(bgr.cols, x1 + px),
                     std::min<float>(bgr.rows, y1 + py), 1, 0};
    } else {
        last_box_ = box;
    }
    have_box_ = true;
    return out;
}

bool PoseEngine::find_bed(const cv::Mat& bgr, Box& out) {
    std::vector<Box> beds = detect(bgr, kCocoBed, 0.15f);
    if (beds.empty()) return false;
    out = beds.front();
    out.x0 = std::max(0.0f, out.x0);
    out.y0 = std::max(0.0f, out.y0);
    out.x1 = std::min<float>(bgr.cols, out.x1);
    out.y1 = std::min<float>(bgr.rows, out.y1);
    return true;
}

}  // namespace bw
