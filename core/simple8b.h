#pragma once
#include <stdbool.h>
#include <stdint.h>

// uint64_t pack240(const uint64_t* restrict src);
// uint64_t pack120(const uint64_t* restrict src);
// uint64_t pack60(const uint64_t* restrict src);
// uint64_t pack30(const uint64_t* restrict src);
// uint64_t pack20(const uint64_t* restrict src);
// uint64_t pack15(const uint64_t* restrict src);
// uint64_t pack12(const uint64_t* restrict src);
// uint64_t pack10(const uint64_t* restrict src);
// uint64_t pack8(const uint64_t* restrict src);
// uint64_t pack7(const uint64_t* restrict src);
// uint64_t pack6(const uint64_t* restrict src);
// uint64_t pack5(const uint64_t* restrict src);
// uint64_t pack4(const uint64_t* restrict src);
// uint64_t pack3(const uint64_t* restrict src);
// uint64_t pack2(const uint64_t* restrict src);
// uint64_t pack1(const uint64_t* restrict src);

// void unpack240(uint64_t v, uint32_t* restrict dst);
// void unpack120(uint64_t v, uint32_t* restrict dst);
// void unpack60(uint64_t v, uint32_t* restrict dst);
// void unpack30(uint64_t v, uint32_t* restrict dst);
// void unpack20(uint64_t v, uint32_t* restrict dst);
// void unpack15(uint64_t v, uint32_t* restrict dst);
// void unpack12(uint64_t v, uint32_t* restrict dst);
// void unpack10(uint64_t v, uint32_t* restrict dst);
// void unpack8(uint64_t v, uint32_t* restrict dst);
// void unpack7(uint64_t v, uint32_t* restrict dst);
// void unpack6(uint64_t v, uint32_t* restrict dst);
// void unpack5(uint64_t v, uint32_t* restrict dst);
// void unpack4(uint64_t v, uint32_t* restrict dst);
// void unpack3(uint64_t v, uint32_t* restrict dst);
// void unpack2(uint64_t v, uint32_t* restrict dst);
// void unpack1(uint64_t v, uint32_t* restrict dst);

int simple8b_encode(const uint64_t* restrict src, int srcLen, uint64_t* restrict encoded);
int simple8b_decode32(uint32_t* restrict dst, uint64_t v);