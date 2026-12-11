#include "relay_driver.hpp"

#include <chrono>

#include "clock.hpp"

namespace bw {

RelayDriver::RelayDriver(RelayPort& port, uint32_t period_ms, std::function<void()> on_start)
    : port_(port), period_ms_(period_ms), on_start_(std::move(on_start)) {}

RelayDriver::~RelayDriver() {
    stop();
    if (thread_.joinable()) thread_.join();
}

void RelayDriver::start() { thread_ = std::thread([this] { run(); }); }

void RelayDriver::stop() {
    std::lock_guard<std::mutex> lk(mu_);
    stop_ = true;
    cv_.notify_one();
}

void RelayDriver::want(int bed, CallKind kind, uint64_t t_capture_ns) {
    if (bed < 1 || bed > kMaxBeds) return;
    std::lock_guard<std::mutex> lk(mu_);
    const int i = bed - 1;
    if (have_want_[i] && want_[i] == kind) return;
    have_want_[i] = true;
    want_[i] = kind;
    capture_[i] = t_capture_ns;
    poke_ = true;
    cv_.notify_one();
}

void RelayDriver::hold_failsafe(bool hold) {
    std::lock_guard<std::mutex> lk(mu_);
    hold_ = hold;
}

RelayDriver::View RelayDriver::take() {
    std::lock_guard<std::mutex> lk(mu_);
    View v = view_;
    view_.asserted.clear();
    return v;
}

void RelayDriver::cycle(uint64_t now) {
    bool have[kMaxBeds];
    CallKind want[kMaxBeds];
    uint64_t cap[kMaxBeds];
    bool hold;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (int i = 0; i < kMaxBeds; ++i) {
            have[i] = have_want_[i];
            want[i] = want_[i];
            cap[i] = capture_[i];
        }
        hold = hold_;
        view_.busy_since_ns = now;
    }
    std::vector<std::pair<int, uint64_t>> asserted;
    std::string err;
    auto fail = [&](const std::string& what) {
        port_.close();
        st_fresh_ = false;
        std::lock_guard<std::mutex> lk(mu_);
        view_.error = what;
        view_.busy_since_ns = 0;
    };

    if (!port_.connected() && !port_.open(err)) return fail(err);
    if (!st_fresh_ || now - last_get_ns_ >= static_cast<uint64_t>(period_ms_) * 1000000ull) {
        if (!port_.get(st_)) return fail("no answer to a state read");
        st_fresh_ = true;
        last_get_ns_ = now;
        std::lock_guard<std::mutex> lk(mu_);
        if (!view_.known) view_.first = st_;
    }
    const int n = st_.nbeds < kMaxBeds ? st_.nbeds : kMaxBeds;
    for (int i = 0; i < n; ++i) {
        if (!have[i] || static_cast<CallKind>(st_.commanded[i]) == want[i]) continue;
        NcSet s{};
        s.bed = static_cast<uint8_t>(i + 1);
        s.kind = static_cast<uint8_t>(want[i]);
        s.t_capture_ns = cap[i];
        NcState out{};
        if (!port_.set(s, out)) return fail("no answer to a contact command");
        st_ = out;
        if (want[i] != CallKind::None) asserted.emplace_back(i + 1, st_.asserted_ns[i]);
    }
    if (!(hold && st_.failsafe)) {
        if (!port_.kick()) return fail("no answer to a watchdog kick");
        if (st_.failsafe) st_fresh_ = false;  // the kick ended it: read the contacts again
    }
    std::lock_guard<std::mutex> lk(mu_);
    view_.known = true;
    view_.last_ok_ns = now;
    view_.busy_since_ns = 0;
    view_.state = st_;
    view_.error.clear();
    view_.asserted.insert(view_.asserted.end(), asserted.begin(), asserted.end());
}

void RelayDriver::run() {
    if (on_start_) on_start_();
    std::unique_lock<std::mutex> lk(mu_);
    while (!stop_) {
        poke_ = false;
        lk.unlock();
        cycle(now_ns());
        lk.lock();
        if (stop_) break;
        cv_.wait_for(lk, std::chrono::milliseconds(period_ms_), [this] { return stop_ || poke_; });
    }
}

}  // namespace bw
