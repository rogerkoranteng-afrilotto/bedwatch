/* CPU hog for the load tests: N threads that spin until CLOCK_MONOTONIC passes
 * now + secs, then the process exits on its own (with hogs above priority 10
 * nothing else on the target can be relied on to stop it). One process, so
 * one `on -p <prio>r bw-hog <secs> <threads>` starts the whole load; threads
 * inherit the priority.  */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
static double end_s;
static double now_s(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
static void* spin(void* arg) {
    (void)arg;
    volatile unsigned long n = 0;
    while (now_s() < end_s)
        for (int i = 0; i < 100000; ++i) n = n + 1;
    return NULL;
}
int main(int argc, char** argv) {
    const double secs = argc > 1 ? atof(argv[1]) : 10.0;
    int threads = argc > 2 ? atoi(argv[2]) : 4;
    if (threads < 1 || threads > 64) threads = 4;
    end_s = now_s() + secs;
    pthread_t t[64];
    for (int i = 1; i < threads; ++i) pthread_create(&t[i], NULL, spin, NULL);
    spin(NULL);
    for (int i = 1; i < threads; ++i) pthread_join(t[i], NULL);
    return 0;
}
