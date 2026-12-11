#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "clock.hpp"
#include "platform.hpp"

namespace bw::plat {

static std::string g_name = "bedwatch";

void log_init(const char* process) { g_name = process; }

void logf(int severity, const char* fmt, ...) {
    if (severity > LOG_INFO && !getenv("BW_DEBUG")) return;
    const char* tag = severity <= LOG_ERROR ? "error" : severity <= LOG_WARN ? "warn" : "info";
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    fprintf(stderr, "%10.3f %-13s %-5s %s\n", now_ns() / 1e9, g_name.c_str(), tag, msg);
}

bool set_fifo(int priority, std::string& err) {
    sched_param p{};
    p.sched_priority = priority;
    const int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    if (rc != 0) {
        err = std::string("SCHED_FIFO ") + std::to_string(priority) + " refused: " + strerror(rc) +
              " (host run; priorities are enforced on the QNX build)";
        return false;
    }
    return true;
}

}  // namespace bw::plat
