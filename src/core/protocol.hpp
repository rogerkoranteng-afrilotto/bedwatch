// Wire format between bedwatch processes.
//
// Every message is a fixed-size POD struct that starts with a 16-bit type, the
// QNX convention for MsgSend()/MsgReceive() servers. Types start above 0x200 so
// they never collide with the resource-manager I/O messages (_IO_CONNECT,
// _IO_READ, ...; all below _IO_MAX) that a name_attach() channel also receives.
// The host adapter carries exactly the same structs over SOCK_SEQPACKET, so the
// layout is checked by static_assert and by tests/test_protocol.cpp.
//
// No message carries pixels. A report carries 17 keypoints in bed-relative
// coordinates and nothing else from the frame.
#pragma once

#include <cstdint>
#include <cstddef>

namespace bw {

constexpr int kMaxBeds = 16;
constexpr int kKeypoints = 17;

enum MsgType : uint16_t {
    MSG_BED_REPORT = 0x0301,   // eye -> callmux, every processed frame
    MSG_BOARD_GET = 0x0302,    // board -> callmux, reply = BoardSnapshot
    MSG_STAFF_ACTION = 0x0303, // board -> callmux: ack / reset / pause / sensitivity
    MSG_EYE_HELLO = 0x0304,    // eye -> callmux at start-up (and after a restart), reply = EyeWelcome
    MSG_VIEW_REF = 0x0305,     // eye -> callmux once its "moved" reference is learned
};

// Posture the bed camera sees, most settled first. Produced by BedMonitor.
enum class Posture : uint8_t {
    Unknown = 0,  // nothing assessed yet
    Empty,        // nobody in view, bed not occupied
    Lying,        // in bed, trunk horizontal
    SittingUp,    // in bed, trunk upright, legs on the mattress
    AtEdge,       // upright, legs over the edge of the bed
    Standing,     // knees extended beside the bed
    OutOfBed,     // upright and away from the bed
    OnFloor,      // trunk horizontal outside the bed, below the mattress
};

// What the eye could see this frame. Anything but Ok means "can't see the bed".
enum class View : uint8_t {
    Ok = 0,
    Dark,       // too little light to read a pose
    Blocked,    // no detail in the frame: covered lens, curtain, condensation
    Moved,      // the bed is no longer where setup put it
    Unclear,    // a person is there but the joints that matter are not readable
    NoCamera,   // capture failed or timed out inside the eye
    Frozen,     // the camera keeps delivering the same picture
    NotFound,   // the bed is armed, but the patient has not been seen for lost_s
                // and was never seen getting up: covers, low light, or gone unseen
};

// Bed-exit stage, the clinical progression. Sensitivity decides which stage calls.
enum class Stage : uint8_t {
    None = 0,
    Watch,      // sat up (calls only at the highest sensitivity)
    PreExit,    // legs over the edge
    Exit,       // standing or gone from the bed
    Fall,       // on the floor
};

enum class Sensitivity : uint8_t {
    SitUp = 1,   // highest fall risk: call when the patient sits up
    Edge = 2,    // call when the legs go over the edge (default)
    Exit = 3,    // call only when the patient stands
};

struct MsgHeader {
    uint16_t type;
    uint16_t subtype;
    uint32_t length;  // total struct size, checked by the receiver
};

struct Keypoint2 {
    // Bed-relative: (0,0) = bed box top-left, (1,1) = bed box bottom-right.
    // Values outside [0,1] are off the bed. s = model confidence, 0..1.
    float x, y, s;
};

struct BedReport {
    MsgHeader hdr;
    uint8_t bed;            // 1..kMaxBeds
    uint8_t posture;        // Posture
    uint8_t view;           // View
    uint8_t stage;          // Stage of the committed posture while armed (not latched here;
                            // the aggregator latches calls)
    uint8_t armed;          // 1 once the patient has been settled in bed
    uint8_t person;         // 1 if a person was found this frame
    uint16_t infer_us;      // pose inference time for this frame
    uint32_t seq;           // frame sequence number since eye start
    uint32_t eye_pid;
    uint64_t t_capture_ns;  // CLOCK_MONOTONIC when the frame arrived
    uint64_t t_sent_ns;     // CLOCK_MONOTONIC just before MsgSend
    float trunk_deg;        // trunk angle from vertical
    float knee_deg;         // smaller visible knee angle
    float stage_since_s;    // how long the current stage has held
    char reason[48];        // short human reason, e.g. "both feet over the edge"
    Keypoint2 kp[kKeypoints];
};

struct EyeHello {
    MsgHeader hdr;
    uint8_t bed;
    uint8_t pad[3];
    uint32_t eye_pid;    // the server replaces this with the kernel's view of the sender
    uint32_t reserved;
    char camera[32];     // e.g. "camera unit 2" or a file name
};

// The view-check reference: a 64x48 edge-magnitude map, not a picture. Held by
// the aggregator so an eye restarted after a knock does not relearn the knocked
// view as the truth.
constexpr int kRefW = 64, kRefH = 48;

struct ViewRef {
    MsgHeader hdr;
    uint8_t bed;
    uint8_t pad[3];
    uint32_t eye_pid;
    float edge[kRefW * kRefH];
};

// Reply to MSG_EYE_HELLO: what the aggregator remembers about this bed.
struct EyeWelcome {
    MsgHeader hdr;
    uint8_t armed;       // 1 = the bed was armed when its last eye went away
    uint8_t have_ref;    // 1 = edge[] holds the reference learned at setup
    uint8_t pad[2];
    uint32_t reserved;
    float edge[kRefW * kRefH];
};

// Reply to MSG_BED_REPORT.
enum EyeAckFlags : uint32_t {
    ACK_DISARM = 1,      // staff cleared a "can't find the patient" call: forget the patient
};
struct EyeAck {
    int32_t status;      // 0 = accepted
    uint32_t flags;      // EyeAckFlags
};

enum class StaffAction : uint8_t {
    Ack = 1,           // silence the station tone; the call stays until cleared
    Reset = 2,         // "Clear call": clears a latched call; the bed stays armed and
                       // calls again if the patient goes further than they were
    Pause = 3,         // pause patient calls for personal care (auto-resumes, max 60 min)
    Resume = 4,
    SetSensitivity = 5,
};

struct StaffMsg {
    MsgHeader hdr;
    uint8_t bed;
    uint8_t action;      // StaffAction
    uint8_t value;       // Sensitivity for SetSensitivity, minutes for Pause
    uint8_t pad;
};

// Why a bed is calling, highest priority first. Order matters: it is the sort key.
enum class CallKind : uint8_t {
    None = 0,
    Watch,        // sat up, high-risk bed
    CantSee,      // view blocked / dark / moved / unclear
    MonitorLost,  // the bed's eye has gone silent: kernel timeout fired
    PreExit,      // legs over the edge
    Exit,         // standing / out of bed
    Fall,         // on the floor
};

// How a paused bed came back. Every pause ends on its own: there is no
// "off" for a bed, only a pause with a clock.
enum class RearmWhy : uint8_t {
    None = 0,
    TimeUp = 1,     // the pause ran out; nobody had to remember the bed
    Resumed = 2,    // staff pressed Resume watching
};

struct BedTile {
    uint8_t bed;
    uint8_t configured;
    uint8_t call;          // CallKind currently asserted on the relay
    uint8_t latched;       // 1 if the call stays until staff reset
    uint8_t acked;         // station tone silenced
    uint8_t paused;        // monitoring paused for care
    uint8_t sensitivity;   // Sensitivity
    uint8_t posture;       // last reported Posture
    uint8_t view;          // last reported View
    uint8_t armed;
    uint8_t online;        // eye reporting within its deadline
    uint8_t lost_latched;  // the monitor went silent on an armed bed: stays until cleared
    uint8_t relay_call;    // CallKind the relay's contact is showing (MonitorLost in fail-safe)
    uint8_t relay_differs; // 1 = the contact has disagreed with `call` for over a second
    uint8_t rearm_why;     // RearmWhy: the bed came back from a pause in the last kRearmShowS
    uint8_t pad2[1];
    uint32_t restarts;     // eye process changed (new pid) since the aggregator started
    float call_age_s;      // seconds since the call was raised
    float pause_left_s;
    float last_report_age_s;
    float alert_latency_ms; // capture -> relay asserted, for the most recent call (service data,
                            // not shown on the nurse board)
    float lost_for_s;      // how long the monitor was silent (lost_latched); < 0 = unknown
                           // (taken over from the relay at an aggregator restart)
    float rearmed_ago_s;   // seconds since the pause ended (rearm_why != 0)
    char reason[48];
    Keypoint2 kp[kKeypoints];
};

struct BoardSnapshot {
    MsgHeader hdr;
    uint8_t nbeds;
    uint8_t relay_fault;   // callmux could not drive /dev/nursecall
    uint8_t order[kMaxBeds]; // bed indices into tiles[], most urgent call first
    uint8_t relay_failsafe;// the relay answers, but is in fail-safe: every contact closed
    uint8_t pad[1];
    uint64_t t_now_ns;
    BedTile tiles[kMaxBeds];
};

// ---- /dev/nursecall devctl payloads (resource manager <-> callmux) ----------
// The devctl command number is 8 bits; we use 0x41.. in class _DCMD_MISC.
constexpr int kNcCmdSet = 0x41;
constexpr int kNcCmdKick = 0x42;
constexpr int kNcCmdGet = 0x43;

struct NcSet {
    uint8_t bed;      // 1..kMaxBeds
    uint8_t kind;     // CallKind (None clears the contact)
    uint8_t pad[2];
    uint64_t t_capture_ns;  // the frame that caused it, for latency accounting
};

struct NcState {
    uint8_t nbeds;
    uint8_t failsafe;         // 1 = watchdog expired, every contact forced closed
    uint8_t contact[kMaxBeds];// 1 = contact closed (calling)
    uint8_t kind[kMaxBeds];   // CallKind per bed, as the contact shows it (MonitorLost in fail-safe)
    uint8_t commanded[kMaxBeds]; // CallKind the controller last commanded, fail-safe or not
    uint8_t booting;          // 1 = no controller seen yet (boot grace running)
    uint8_t pad[1];
    uint32_t watchdog_ms;
    uint64_t asserted_ns[kMaxBeds]; // CLOCK_MONOTONIC when each contact last closed
};

template <typename T>
inline void init_header(T& m, uint16_t type) {
    m.hdr.type = type;
    m.hdr.subtype = 0;
    m.hdr.length = static_cast<uint32_t>(sizeof(T));
}

static_assert(sizeof(MsgHeader) == 8, "header layout");
static_assert(offsetof(BedReport, bed) == 8, "report layout");
static_assert(sizeof(BedReport) % 8 == 0, "report padding");
static_assert(sizeof(BoardSnapshot) < 8192, "snapshot must fit one reply");
static_assert(sizeof(ViewRef) % 8 == 0, "view ref padding");
static_assert(sizeof(EyeWelcome) % 8 == 0, "welcome padding");

const char* posture_name(Posture p);
const char* view_name(View v);
const char* stage_name(Stage s);
const char* call_name(CallKind k);
const char* sensitivity_name(Sensitivity s);

}  // namespace bw
