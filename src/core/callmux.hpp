// The ward's nurse-call aggregator, minus the operating system.
//
// One instance owns every bed. It is driven by four inputs, each a plain
// function call so it can be unit-tested and so the QNX server
// (src/qnx/callmux_qnx.cpp) and the host server (src/host/callmux_host.cpp)
// share the decisions and differ only in how messages and timers arrive:
//
//   on_report()    a BedReport from a bed's eye
//   on_deadline()  that bed's kernel timer expired: no report in deadline_ms
//   on_staff()     ack / clear / pause / sensitivity from the station board
//   tick()         periodic housekeeping (pause expiry)
//
// Each returns the relay changes to make on /dev/nursecall. A bed that stops
// reporting is itself a call (CallKind::MonitorLost): silence is never "ok".
//
// Who may say what: each eye connection is bound to one bed and one pid by its
// hello (admit_report), and staff actions are accepted only from connections
// that are not eyes (admit_staff). The servers add the OS check on top (QNX:
// the sender's uid from ConnectClientInfo).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "protocol.hpp"

namespace bw {

// The OS half of the staff check (QNX: the sender's effective uid from
// ConnectClientInfo). With -B the sender must be the board's uid. Without it the
// aggregator fails closed: only its own uid may clear, pause or read the ward.
inline bool staff_uid_ok(int board_uid, int self_euid, int sender_euid) {
    return sender_euid >= 0 && sender_euid == (board_uid >= 0 ? board_uid : self_euid);
}

struct BedConfig {
    int bed = 0;                       // 1..kMaxBeds
    std::string label;                 // "Bay 2 bed 1"
    std::string source;                // camera unit or file, for the eye
    float zone[4] = {0, 0, 0, 0};      // bed box, fractions of the frame (x0 y0 x1 y1)
    Sensitivity sensitivity = Sensitivity::Edge;
    uint32_t deadline_ms = 1000;       // max gap between reports before the bed calls
    float cant_see_s = 2.0f;           // window over which the view is judged
    float cant_see_frac = 0.6f;        // share of bad reports in the window that calls
    float startup_grace_s = 20.0f;     // first report may take this long (model load)
    float restart_grace_s = 2.0f;      // ...but after an aggregator restart the eyes are already
                                       // running and only have to reconnect
    float lost_latch_s = 3.0f;         // an armed bed silent this long keeps calling until cleared
    bool loop = false;                 // replay source: loop the clip (eye only)
};

constexpr int kMaxPauseMin = 60;

struct RelayCmd {
    int bed;
    CallKind kind;
    uint64_t t_capture_ns;  // frame that caused it (0 for a timer-raised call)
};

CallKind patient_call(Stage s, Sensitivity sens);

// Something about a bed's watch the ward log should carry: a pause starting
// and the bed arming itself again. take_pause_notes() hands them out once.
struct PauseNote {
    int bed;
    bool paused;          // true: a pause began; false: the bed re-armed
    int minutes;          // length of the pause (paused)
    RearmWhy why;         // how it ended (re-armed)
    CallKind call_now;    // re-armed: what the bed calls at that moment
};
// "bed 1 paused for care, re-arms by itself in 1 min" / "bed 1 re-armed: pause ran out, ..."
std::string pause_note_line(const PauseNote& n);

class CallMux {
public:
    CallMux(std::vector<BedConfig> beds, uint64_t start_ns);

    // Connection ids are the server's: QNX scoid, host socket fd. -1 = none.
    enum class Hello { Ok, NoSuchBed, ConnTaken, BedTaken };
    Hello admit_hello(int64_t conn, const EyeHello& h) const;
    bool admit_eye(int64_t conn, int bed, uint32_t pid) const;
    bool admit_report(int64_t conn, const BedReport& r) const { return admit_eye(conn, r.bed, r.eye_pid); }
    bool admit_staff(int64_t conn) const;
    void on_disconnect(int64_t conn);

    // Call admit_hello() first. Fills `welcome` with what the aggregator
    // remembers about the bed (armed, view reference).
    std::vector<RelayCmd> on_hello(const EyeHello& h, int64_t conn, uint64_t now_ns, EyeWelcome* welcome = nullptr);
    // Call admit_report() first. Returns the flags for the eye's EyeAck in *ack_flags.
    std::vector<RelayCmd> on_report(const BedReport& r, uint64_t now_ns, uint32_t* ack_flags = nullptr);
    void on_view_ref(const ViewRef& v);
    // Flags for the next EyeAck to this bed's eye (clears them). on_report()
    // calls it itself; the QNX server calls it to reply before deciding.
    uint32_t take_ack_flags(int bed);
    std::vector<RelayCmd> on_deadline(int bed, uint64_t now_ns);
    std::vector<RelayCmd> on_staff(const StaffMsg& m, uint64_t now_ns);
    std::vector<RelayCmd> tick(uint64_t now_ns);

