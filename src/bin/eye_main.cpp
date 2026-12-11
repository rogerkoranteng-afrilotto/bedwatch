// bw-eye: one process per bed camera. The only process that ever holds a frame.
//
//   bw-eye -w ward.conf -b BED [-m models] [-c thresholds.conf] [-l] [-p prio]
//
// Start-up: read config and models, open the camera, then seal (no further
// storage writes are possible), then connect to the aggregator. Every
// processed frame becomes one BedReport sent with a synchronous MsgSend; the
// aggregator's per-bed deadline turns a stalled or dead eye into a call.
// Every send gives up after kSendTimeoutMs, so a stopped aggregator cannot
// stall the eye past its HAM heartbeat.
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstring>
#include <memory>
#include <string>

#include "capture.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "eye_os.hpp"
#include "eye_pipeline.hpp"
#include "platform.hpp"

using namespace bw;

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int) { g_stop = 1; }

int main(int argc, char** argv) {
    // Start clean: no descriptor inherited from whoever launched us (a shell,
    // a test runner) survives into the process that holds frames. Only
    // stdin/stdout/stderr (the log) stay; everything else this process opens
    // happens before the seal and is checked by tests/e2e_replay.sh.
    for (int fd = 3; fd < 1024; ++fd) close(fd);

    std::string ward_path = "config/ward.conf", models = "models", th_path;
    int bed_id = 0, prio = 22, threads = 2;
    bool loop = false, seal = true;
    int c;
    while ((c = getopt(argc, argv, "w:b:m:c:lp:t:U")) != -1) {
        switch (c) {
            case 'w': ward_path = optarg; break;
            case 'b': bed_id = atoi(optarg); break;
            case 'm': models = optarg; break;
            case 'c': th_path = optarg; break;
            case 'l': loop = true; break;
            case 'p': prio = atoi(optarg); break;
            case 't': threads = atoi(optarg); break;
            case 'U': seal = false; break;  // development only: leave storage reachable
            default:
                fprintf(stderr, "usage: bw-eye -w ward.conf -b bed [-m models] [-c thresholds] [-l] [-p prio]\n");
                return 2;
        }
    }
    char name[24];
    snprintf(name, sizeof name, "bw-eye%d", bed_id);
    plat::log_init(name);
    plat::trace_init(name);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    WardConfig ward;
    std::string err;
    if (!load_ward(ward_path, ward, err)) {
        plat::logf(plat::LOG_ERROR, "%s: %s", ward_path.c_str(), err.c_str());
        return 1;
    }
    const BedConfig* bed = ward.bed(bed_id);
    if (!bed) {
        plat::logf(plat::LOG_ERROR, "bed %d is not in %s", bed_id, ward_path.c_str());
        return 1;
    }
    EyeConfig ec;
    ec.bed = bed_id;
    std::memcpy(ec.zone, bed->zone, sizeof ec.zone);
    // Thresholds live next to the ward file unless given explicitly.
    if (th_path.empty()) {
        const size_t slash = ward_path.rfind('/');
        th_path = (slash == std::string::npos ? std::string(".") : ward_path.substr(0, slash)) + "/thresholds.conf";
    }
    struct stat st;
    if (stat(th_path.c_str(), &st) == 0 && !load_thresholds(th_path, ec.thresholds, err)) {
        plat::logf(plat::LOG_ERROR, "%s: %s", th_path.c_str(), err.c_str());
        return 1;
    }

    PoseEngine engine;
    if (!engine.load(models, threads, err)) {
        plat::logf(plat::LOG_ERROR, "models: %s", err.c_str());
        return 1;
    }

    plat::logf(plat::LOG_INFO, "models warmed up in %.0f ms", engine.warm_up());

    std::unique_ptr<Capture> cap;
    std::string src = bed->source;
    if (src.rfind("unit:", 0) == 0) {
        cap = make_camapi_capture();
        src = src.substr(5);
        if (!cap) {
            plat::logf(plat::LOG_ERROR, "camera units need the QNX build; use source = file:...");
            return 1;
        }
    } else {
        if (src.rfind("file:", 0) == 0) src = src.substr(5);
        loop = loop || bed->loop;
        cap = make_file_capture(loop);
        if (!cap) {
            plat::logf(plat::LOG_ERROR, "this build reads cameras only (BW_EYE_FILE_INPUT=OFF); use source = unit:N");
            return 1;
        }
    }
    if (!cap->open(src, err)) {
        plat::logf(plat::LOG_ERROR, "camera: %s", err.c_str());
        return 1;
    }

    // HAM on QNX 8.0 refuses heartbeat periods under 1 s (ham_attach_self() ->
    // EINVAL for 500 ms, measured on the QEMU target), so: 1 s period, kill after
    // two missed beats (2 s). Before sealing: HAM must still be reachable.
    eyeos::heartbeat_attach(bed_id, 1000);
    if (seal) {
        if (eyeos::seal_storage(err)) plat::logf(plat::LOG_INFO, "sealed (pid %d): no storage writes from here on", static_cast<int>(getpid()));
        else {
            plat::logf(plat::LOG_ERROR, "could not seal storage (%s); refusing to watch", err.c_str());
            return 1;
        }
    }
    if (!plat::set_fifo(prio, err)) plat::logf(plat::LOG_WARN, "%s", err.c_str());

    // HAM wants a beat every 1 s and kills after two missed ones (2 s), so
    // one send (or connect) may take at most 800 ms before we give up on it.
    constexpr int kSendTimeoutMs = 800;
    plat::CallmuxLink link(kSendTimeoutMs);
    EyeHello hello{};
    init_header(hello, MSG_EYE_HELLO);
    hello.bed = static_cast<uint8_t>(bed_id);
    hello.eye_pid = static_cast<uint32_t>(getpid());
    std::strncpy(hello.camera, cap->describe().c_str(), sizeof hello.camera - 1);
    static EyeWelcome welcome;
    uint64_t next_connect = 0;

    EyePipeline pipe(ec, engine);
    const uint64_t t0 = now_ns();
    uint32_t seq = 0;
    plat::logf(plat::LOG_INFO, "bed %d watching %s", bed_id, cap->describe().c_str());
    while (!g_stop) {
        const uint64_t now = now_ns();
        if (!link.connected() && now >= next_connect) {
            if (link.open(err) && link.hello(hello, &welcome)) {
                pipe.welcome(welcome);
                plat::logf(plat::LOG_INFO, "connected to the aggregator%s%s", welcome.armed ? " (bed was armed)" : "",
                           welcome.have_ref ? ", setup view restored" : "");
            } else {
                link.close();
                next_connect = now + 500000000ull;
            }
            eyeos::heartbeat();
        }
        cv::Mat frame;
        uint64_t t_cap = 0;
        BedReport r;
        if (cap->next(frame, t_cap, 500)) {
            plat::trace(plat::TR_FRAME, bed_id, seq, t_cap);
            r = pipe.process(frame, t_cap, (t_cap - t0) / 1e9, seq, cap->repeated());
            cap->release();
            plat::trace(plat::TR_POSE, bed_id, seq, t_cap);
        } else {
            if (!loop && !g_stop && src.find('/') != std::string::npos) {
                plat::logf(plat::LOG_INFO, "end of clip");
                break;
            }
            r = pipe.no_frame(now_ns(), (now_ns() - t0) / 1e9, seq);
        }
        r.eye_pid = static_cast<uint32_t>(getpid());
        r.t_sent_ns = now_ns();
        plat::trace(plat::TR_REPORT_SENT, bed_id, seq, r.t_capture_ns, stage_name(static_cast<Stage>(r.stage)));
        eyeos::heartbeat();
        uint32_t ack = 0;
        if (link.connected()) {
            if (!link.report(r, &ack)) {
                plat::logf(plat::LOG_WARN, "aggregator went away or refused the report");
            } else if (ack & ACK_DISARM) {
                pipe.disarm();
                plat::logf(plat::LOG_INFO, "staff cleared the bed: patient forgotten, re-arms when someone settles");
            }
        }
        static ViewRef ref;
        if (link.connected() && pipe.take_reference(ref)) {
            ref.eye_pid = static_cast<uint32_t>(getpid());
            if (!link.view_ref(ref)) plat::logf(plat::LOG_WARN, "could not hand the view reference over");
        }
        eyeos::heartbeat();
        ++seq;
    }
    return 0;
}
