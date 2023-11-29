#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct bitmap {
    uint64_t* bytes;
    uint32_t bytesLen;
    uint32_t length;
} Bitmap;

extern Bitmap* NewBitmap(uint32_t length) {
    int one = 0;
    if ((length & 63) > 0) {
        one = 1;
    }
    Bitmap* map = malloc(sizeof(Bitmap));
    map->bytesLen = (length >> 6) + one;
    map->bytes = calloc(sizeof(uint64_t), map->bytesLen);
    map->length = length;
    return map;
}

extern Bitmap* bitmap_Free(Bitmap* restrict b){
    free(b->bytes);
}

extern inline uint64_t bitmap_Get(const Bitmap* restrict b, uint32_t index) {
    return b->bytes[index >> 6] >> (index & 63) & 1ULL;
}

extern inline void bitmap_SetAll(const Bitmap* restrict b) {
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

extern inline void bitmap_ClearAll(const Bitmap* restrict b) {
    for (int i = 0; i < b->bytesLen; i++) {
        b->bytes[i] = 0;
    }
}

extern inline void bitmap_Set(const Bitmap* restrict b, uint32_t index) {
    b->bytes[index >> 6] = b->bytes[index >> 6] | ((uint64_t)1 << (index & 63));
}

extern inline void bitmap_Clear(const Bitmap* restrict b, uint32_t index) {
    b->bytes[index >> 6] = b->bytes[index >> 6] & (~((uint64_t)1 << (index & 63)));
}

extern inline int bitmap_GetSetBits(const Bitmap* restrict b) {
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