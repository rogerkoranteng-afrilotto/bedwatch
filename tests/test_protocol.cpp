#include "doctest.h"

#include <cstring>

#include "protocol.hpp"

using namespace bw;

TEST_CASE("message types sit above the resource-manager range") {
    // _IO_MAX is 0x1FF on QNX 8.0; a name_attach() channel also receives _IO_* messages.
    CHECK(MSG_BED_REPORT > 0x1FF);
    CHECK(MSG_BOARD_GET > 0x1FF);
    CHECK(MSG_STAFF_ACTION > 0x1FF);
    CHECK(MSG_EYE_HELLO > 0x1FF);
}

TEST_CASE("headers carry the struct size so receivers can reject short messages") {
    BedReport r;
    init_header(r, MSG_BED_REPORT);
    CHECK(r.hdr.length == sizeof(BedReport));
    StaffMsg m;
    init_header(m, MSG_STAFF_ACTION);
    CHECK(m.hdr.length == sizeof(StaffMsg));
}

TEST_CASE("a report carries keypoints and no room for pixels") {
    // 17 keypoints x 3 floats + fixed fields. If this grows past 512 bytes
    // somebody is putting something in a report that should not be there.
    CHECK(sizeof(BedReport) <= 512);
}

TEST_CASE("call priority order is the clinical order") {
    CHECK(static_cast<int>(CallKind::Fall) > static_cast<int>(CallKind::Exit));
    CHECK(static_cast<int>(CallKind::Exit) > static_cast<int>(CallKind::PreExit));
    CHECK(static_cast<int>(CallKind::PreExit) > static_cast<int>(CallKind::MonitorLost));
    CHECK(static_cast<int>(CallKind::MonitorLost) > static_cast<int>(CallKind::CantSee));
    CHECK(static_cast<int>(CallKind::CantSee) > static_cast<int>(CallKind::Watch));
    CHECK(std::strcmp(call_name(CallKind::MonitorLost), "MONITOR SILENT") == 0);
}
