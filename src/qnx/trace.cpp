// QNX tracing and logging: TraceEvent() user string events land in the
// tracelogger .kev file next to the kernel's own scheduling events, so the
// System Profiler (or traceprinter + tools/call_latency.py) shows a report's
// whole path, eye -> aggregator -> resource manager, against CPU load.
#include <stdarg.h>
#include <stdio.h>
#include <sys/neutrino.h>
#include <sys/slog2.h>
#include <sys/trace.h>

#include <string>

#include "platform.hpp"

namespace bw::plat {

static std::string g_proc;
static slog2_buffer_t g_buf;
static bool g_slog = false;

void trace_init(const char* process) { g_proc = process; }

void trace(int id, int bed, uint32_t seq, uint64_t t_capture_ns, const char* text) {
    char s[96];
    // bed, seq and capture time in the string: the user event record has no pid.
    snprintf(s, sizeof s, "%s b=%d s=%u c=%llu %s", g_proc.c_str(), bed, seq,
             static_cast<unsigned long long>(t_capture_ns), text ? text : "");
    TraceEvent(_NTO_TRACE_INSERTUSRSTREVENT, id, s);
}

void log_init(const char* process) {
    g_proc = process;
    slog2_buffer_set_config_t cfg{};
    cfg.buffer_set_name = process;
    cfg.num_buffers = 1;
    cfg.verbosity_level = SLOG2_INFO;
    cfg.buffer_config[0].buffer_name = "bedwatch";
    cfg.buffer_config[0].num_pages = 4;
    g_slog = slog2_register(&cfg, &g_buf, 0) == 0;
    if (g_slog) slog2_set_default_buffer(g_buf);
}

void logf(int severity, const char* fmt, ...) {
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    const uint8_t sev = severity <= LOG_ERROR ? SLOG2_ERROR
                        : severity <= LOG_WARN ? SLOG2_WARNING
                        : severity <= LOG_INFO ? SLOG2_INFO
                                               : SLOG2_DEBUG1;
    if (g_slog) {
        slog2c(nullptr, 0, sev, msg);  // shared memory: no message, no disk
    } else {
        // Only without slog2. stderr is often a file on disk (SLM <SLM:stderr>),
        // and a write there can wait on filesystem threads at low priority: on
        // the QEMU target, with uid-1000 FIFO-63 spinners running, one logf()
        // held the aggregator (FIFO 70) for 7 s and delayed a bed's deadline.
        fprintf(stderr, "%s: %s\n", g_proc.c_str(), msg);
    }
}

}  // namespace bw::plat