    // At start-up, once the relay has answered: take over what it is still
    // doing (NcState::commanded). A restarted aggregator must not drop a
    // latched call, and must not leave a contact closed that nobody can clear:
    //   - patient calls stay latched until a nurse clears them;
    //   - MONITOR SILENT stays until cleared: nobody can vouch for the patient
    //     while the old aggregator was down;
    //   - any other contact (CAN'T SEE) is held until that bed's eye reports,
    //     then follows what the eye says.
    // Every bed's contact is then driven to the new state by RelayDriver, which
    // compares commanded with wanted on every cycle (so nothing stays closed
    // behind the board's back). A relay that has already been driven
    // (booting == 0) means this is a restart: the eyes are running, so the
    // first-report grace is restart_grace_s, not the cold-boot startup_grace_s.
    void adopt(const NcState& relay, uint64_t now_ns);
    bool restarted() const { return restarted_; }
    // How long bed `index` may go without its first report.
    uint32_t grace_ms(int index) const;
    // Every bed has reported since start-up, or its grace is over: the
    // aggregator knows the whole ward.
    bool all_known(uint64_t now_ns) const;

    // The relay confirmed a contact change at asserted_ns.
    void note_asserted(int bed, uint64_t asserted_ns);
    void set_relay_fault(bool fault) { relay_fault_ = fault; }
    // What the relay reports it is doing. A contact that disagrees with the
    // call for more than kRelayDiffersS is shown on the board as it really is.
    void note_relay(const NcState& st, uint64_t now_ns);
    static constexpr float kRelayDiffersS = 1.0f;
    // A clear holds until the patient settles: lying back counts at once, any
    // other lower stage once it has held this long (a one-frame sit-up does not).
    static constexpr float kSettleHoldS = 3.0f;
    // How long the board marks a bed as freshly re-armed after a pause.
    static constexpr float kRearmShowS = 60.0f;

    std::vector<PauseNote> take_pause_notes();

    BoardSnapshot snapshot(uint64_t now_ns) const;
    uint32_t deadline_ms(int bed) const;
    int nbeds() const { return static_cast<int>(beds_.size()); }
    const BedConfig& config(int index) const { return beds_[index].cfg; }
    int index_of(int bed) const;
    CallKind call(int bed) const;

private:
    struct Bed {
        BedConfig cfg;
        bool online = false;
        bool ever_reported = false;
        uint64_t last_report_ns = 0;
        BedReport last{};
        // View judged over a window of reports: (time, bad) pairs.
        std::vector<std::pair<uint64_t, bool>> view_window;
        bool cant_see = false;
        CallKind latched = CallKind::None;
        // After a clear (or a pause), patient calls up to and including this
        // one stay quiet; anything further calls. It ratchets down as the
        // patient settles, so a patient who lies back and gets up again calls.
        CallKind suppress_upto = CallKind::None;
        uint64_t below_since = 0;     // patient below suppress_upto since (for kSettleHoldS)
        CallKind adopted = CallKind::None;  // relay's contact at a restart, held until the first report
        CallKind relay_kind = CallKind::None;  // what the relay says the contact is doing
        bool relay_known = false;
        uint64_t relay_differs_since = 0;
        CallKind shown = CallKind::None;
        uint64_t shown_since = 0;
        uint64_t raised_capture_ns = 0;
        bool acked = false;
        uint64_t paused_until = 0;
        bool resume_asked = false;    // staff pressed Resume: the pause ends now, by hand
        uint64_t rearmed_ns = 0;      // when the last pause ended
        RearmWhy rearm_why = RearmWhy::None;
        uint64_t offline_since = 0;
        bool armed_at_loss = false;   // the bed was armed when its eye went silent
        bool lost_latched = false;    // ...and the outage was long or the eye came back changed
        float lost_for_s = 0;
        bool disarm_pending = false;  // tell the eye to forget the patient (staff cleared NotFound)
        int64_t conn = -1;            // connection the current eye said hello on
        uint32_t eye_pid = 0;
        uint32_t restarts = 0;
        float alert_latency_ms = -1;
        bool have_ref = false;
        std::vector<float> ref;
    };

    std::vector<RelayCmd> settle(Bed& b, uint64_t now_ns, uint64_t capture_ns);
    CallKind compute(Bed& b, uint64_t now_ns);

    std::vector<Bed> beds_;
    uint64_t start_ns_;
    bool relay_fault_ = false;
    bool relay_failsafe_ = false;
    bool restarted_ = false;
    std::vector<PauseNote> notes_;
};

}  // namespace bw
