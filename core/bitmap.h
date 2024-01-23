#pragma once
#include <stdint.h>

typedef struct bitmap {
    uint64_t* bytes;
    uint32_t bytesLen;
    uint32_t length;
} bitmap_t;

void bitmap_init(bitmap_t* restrict b, uint32_t length);
void bitmap_destroy(bitmap_t* restrict b);
uint64_t bitmap_get(const bitmap_t* restrict b, uint32_t index);
void bitmap_set_all(const bitmap_t* restrict b);
void bitmap_clear_all(const bitmap_t* restrict b);
void bitmap_set(const bitmap_t* restrict b, uint32_t index);
void bitmap_atomic_set(const bitmap_t* restrict b, uint32_t index);
void bitmap_clear(const bitmap_t* restrict b, uint32_t index);
void bitmap_swap(bitmap_t* b1, bitmap_t* b2);
int bitmap_get_set_bits(const bitmap_t* restrict b);
