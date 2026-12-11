// Host stand-in for TraceEvent(): one CSV line per event, monotonic clock, so
// tools/call_latency.py can compute the same capture -> relay latencies the
// QNX build gets from tracelogger. Numbers from this file are host numbers.
#include <stdio.h>
#include <unistd.h>

#include <cstdlib>
#include <mutex>
#include <string>

#include "clock.hpp"
#include "ipc_host.hpp"
#include "platform.hpp"

namespace bw::plat {

static FILE* g_trace = nullptr;
static std::mutex g_mu;
static std::string g_proc;

void trace_init(const char* process) {
    g_proc = process;
    if (!std::getenv("BW_TRACE")) return;  // off unless asked for, like tracelogger
    const std::string path = host::rundir() + "/trace-" + process + "-" + std::to_string(getpid()) + ".csv";
    g_trace = fopen(path.c_str(), "w");
    if (g_trace) setvbuf(g_trace, nullptr, _IOLBF, 0);
}

void trace(int id, int bed, uint32_t seq, uint64_t t_capture_ns, const char* text) {
    if (!g_trace) return;
    const uint64_t t = now_ns();
    std::lock_guard<std::mutex> lk(g_mu);
    fprintf(g_trace, "%llu,%d,%s,%d,%u,%llu,%s\n", static_cast<unsigned long long>(t), id, g_proc.c_str(),
            bed, seq, static_cast<unsigned long long>(t_capture_ns), text);
}

}  // namespace bw::plat
