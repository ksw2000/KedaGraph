#pragma once
#include<stdio.h>
#include<stdlib.h>
#include "../type/type.h"

typedef struct bitmap{
    uint64* bytes;
    uint32 bytesLen;
    uint32 length;
} Bitmap;

Bitmap* NewBitmap(uint32 length){
    int one = 0;
    if ((length & 63) > 0){
        one = 1;
    }
    Bitmap* map = malloc(sizeof(Bitmap));
    map->bytesLen = (length >> 6) + one;
    map->bytes = calloc(sizeof(uint64), map->bytesLen);
    map->length = length;
    return map;
}

extern inline bool bitmap_Get(const Bitmap* b, uint32 index) {
    // return (b.bytes[index>>6] >> (index & 63) & 1) == 1
    return (b->bytes[index>>6] >> (index & 63)) & ((uint64)1) == 1 ? true : false;
}

extern inline void bitmap_SetAll(const Bitmap* b){
    int i;
    for(i = 0; i < (b->length >> 6); i++){
        b->bytes[i] = 0xffffffffffffffff;
    }
    if(b->length & 63){
        uint64 last = 0;
        for(i = 0; i < (b->length & 63); i++){
            last = last << 1;
            last = last | 1;
        }
        b->bytes[b->length >> 6] = last;
    }
}

extern inline void bitmap_ClearAll(const Bitmap* b){
    for(int i = 0; i < b->bytesLen; i++){
        b->bytes[i] = 0;
    }
}

extern inline void bitmap_Set(const Bitmap* b, uint32 index){
    b->bytes[index >> 6] = b->bytes[index >> 6] | ((uint64)1 << (index & 63));
}

extern inline void bitmap_Clear(const Bitmap* b, uint32 index){
    b->bytes[index >> 6] = b->bytes[index>>6] & (~((uint64)1 << (index & 63)));
}

extern inline int bitmap_GetSetBits(const Bitmap* b){
    int counter = 0;
    int i, j;
    for(i = 0; i < b->bytesLen; i++){
        uint64 n = b->bytes[i];
        counter += n & 1;
        for(j = 0; j < 63; j++){
            n = n >> 1;
            counter += n & 1;
        }
    }
    return counter;
}

