#include "doctest.h"

#include "posture.hpp"

using namespace bw;

namespace {

// Bed box 200..600 x 200..400 px. Torso length 100 px in every pose below.
const BedZone kBed{200, 200, 600, 400};

Pose make(float sx, float sy, float hx, float hy, float kx, float ky, float ax, float ay) {
    Pose p;
    p.present = true;
    for (auto& k : p.k) k = Kp{0, 0, 0};
    auto put = [&](int j, float x, float y) { p.k[j] = Kp{x, y, 0.9f}; };
    put(NOSE, sx, sy - 30);
    put(L_SHOULDER, sx - 15, sy);
    put(R_SHOULDER, sx + 15, sy);
    put(L_HIP, hx - 12, hy);
    put(R_HIP, hx + 12, hy);
    put(L_KNEE, kx - 10, ky);
    put(R_KNEE, kx + 10, ky);
    put(L_ANKLE, ax - 10, ay);
    put(R_ANKLE, ax + 10, ay);
    return p;
}

Pose lying() { return make(300, 300, 400, 300, 480, 300, 560, 300); }
Pose sitting_up() { return make(400, 230, 400, 330, 470, 330, 540, 330); }
Pose at_edge() { return make(400, 260, 400, 360, 420, 420, 420, 480); }
// Standing beside the bed: hips 60 px above where they sat at the edge.
Pose standing() { return make(400, 190, 400, 290, 402, 390, 404, 490); }
Pose away() { return make(720, 250, 720, 350, 722, 420, 724, 490); }
Pose on_floor() { return make(560, 470, 660, 470, 720, 470, 790, 470); }

BedMonitor::Reading run(BedMonitor& m, const Pose& p, double& t, double seconds, double fps = 15) {
    BedMonitor::Reading r;
    const int n = static_cast<int>(seconds * fps);
    for (int i = 0; i < n; ++i) {
        r = m.update(p, kBed, t);
        t += 1.0 / fps;
    }
    return r;
}

}  // namespace

TEST_CASE("single-frame posture classes") {
    Thresholds th;
    CHECK(classify(measure(lying(), kBed, th), Posture::Unknown, th) == Posture::Lying);
    CHECK(classify(measure(sitting_up(), kBed, th), Posture::Unknown, th) == Posture::SittingUp);
    CHECK(classify(measure(at_edge(), kBed, th), Posture::Unknown, th) == Posture::AtEdge);
    CHECK(classify(measure(standing(), kBed, th), Posture::Unknown, th) == Posture::Standing);
    CHECK(classify(measure(away(), kBed, th), Posture::Unknown, th) == Posture::OutOfBed);
    CHECK(classify(measure(on_floor(), kBed, th), Posture::Unknown, th) == Posture::OnFloor);
}

TEST_CASE("measurements are in torso lengths and degrees") {
    Thresholds th;
    Features f = measure(standing(), kBed, th);
    CHECK(f.torso);
    CHECK(f.torso_px == doctest::Approx(100.0f));
    CHECK(f.trunk_deg == doctest::Approx(0.0f).epsilon(0.01));
    CHECK(f.knee_deg > 170.0f);
    CHECK(f.feet_drop == doctest::Approx(2.0f).epsilon(0.01));
    f = measure(lying(), kBed, th);
    CHECK(f.trunk_deg == doctest::Approx(90.0f));
}

TEST_CASE("too few joints is unclear, not empty") {
    Thresholds th;
    Pose p = sitting_up();
    for (int j = L_ELBOW; j < kKeypoints; ++j) p.k[j].s = 0.1f;
    CHECK(classify(measure(p, kBed, th), Posture::Unknown, th) == Posture::Unknown);
    BedMonitor m;
    double t = 0;
    auto r = run(m, p, t, 2.0);
    CHECK(r.unclear);
    CHECK(r.posture != Posture::Empty);
}

TEST_CASE("the alarm arms only after the patient has been settled in bed") {
    BedMonitor m;
    double t = 0;
    // Walk straight in standing: never armed, so no exit stage.
    auto r = run(m, standing(), t, 2.0);
    CHECK_FALSE(r.armed);
    CHECK(r.stage == Stage::None);
    r = run(m, lying(), t, 0.5);
    CHECK_FALSE(r.armed);
    r = run(m, lying(), t, 1.5);
    CHECK(r.armed);
    CHECK(r.stage == Stage::None);
}

