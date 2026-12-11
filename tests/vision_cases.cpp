#include "doctest.h"

#include <cmath>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "pose_engine.hpp"
#include "view_check.hpp"

using namespace bw;

TEST_CASE("letterbox pads bottom-right and reports the scale") {
    cv::Mat img(240, 320, CV_8UC3, cv::Scalar(10, 20, 30));
    float ratio = 0;
    cv::Mat c = letterbox(img, 416, ratio);
    CHECK(c.cols == 416);
    CHECK(c.rows == 416);
    CHECK(ratio == doctest::Approx(1.3f));
    CHECK(c.at<cv::Vec3b>(10, 10)[2] == 30);
    CHECK(c.at<cv::Vec3b>(410, 10)[0] == 114);  // padding below the image
}

TEST_CASE("crop_affine keeps the model aspect and centres the box") {
    Box b{100, 100, 200, 300, 1, 0};
    cv::Mat m = crop_affine(b, 192, 256);
    // Box centre maps to the crop centre.
    const double* r0 = m.ptr<double>(0);
    const double* r1 = m.ptr<double>(1);
    CHECK(r0[0] * 150 + r0[1] * 200 + r0[2] == doctest::Approx(96.0));
    CHECK(r1[0] * 150 + r1[1] * 200 + r1[2] == doctest::Approx(128.0));
    // Uniform scale (no squash): x and y scale factors equal.
    CHECK(r0[0] == doctest::Approx(r1[1]));
}

TEST_CASE("simcc decode takes the argmax and the weaker axis as the score") {
    std::vector<float> sx(2 * 8, 0.0f), sy(2 * 6, 0.0f);
    sx[3] = 0.9f;        // joint 0 x bin 3
    sy[4] = 0.6f;        // joint 0 y bin 4
    sx[8 + 7] = 0.5f;    // joint 1
    sy[6 + 1] = 0.8f;
    float xy[4], s[2];
    decode_simcc(sx.data(), 8, sy.data(), 6, 2, 2.0f, xy, s);
    CHECK(xy[0] == doctest::Approx(1.5f));
    CHECK(xy[1] == doctest::Approx(2.0f));
    CHECK(s[0] == doctest::Approx(0.6f));
    CHECK(s[1] == doctest::Approx(0.5f));
}

TEST_CASE("nms keeps the strongest of overlapping boxes") {
    std::vector<Box> v{{0, 0, 10, 10, 0.5f, 0}, {1, 1, 11, 11, 0.9f, 0}, {50, 50, 60, 60, 0.4f, 0}};
    auto k = nms(v, 0.45f);
    REQUIRE(k.size() == 2);
    CHECK(k[0].score == doctest::Approx(0.9f));
}

TEST_CASE("the patient is the person on the bed, not the biggest person in the room") {
    BedZone bed{100, 100, 300, 200};
    std::vector<Box> people{{400, 0, 640, 480, 0.9f, 0}, {150, 90, 260, 210, 0.8f, 0}};
    CHECK(pick_patient(people, bed) == 1);
    std::vector<Box> away{{400, 0, 640, 480, 0.9f, 0}, {500, 300, 520, 330, 0.8f, 0}};
    CHECK(pick_patient(away, bed) == 0);
}

TEST_CASE("view check: dark, blocked, then a usable room") {
    ViewCheck v;
    cv::Mat dark(480, 640, CV_8UC3, cv::Scalar(5, 5, 5));
    CHECK(v.assess(dark, 0.0) == View::Dark);
    cv::Mat flat(480, 640, CV_8UC3, cv::Scalar(140, 140, 140));
    CHECK(v.assess(flat, 0.1) == View::Blocked);
    cv::Mat room(480, 640, CV_8UC3);
    cv::randu(room, 0, 255);
    cv::GaussianBlur(room, room, cv::Size(5, 5), 0);
    CHECK(v.assess(room, 0.2) == View::Ok);
}

