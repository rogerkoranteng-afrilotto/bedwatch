#include "protocol.hpp"

namespace bw {

const char* posture_name(Posture p) {
    switch (p) {
        case Posture::Unknown: return "assessing";
        case Posture::Empty: return "bed empty";
        case Posture::Lying: return "lying";
        case Posture::SittingUp: return "sitting up";
        case Posture::AtEdge: return "at the edge";
        case Posture::Standing: return "standing";
        case Posture::OutOfBed: return "out of bed";
        case Posture::OnFloor: return "on the floor";
    }
    return "?";
}

const char* view_name(View v) {
    switch (v) {
        case View::Ok: return "clear view";
        case View::Dark: return "too dark";
        case View::Blocked: return "view blocked";
        case View::Moved: return "camera moved";
        case View::Unclear: return "patient unclear";
        case View::NoCamera: return "no camera";
        case View::Frozen: return "camera picture frozen";
        case View::NotFound: return "can't find the patient";
    }
    return "?";
}

const char* stage_name(Stage s) {
    switch (s) {
        case Stage::None: return "none";
        case Stage::Watch: return "sat up";
        case Stage::PreExit: return "getting out";
        case Stage::Exit: return "out of bed";
        case Stage::Fall: return "on the floor";
    }
    return "?";
}

const char* call_name(CallKind k) {
    switch (k) {
        case CallKind::None: return "settled";
        case CallKind::Watch: return "SAT UP";
        case CallKind::CantSee: return "CAN'T SEE BED";
        case CallKind::MonitorLost: return "MONITOR SILENT";
        case CallKind::PreExit: return "GETTING OUT";
        case CallKind::Exit: return "OUT OF BED";
        case CallKind::Fall: return "ON THE FLOOR";
    }
    return "?";
}

const char* sensitivity_name(Sensitivity s) {
    switch (s) {
        case Sensitivity::SitUp: return "sits up";
        case Sensitivity::Edge: return "legs over edge";
        case Sensitivity::Exit: return "stands";
    }
    return "?";
}

}  // namespace bw
