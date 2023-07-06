#pragma once
#include <stdio.h>
#include <sys/time.h>

extern inline double time_Now() {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec + (tv.tv_usec / 1e6);
}

extern inline double time_Since(double from) {
    return time_Now() - from;
}

const struct {
    double (*Now)();
    double (*Since)(double from);
} timer = {
    .Now = time_Now,
    .Since = time_Since,
};