TEST_CASE("view check: a knocked camera reads as moved only after it persists") {
    ViewParams p;
    p.reference_s = 0.2f;
    p.moved_hold_s = 0.5f;
    ViewCheck v(p);
    cv::Mat room(480, 640, CV_8UC3, cv::Scalar(90, 90, 90));
    for (int i = 0; i < 25; ++i)
        cv::rectangle(room, cv::Rect((i * 97) % 600, (i * 53) % 440, 30 + i, 20 + i), cv::Scalar(20 + 9 * i, 200 - 5 * i, 60 + 7 * i), -1);
    double t = 0;
    for (int i = 0; i < 8; ++i, t += 0.05) CHECK(v.assess(room, t) == View::Ok);
    cv::Mat shifted;
    const cv::Mat m = (cv::Mat_<double>(2, 3) << 1, 0, 90, 0, 1, 60);
    cv::warpAffine(room, shifted, m, room.size(), cv::INTER_LINEAR, cv::BORDER_REPLICATE);
    CHECK(v.assess(shifted, t) == View::Ok);
    View last = View::Ok;
    for (int i = 0; i < 15; ++i, t += 0.05) last = v.assess(shifted, t);
    CHECK(last == View::Moved);
    CHECK(v.stats().shift > 4.0f);
}

namespace {
cv::Mat textured_room(int seed) {
    cv::Mat room(480, 640, CV_8UC3, cv::Scalar(90, 90, 90));
    for (int i = 0; i < 25; ++i)
        cv::rectangle(room, cv::Rect((i * 97 + seed) % 600, (i * 53) % 440, 30 + i, 20 + i),
                      cv::Scalar(20 + 9 * i, 200 - 5 * i, 60 + 7 * i), -1);
    return room;
}
}  // namespace

TEST_CASE("view check: a camera that repeats the same picture reads as frozen (review probe 12)") {
    ViewParams p;
    p.frozen_s = 3.0f;
    ViewCheck v(p);
    const cv::Mat room = textured_room(0);
    double t = 0;
    // Sensor noise: frames differ slightly, never frozen.
    cv::RNG rng(7);
    for (int i = 0; i < 60; ++i, t += 0.1) {
        cv::Mat noisy = room.clone();
        cv::Mat n(room.size(), CV_8UC3);
        rng.fill(n, cv::RNG::UNIFORM, 0, 3);
        noisy += n;
        CHECK(v.assess(noisy, t) != View::Frozen);
    }
    // The same buffer, byte for byte, for more than 3 s.
    View last = View::Ok;
    for (int i = 0; i < 35; ++i, t += 0.1) last = v.assess(room, t);
    CHECK(last == View::Frozen);
    // A camera that reports a repeated timestamp is frozen even if pixels differ.
    ViewCheck w(p);
    t = 0;
    last = View::Ok;
    for (int i = 0; i < 35; ++i, t += 0.1) last = w.assess(textured_room(i), t, i > 0);
    CHECK(last == View::Frozen);
}

TEST_CASE("view check: a reference handed back after a restart still sees the knock (review probe 13)") {
    ViewParams p;
    p.reference_s = 0.2f;
    p.moved_hold_s = 0.5f;
    ViewCheck first(p);
    const cv::Mat room = textured_room(0);
    double t = 0;
    for (int i = 0; i < 8; ++i, t += 0.05) first.assess(room, t);
    REQUIRE(first.has_reference());
    std::vector<float> ref(kRefW * kRefH);
    REQUIRE(first.reference(ref.data(), kRefW, kRefH));

    // The camera is knocked and the eye restarts: a fresh eye without the
    // reference would learn the knocked view as normal.
    cv::Mat shifted;
    const cv::Mat m = (cv::Mat_<double>(2, 3) << 1, 0, 90, 0, 1, 60);
    cv::warpAffine(room, shifted, m, room.size(), cv::INTER_LINEAR, cv::BORDER_REPLICATE);
    ViewCheck fresh(p), restored(p);
    restored.set_reference(ref.data(), kRefW, kRefH);
    View a = View::Ok, b = View::Ok;
    t = 0;
    for (int i = 0; i < 20; ++i, t += 0.05) {
        a = fresh.assess(shifted, t);
        b = restored.assess(shifted, t);
    }
    CHECK(a == View::Ok);
    CHECK(b == View::Moved);
}
