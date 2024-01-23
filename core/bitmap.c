#include "bitmap.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

extern inline void bitmap_init(bitmap_t* restrict map, uint32_t len) {
    int one = ((len & 63) > 0) ? 1 : 0;
    map->bytesLen = (len >> 6) + one;
    map->bytes = calloc(sizeof(uint64_t), map->bytesLen);
    map->length = len;
    return;
}

extern inline void bitmap_destroy(bitmap_t* restrict b) {
    free(b->bytes);
}

extern inline uint64_t bitmap_get(const bitmap_t* restrict b, uint32_t index) {
    return b->bytes[index >> 6] >> (index & 63) & 1ULL;
}

extern inline void bitmap_set_all(const bitmap_t* restrict b) {
    int i;
    for (i = 0; i < (b->length >> 6); i++) {
        b->bytes[i] = 0xffffffffffffffff;
    }
    if (b->length & 63) {
        uint64_t last = 0;
        for (i = 0; i < (b->length & 63); i++) {
            last = last << 1;
            last = last | 1;
        }
        b->bytes[b->length >> 6] = last;
    }
}

extern inline void bitmap_clear_all(const bitmap_t* restrict b) {
    for (int i = 0; i < b->bytesLen; i++) {
        b->bytes[i] = 0;
    }
}

extern inline void bitmap_set(const bitmap_t* restrict b, uint32_t index) {
    b->bytes[index >> 6] = b->bytes[index >> 6] | ((uint64_t)1 << (index & 63));
}

extern inline void bitmap_atomic_set(const bitmap_t* restrict b, uint32_t index) {
    __atomic_fetch_or_8(b->bytes + (index >> 6), ((uint64_t)1 << (index & 63)), __ATOMIC_RELAXED);
}

extern inline void bitmap_clear(const bitmap_t* restrict b, uint32_t index) {
    b->bytes[index >> 6] = b->bytes[index >> 6] & (~((uint64_t)1 << (index & 63)));
}

extern inline void bitmap_swap(bitmap_t* b1, bitmap_t* b2) {
    bitmap_t tmp;
    tmp = *b1;
    *b1 = *b2;
    *b2 = tmp;
}

extern inline int bitmap_get_set_bits(const bitmap_t* restrict b) {
    int counter = 0;
    int i, j;
    for (i = 0; i < b->bytesLen; i++) {
        uint64_t n = b->bytes[i];
        counter += n & 1;
        for (j = 0; j < 63; j++) {
            n = n >> 1;
            counter += n & 1;
        }
    }
    return counter;
}