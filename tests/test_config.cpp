#include "doctest.h"

#include "config.hpp"

using namespace bw;

TEST_CASE("a ward file with two beds") {
    const char* text = R"(
ward = "Ward 7 north"
watchdog_ms = 400
[bed 1]
label = Bay 1 bed 1
source = unit:2
zone = 0.1 0.4 0.9 0.8   # bed box
sensitivity = situp
[bed 2]
source = file:/data/clip.mp4
deadline_ms = 750
)";
    WardConfig w;
    std::string err;
    REQUIRE(parse_ward(text, w, err));
    CHECK(w.name == "Ward 7 north");
    CHECK(w.watchdog_ms == 400);
    REQUIRE(w.beds.size() == 2);
    CHECK(w.beds[0].label == "Bay 1 bed 1");
    CHECK(w.beds[0].sensitivity == Sensitivity::SitUp);
    CHECK(w.beds[0].zone[2] == doctest::Approx(0.9f));
    CHECK(w.beds[1].label == "Bed 2");
    CHECK(w.beds[1].deadline_ms == 750);
    CHECK(w.beds[1].sensitivity == Sensitivity::Edge);
    CHECK(w.bed(2)->source == "file:/data/clip.mp4");
}

TEST_CASE("bad ward files name the line") {
    WardConfig w;
    std::string err;
    CHECK_FALSE(parse_ward("[bed 1]\nzone = 0.5 0.5 0.4 0.9\n", w, err));
    CHECK(err.find("line 2") != std::string::npos);
    WardConfig w2;
    CHECK_FALSE(parse_ward("[bed 1]\n[bed 1]\n", w2, err));
    CHECK(err.find("twice") != std::string::npos);
    WardConfig w3;
    CHECK_FALSE(parse_ward("[bed 1]\nsensitivity = loud\n", w3, err));
    WardConfig w4;
    CHECK_FALSE(parse_ward("[bed 1]\ndeadline_ms = 20\n", w4, err));
    WardConfig w5;
    CHECK_FALSE(parse_ward("ward = x\n", w5, err));
}

TEST_CASE("thresholds round-trip and reject unknown keys") {
    Thresholds t;
    t.stand_drop = 1.7f;
    t.min_joints = 7;
    Thresholds back;
    std::string err;
    REQUIRE(parse_thresholds(format_thresholds(t), back, err));
    CHECK(back.stand_drop == doctest::Approx(1.7f));
    CHECK(back.min_joints == 7);
    CHECK_FALSE(parse_thresholds("stand_dorp = 1\n", back, err));
    CHECK(err.find("stand_dorp") != std::string::npos);
}
