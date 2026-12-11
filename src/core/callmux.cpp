#include "callmux.hpp"

#include <algorithm>
#include <cstring>

namespace bw {

namespace {
constexpr uint64_t kNs = 1000000000ull;
bool is_patient_call(CallKind k) {
    return k == CallKind::Watch || k == CallKind::PreExit || k == CallKind::Exit ||
           k == CallKind::Fall;
}
}  // namespace

CallKind patient_call(Stage s, Sensitivity sens) {
    switch (s) {
        case Stage::Fall: return CallKind::Fall;
        case Stage::Exit: return CallKind::Exit;
        case Stage::PreExit:
            return sens == Sensitivity::Exit ? CallKind::None : CallKind::PreExit;
        case Stage::Watch:
            return sens == Sensitivity::SitUp ? CallKind::Watch : CallKind::None;
        default: return CallKind::None;
    }
}

CallMux::CallMux(std::vector<BedConfig> beds, uint64_t start_ns) : start_ns_(start_ns) {
    for (auto& c : beds) {
        Bed b;
        b.cfg = c;
        beds_.push_back(b);
    }
}

int CallMux::index_of(int bed) const {
    for (size_t i = 0; i < beds_.size(); ++i)
        if (beds_[i].cfg.bed == bed) return static_cast<int>(i);
    return -1;
}

uint32_t CallMux::deadline_ms(int bed) const {
    const int i = index_of(bed);
    return i < 0 ? 1000 : beds_[i].cfg.deadline_ms;
}

CallKind CallMux::call(int bed) const {
    const int i = index_of(bed);
    return i < 0 ? CallKind::None : beds_[i].shown;
}

namespace {
int rank(CallKind k) { return static_cast<int>(k); }
}  // namespace

CallKind CallMux::compute(Bed& b, uint64_t now) {
    const bool paused = b.paused_until > now;
    if (!paused && b.paused_until) {
        // The pause is over: the bed is fully live again. A patient who is
        // still up when care ends is a call now, not when they next lie down.
        b.paused_until = 0;
        b.suppress_upto = CallKind::None;
        b.below_since = 0;
        b.rearmed_ns = now;
        b.rearm_why = b.resume_asked ? RearmWhy::Resumed : RearmWhy::TimeUp;
        b.resume_asked = false;
        notes_.push_back({b.cfg.bed, false, 0, b.rearm_why, CallKind::None});
    }

    CallKind patient = CallKind::None;
    if (b.online) {
        const auto stage = static_cast<Stage>(b.last.stage);
        patient = patient_call(stage, b.cfg.sensitivity);
        if (paused) {
            // A pause quiets the patient getting up while a nurse is in the
            // room. A fall is never quieted: the nurse may have left, and the
            // patient on the floor is what this product exists for.
            if (patient != CallKind::Fall) patient = CallKind::None;
        } else {
            // A clear holds only for what the nurse saw. The patient settling
            // back lowers it; going further than it (edge -> standing) calls
            // again. Lying back, or a lower stage that is itself a call at
            // this sensitivity (standing -> edge), lowers it at once. Sitting
            // up when that is not a call lowers it only once held for
            // kSettleHoldS, so one sit-up frame between two edge frames does
            // not re-sound a call the nurse has just cleared.
            if (rank(patient) < rank(b.suppress_upto)) {
                if (!b.below_since) b.below_since = now;
                if (stage == Stage::None || patient != CallKind::None ||
                    now - b.below_since >= static_cast<uint64_t>(kSettleHoldS * kNs)) {
                    b.suppress_upto = patient;
                    b.below_since = 0;
                }
            } else {
                b.below_since = 0;
            }
            if (patient != CallKind::Fall && patient != CallKind::None && rank(patient) <= rank(b.suppress_upto))
                patient = CallKind::None;
        }
    }
    if (rank(patient) > rank(b.latched)) b.latched = patient;

    CallKind system = CallKind::None;
    if (!b.online) {
        const float grace_s = restarted_ ? b.cfg.restart_grace_s : b.cfg.startup_grace_s;
        const bool in_grace = !b.ever_reported && now - start_ns_ < static_cast<uint64_t>(grace_s * kNs);
        if (!in_grace) system = CallKind::MonitorLost;
        // After a restart, what the relay was showing stands until the eye
        // has said something.
        if (!b.ever_reported && rank(b.adopted) > rank(system)) system = b.adopted;
    } else if (b.lost_latched) {
        system = CallKind::MonitorLost;
    } else if (b.cant_see && !paused) {
        // Personal care often blocks the view (curtain, nurse in front of the
        // camera); a silent monitor is never paused.
        system = CallKind::CantSee;
    }
    return std::max(b.latched, system);
}

std::vector<RelayCmd> CallMux::settle(Bed& b, uint64_t now, uint64_t capture_ns) {
    std::vector<RelayCmd> out;
    const size_t notes_before = notes_.size();
    const CallKind want = compute(b, now);
    // A bed that re-arms with the patient already up calls in the same step;
    // the ward log says so on the re-arm line.
    for (size_t i = notes_before; i < notes_.size(); ++i) notes_[i].call_now = want;
    if (want != b.shown) {
        if (rank(want) > rank(b.shown)) {
            b.acked = false;          // anything more urgent sounds again
            b.raised_capture_ns = capture_ns;
            b.alert_latency_ms = -1;
        }
        b.shown = want;
        b.shown_since = now;
        out.push_back({b.cfg.bed, want, capture_ns});
    }
    return out;
}

CallMux::Hello CallMux::admit_hello(int64_t conn, const EyeHello& h) const {
    const int i = index_of(h.bed);
    if (i < 0) return Hello::NoSuchBed;
    for (size_t j = 0; j < beds_.size(); ++j)
        if (static_cast<int>(j) != i && conn >= 0 && beds_[j].conn == conn) return Hello::ConnTaken;
    const Bed& b = beds_[i];
    // A second live eye claiming a bed that is reporting is a set-up error
    // (two eyes started with the same bed number). Keep the one we have.
    if (b.online && b.conn >= 0 && b.conn != conn && b.eye_pid != h.eye_pid) return Hello::BedTaken;
    return Hello::Ok;
}

bool CallMux::admit_eye(int64_t conn, int bed, uint32_t pid) const {
    const int i = index_of(bed);
    if (i < 0) return false;
    const Bed& b = beds_[i];
    return b.conn >= 0 && b.conn == conn && pid == b.eye_pid;
}

bool CallMux::admit_staff(int64_t conn) const {
    for (const auto& b : beds_)
        if (conn >= 0 && b.conn == conn) return false;  // an eye's connection
    return true;
}

void CallMux::on_disconnect(int64_t conn) {
    for (auto& b : beds_)
        if (b.conn == conn) b.conn = -1;
}

std::vector<RelayCmd> CallMux::on_report(const BedReport& r, uint64_t now, uint32_t* ack_flags) {
    if (ack_flags) *ack_flags = 0;
    const int i = index_of(r.bed);
    if (i < 0) return {};
    Bed& b = beds_[i];
    if (!b.online) {
        if (b.ever_reported && b.armed_at_loss) {
            // The eye is back. If it was gone long enough for the patient to
            // have left, or it is a different eye, or it no longer thinks the
            // bed is armed, nobody can vouch for the patient: keep calling.
            const bool long_gap = now - b.offline_since >= static_cast<uint64_t>(b.cfg.lost_latch_s * kNs);
            if (long_gap || !r.armed) {
                b.lost_latched = true;
                b.lost_for_s = static_cast<float>(now - b.offline_since) / 1e9f;
            }
        }
        b.armed_at_loss = false;
        b.view_window.clear();
        b.cant_see = false;
    }
    b.last = r;
    b.online = true;
    b.ever_reported = true;
    b.last_report_ns = now;

    // Judge the view over a window, so one clear frame in ten does not hide
    // a covered lens, and one dark frame does not call.
    const uint64_t win = static_cast<uint64_t>(b.cfg.cant_see_s * kNs);
    b.view_window.emplace_back(now, static_cast<View>(r.view) != View::Ok);
    size_t drop = 0;
    while (drop < b.view_window.size() && now - b.view_window[drop].first > win) ++drop;
    // Keep the newest entry older than the window as the anchor of its span.
    if (drop > 0) b.view_window.erase(b.view_window.begin(), b.view_window.begin() + static_cast<long>(drop - 1));
    const uint64_t span = now - b.view_window.front().first;
    int bad = 0;
    for (const auto& e : b.view_window) bad += e.second ? 1 : 0;
    const float frac = static_cast<float>(bad) / static_cast<float>(b.view_window.size());
    if (!b.cant_see && span >= win && frac >= b.cfg.cant_see_frac) b.cant_see = true;
    else if (b.cant_see && frac < b.cfg.cant_see_frac / 2) b.cant_see = false;

    if (ack_flags) *ack_flags = take_ack_flags(r.bed);
    return settle(b, now, r.t_capture_ns);
}

uint32_t CallMux::take_ack_flags(int bed) {
    const int i = index_of(bed);
    if (i < 0) return 0;
    Bed& b = beds_[i];
    uint32_t f = 0;
    if (b.disarm_pending) {
        f |= ACK_DISARM;
        b.disarm_pending = false;
    }
    return f;
}

std::vector<RelayCmd> CallMux::on_hello(const EyeHello& h, int64_t conn, uint64_t now, EyeWelcome* w) {
    const int i = index_of(h.bed);
    if (i < 0) return {};
    Bed& b = beds_[i];
    // Restarts are counted by a new process, not by hellos: an eye that
    // reconnects after a send timeout is the same eye.
    if (b.eye_pid != 0 && h.eye_pid != b.eye_pid) {
        ++b.restarts;
        if (b.last.armed && b.online) b.armed_at_loss = true;  // replaced while reporting
    }
    b.eye_pid = h.eye_pid;
    b.conn = conn;
    if (w) {
        std::memset(w, 0, sizeof *w);
        init_header(*w, MSG_EYE_HELLO);
        w->armed = b.ever_reported && b.last.armed && !b.disarm_pending ? 1 : 0;
        if (b.have_ref) {
            w->have_ref = 1;
            std::memcpy(w->edge, b.ref.data(), sizeof w->edge);
        }
    }
    return settle(b, now, 0);
}

void CallMux::on_view_ref(const ViewRef& v) {
    const int i = index_of(v.bed);
    if (i < 0) return;
    Bed& b = beds_[i];
    if (b.have_ref) return;  // the first reference (taken at setup) is the truth
    b.ref.assign(v.edge, v.edge + kRefW * kRefH);
    b.have_ref = true;
}

std::vector<RelayCmd> CallMux::on_deadline(int bed, uint64_t now) {
    const int i = index_of(bed);
    if (i < 0) return {};
    Bed& b = beds_[i];
    // A stale timer can race a report that just arrived; trust the clock.
    if (b.online && now - b.last_report_ns < static_cast<uint64_t>(b.cfg.deadline_ms) * 1000000ull)
        return {};
    if (b.online) {
        b.online = false;
        b.offline_since = b.last_report_ns;
        b.armed_at_loss = b.last.armed && b.paused_until <= now;
    }
    return settle(b, now, 0);
}

std::vector<RelayCmd> CallMux::on_staff(const StaffMsg& m, uint64_t now) {
    std::vector<RelayCmd> out;
    const auto action = static_cast<StaffAction>(m.action);
    // Ward-wide actions are limited to the harmless ones.
    if (m.bed == 0 && action != StaffAction::Ack && action != StaffAction::Resume) return out;
    for (auto& b : beds_) {
        if (m.bed != 0 && b.cfg.bed != m.bed) continue;
        switch (action) {
            case StaffAction::Ack: b.acked = true; break;
            case StaffAction::Reset: {
                // "Clear call": what the patient is doing right now is known to
                // the nurse; anything further calls again.
                const CallKind live = b.online ? patient_call(static_cast<Stage>(b.last.stage), b.cfg.sensitivity)
                                               : CallKind::None;
                b.suppress_upto = live == CallKind::Fall ? CallKind::None : live;
                b.latched = CallKind::None;
                b.adopted = CallKind::None;
                b.below_since = 0;
                b.acked = false;
                if (b.online) b.lost_latched = false;
                if (b.online && static_cast<View>(b.last.view) == View::NotFound) {
                    // The nurse has found the patient (or the bed is empty):
                    // the eye forgets the patient and re-arms when they settle.
                    b.disarm_pending = true;
                    b.cant_see = false;
                    b.view_window.clear();
                }
                break;
            }
            case StaffAction::Pause: {
                uint64_t mins = m.value ? m.value : 15;
                if (mins > static_cast<uint64_t>(kMaxPauseMin)) mins = kMaxPauseMin;
                b.paused_until = now + mins * 60ull * kNs;
                b.resume_asked = false;
                b.rearm_why = RearmWhy::None;
                notes_.push_back({b.cfg.bed, true, static_cast<int>(mins), RearmWhy::None, CallKind::None});
                b.latched = CallKind::None;
                b.suppress_upto = CallKind::None;
                b.lost_latched = false;
                break;
            }
            case StaffAction::Resume:
                if (b.paused_until) {
                    b.paused_until = now;  // compute() ends it
                    b.resume_asked = true;
                }
                break;
            case StaffAction::SetSensitivity:
                if (m.value >= 1 && m.value <= 3) b.cfg.sensitivity = static_cast<Sensitivity>(m.value);
                break;
        }
        auto cmds = settle(b, now, 0);
        out.insert(out.end(), cmds.begin(), cmds.end());
    }
    return out;
}

std::vector<RelayCmd> CallMux::tick(uint64_t now) {
    std::vector<RelayCmd> out;
    for (auto& b : beds_) {
        if (b.online && now - b.last_report_ns >= static_cast<uint64_t>(b.cfg.deadline_ms) * 1000000ull) {
            // Belt and braces if a timer was lost.
            b.online = false;
            b.offline_since = b.last_report_ns;
            b.armed_at_loss = b.last.armed && b.paused_until <= now;
        }
        auto cmds = settle(b, now, 0);
        out.insert(out.end(), cmds.begin(), cmds.end());
    }
    return out;
}

void CallMux::adopt(const NcState& relay, uint64_t now) {
    restarted_ = relay.booting == 0;
    for (auto& b : beds_) {
        if (b.cfg.bed < 1 || b.cfg.bed > relay.nbeds) continue;
        const auto k = static_cast<CallKind>(relay.commanded[b.cfg.bed - 1]);
        if (is_patient_call(k)) b.latched = k;
        if (k == CallKind::MonitorLost) {
            b.lost_latched = true;
            b.lost_for_s = -1;  // unknown: it began under the previous aggregator
        }
        if (!b.ever_reported) b.adopted = k;
    }
    note_relay(relay, now);
}

std::string pause_note_line(const PauseNote& n) {
    std::string s = "bed " + std::to_string(n.bed);
    if (n.paused) return s + " paused for care, re-arms by itself in " + std::to_string(n.minutes) + " min";
    s += n.why == RearmWhy::Resumed ? " re-armed: staff resumed watching" : " re-armed: pause ran out, nobody pressed anything";
    s += n.call_now == CallKind::None ? ", nothing to call" : std::string(", calls ") + call_name(n.call_now) + " now";
    return s;
}

std::vector<PauseNote> CallMux::take_pause_notes() {
    std::vector<PauseNote> out;
    out.swap(notes_);
    return out;
}

uint32_t CallMux::grace_ms(int index) const {
    const BedConfig& c = beds_[index].cfg;
    return static_cast<uint32_t>((restarted_ ? c.restart_grace_s : c.startup_grace_s) * 1000.0f);
}

bool CallMux::all_known(uint64_t now) const {
    for (size_t i = 0; i < beds_.size(); ++i)
        if (!beds_[i].ever_reported && now - start_ns_ < static_cast<uint64_t>(grace_ms(static_cast<int>(i))) * 1000000ull)
            return false;
    return true;
}

void CallMux::note_relay(const NcState& st, uint64_t now) {
    relay_failsafe_ = st.failsafe != 0;
    for (auto& b : beds_) {
        if (b.cfg.bed < 1 || b.cfg.bed > st.nbeds) continue;
        b.relay_known = true;
        b.relay_kind = static_cast<CallKind>(st.kind[b.cfg.bed - 1]);
        if (b.relay_kind != b.shown) {
            if (!b.relay_differs_since) b.relay_differs_since = now;
        } else {
            b.relay_differs_since = 0;
        }
    }
}

void CallMux::note_asserted(int bed, uint64_t asserted_ns) {
    const int i = index_of(bed);
    if (i < 0) return;
    Bed& b = beds_[i];
    if (b.raised_capture_ns && asserted_ns >= b.raised_capture_ns && b.alert_latency_ms < 0)
        b.alert_latency_ms = static_cast<float>(asserted_ns - b.raised_capture_ns) / 1e6f;
}

BoardSnapshot CallMux::snapshot(uint64_t now) const {
    BoardSnapshot s;
    std::memset(&s, 0, sizeof s);
    init_header(s, MSG_BOARD_GET);
    s.nbeds = static_cast<uint8_t>(beds_.size());
    s.relay_fault = relay_fault_ ? 1 : 0;
    s.relay_failsafe = relay_failsafe_ && !relay_fault_ ? 1 : 0;
    s.t_now_ns = now;
    std::vector<int> order;
    for (size_t i = 0; i < beds_.size() && i < static_cast<size_t>(kMaxBeds); ++i) {
        const Bed& b = beds_[i];
        BedTile& t = s.tiles[i];
        t.bed = static_cast<uint8_t>(b.cfg.bed);
        t.configured = 1;
        t.call = static_cast<uint8_t>(b.shown);
        t.latched = is_patient_call(b.latched) ? 1 : 0;
        t.acked = b.acked ? 1 : 0;
        t.paused = b.paused_until > now ? 1 : 0;
        t.pause_left_s = t.paused ? static_cast<float>(b.paused_until - now) / 1e9f : 0;
        const bool fresh_rearm = !t.paused && b.rearm_why != RearmWhy::None &&
                                 now - b.rearmed_ns < static_cast<uint64_t>(kRearmShowS * kNs);
        t.rearm_why = fresh_rearm ? static_cast<uint8_t>(b.rearm_why) : 0;
        t.rearmed_ago_s = fresh_rearm ? static_cast<float>(now - b.rearmed_ns) / 1e9f : 0;
        t.sensitivity = static_cast<uint8_t>(b.cfg.sensitivity);
        t.posture = b.last.posture;
        t.view = b.last.view;
        t.armed = b.last.armed;
        t.online = b.online ? 1 : 0;
        t.restarts = b.restarts;
        t.lost_latched = b.lost_latched ? 1 : 0;
        // The board shows the corridor as it is: a contact the relay holds
        // closed (or open) against the call, for longer than a command takes.
        t.relay_call = static_cast<uint8_t>(b.relay_kind);
        t.relay_differs = !relay_fault_ && b.relay_known && b.relay_differs_since &&
                                  now - b.relay_differs_since >= static_cast<uint64_t>(kRelayDiffersS * kNs)
                              ? 1
                              : 0;
        t.lost_for_s = b.lost_for_s;
        t.call_age_s = b.shown == CallKind::None ? 0 : static_cast<float>(now - b.shown_since) / 1e9f;
        t.last_report_age_s =
            b.ever_reported ? static_cast<float>(now - b.last_report_ns) / 1e9f : -1.0f;
        t.alert_latency_ms = b.alert_latency_ms;
        std::memcpy(t.reason, b.last.reason, sizeof t.reason);
        t.reason[sizeof t.reason - 1] = 0;
        std::memcpy(t.kp, b.last.kp, sizeof t.kp);
        order.push_back(static_cast<int>(i));
    }
    // A closed contact the aggregator did not ask for ranks as the call it is.
    auto urgency = [&](int i) {
        const CallKind k = s.tiles[i].relay_differs && rank(beds_[i].relay_kind) > rank(beds_[i].shown)
                               ? beds_[i].relay_kind
                               : beds_[i].shown;
        return rank(k);
    };
    std::stable_sort(order.begin(), order.end(), [&](int a, int c) {
        const Bed &x = beds_[a], &y = beds_[c];
        if (urgency(a) != urgency(c)) return urgency(a) > urgency(c);
        if (urgency(a) == 0) return x.cfg.bed < y.cfg.bed;
        return x.shown_since < y.shown_since;  // oldest call first within a priority
    });
    for (size_t i = 0; i < order.size(); ++i) s.order[i] = static_cast<uint8_t>(order[i]);
    return s;
}

}  // namespace bw
