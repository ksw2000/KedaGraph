#pragma once
#include <stdio.h>
#include <time.h>

extern inline double time_Now() {
    struct timespec tv;
    clock_gettime(CLOCK_REALTIME, &tv);
    return (double)tv.tv_sec + (double)tv.tv_nsec / 1e9;
}

extern inline double time_Since(double from) {
    return time_Now() - from;
}