TEST_CASE("a bed exit walks through the stages in order") {
    BedMonitor m;
    double t = 0;
    run(m, lying(), t, 3.0);
    auto r = run(m, sitting_up(), t, 1.0);
    CHECK(r.stage == Stage::Watch);
    r = run(m, at_edge(), t, 1.0);
    CHECK(r.stage == Stage::PreExit);
    CHECK(r.reason.find("edge") != std::string::npos);
    r = run(m, standing(), t, 1.0);
    CHECK(r.stage == Stage::Exit);
    r = run(m, away(), t, 1.0);
    CHECK(r.stage == Stage::Exit);
    CHECK(r.posture == Posture::OutOfBed);
}

TEST_CASE("one stray frame does not commit a posture") {
    BedMonitor m;
    double t = 0;
    run(m, lying(), t, 3.0);
    auto r = m.update(standing(), kBed, t);
    t += 1.0 / 15;
    r = run(m, lying(), t, 0.5);
    CHECK(r.posture == Posture::Lying);
    CHECK(r.stage == Stage::None);
}

TEST_CASE("the hold time sets the earliest call") {
    BedMonitor m;
    double t = 0;
    run(m, lying(), t, 3.0);
    run(m, sitting_up(), t, 1.0);
    const double start = t;
    double called = -1;
    for (int i = 0; i < 30; ++i) {
        auto r = m.update(at_edge(), kBed, t);
        if (r.stage == Stage::PreExit && called < 0) called = t;
        t += 1.0 / 15;
    }
    REQUIRE(called > 0);
    CHECK(called - start == doctest::Approx(m.thresholds().hold_exit_s).epsilon(0.3));
}

TEST_CASE("on the floor calls even when the bed was never armed") {
    BedMonitor m;
    double t = 0;
    auto r = run(m, on_floor(), t, 1.0);
    CHECK(r.stage == Stage::Fall);
}

TEST_CASE("an empty room disarms after a while once the patient was seen leaving") {
    BedMonitor m;
    double t = 0;
    run(m, lying(), t, 3.0);
    run(m, sitting_up(), t, 1.0);
    run(m, at_edge(), t, 1.0);
    run(m, standing(), t, 1.0);
    run(m, away(), t, 1.0);
    CHECK(m.armed());
    Pose none;
    auto r = run(m, none, t, 5.0);
    CHECK(r.posture == Posture::Empty);
    CHECK(r.armed);
    CHECK_FALSE(r.lost);
    r = run(m, none, t, 6.0);
    CHECK_FALSE(r.armed);
    CHECK_FALSE(r.lost);
}

TEST_CASE("losing a patient who was lying in bed is not an empty bed (review probe 9)") {
    BedMonitor m;
    double t = 0;
    run(m, lying(), t, 3.0);
    REQUIRE(m.armed());
    Pose none;
    // Under the covers, low light: the detector finds nobody for 12 s.
    auto r = run(m, none, t, 4.0);
    CHECK_FALSE(r.lost);
    r = run(m, none, t, 8.0);
    CHECK(r.lost);
    CHECK(r.armed);
    // Then they are seen standing beside the bed: that is an exit, still armed.
    r = run(m, standing(), t, 1.0);
    CHECK_FALSE(r.lost);
    CHECK(r.stage == Stage::Exit);
}

TEST_CASE("staff disarm forgets the patient; the bed re-arms when someone settles") {
    BedMonitor m;
    double t = 0;
    run(m, lying(), t, 3.0);
    Pose none;
    auto r = run(m, none, t, 6.0);
    CHECK(r.lost);
    m.disarm();
    r = run(m, none, t, 1.0);
    CHECK_FALSE(r.lost);
    CHECK_FALSE(r.armed);
    r = run(m, lying(), t, 3.0);
    CHECK(r.armed);
}

TEST_CASE("a restarted eye told the bed was armed treats an empty view as lost") {
    BedMonitor m;
    m.force_arm();
    double t = 0;
    Pose none;
    auto r = run(m, none, t, 6.0);
    CHECK(r.armed);
    CHECK(r.lost);
}

TEST_CASE("reasons on the board are plain words, no angles") {
    Features f;
    f.trunk_deg = 26;
    f.knee_deg = 0;
    CHECK(describe(Posture::AtEdge, f) == "legs over the edge of the bed");
    CHECK(describe(Posture::Standing, f) == "standing at the bedside");
}

TEST_CASE("bed-relative keypoints") {
    Keypoint2 k = kBed.relative(Kp{400, 300, 0.8f});
    CHECK(k.x == doctest::Approx(0.5f));
    CHECK(k.y == doctest::Approx(0.5f));
    CHECK(k.s == doctest::Approx(0.8f));
    CHECK(kBed.outside(700, 300) == doctest::Approx(100.0f));
    CHECK(kBed.outside(400, 300) == 0.0f);
}
