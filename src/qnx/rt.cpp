#include <pthread.h>
#include <sched.h>
#include <string.h>

#include <string>

#include "platform.hpp"

namespace bw::plat {

bool set_fifo(int priority, std::string& err) {
    sched_param p{};
    p.sched_priority = priority;
    const int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    if (rc != EOK) {
        err = std::string("SCHED_FIFO ") + std::to_string(priority) + ": " + strerror(rc);
        return false;
    }
    return true;
}

}  // namespace bw::plat
