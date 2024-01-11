#include <time.h>
#include "time.h"

extern inline double time_now() {
    struct timespec tv;
    clock_gettime(CLOCK_REALTIME, &tv);
    return (double)tv.tv_sec + (double)tv.tv_nsec / 1e9;
}

extern inline double time_since(double from) {
    return time_now() - from;
}