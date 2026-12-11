#pragma once
#include <cstdint>

namespace bw {
// CLOCK_MONOTONIC in nanoseconds. POSIX, identical on QNX and the host.
uint64_t now_ns();
}  // namespace bw
