#pragma once
#include <stdbool.h>
#include <stdint.h>

int simple8b_encode(const uint64_t* restrict src, int srcLen, uint64_t* restrict encoded);
int simple8b_decode32(uint32_t* restrict dst, uint64_t v);