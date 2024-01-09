#pragma once
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>

typedef struct offsetV {
    uint64_t offset;            // to read the corresponding edge file
    uint64_t edgeWeightOffset;  // to read the corresponding weight file
    size_t length;
    uint32_t startVertexID;
    uint32_t endVertexID;
    uint32_t numOfPacked;
    int offsetID;
} OffsetV;

typedef struct {
    OffsetV** list;
    int cap;
    int top;
    int bottom;
} OffsetVQueue;

void offsetVQueue_Init(OffsetVQueue* restrict q) {
    q->list = calloc(1024, sizeof(OffsetV*));
    q->cap = 1024;
    q->top = 0;
    q->bottom = 0;
}

extern inline void offsetVQueue_Free(OffsetVQueue* q) {
    for (int i = 0; i < q->top; i++) {
        free(q->list[i]);
    }
    free(q->list);
}

extern inline void offsetVQueue_Enqueue(OffsetVQueue* restrict q, OffsetV* off) {
    if (q->top == q->cap) {
        q->list = realloc(q->list, sizeof(OffsetV*) * q->cap << 1);
        assert(q->list);
        q->cap = q->cap << 1;
    }
    q->list[q->top++] = off;
}

// if get is non-null, copy the last element of q to the get
// extern inline void offsetVQueue_Dequeue(OffsetVQueue* restrict q, OffsetV* get) {
//     if (q->top == 0) return;
//     OffsetV* off = q->list[q->top - 1];
//     q->top--;
//     if (get) {
//         memcpy(get, off, sizeof(Offset));
//     }
//     free(off);
// }

extern inline void offsetVQueue_StartRead(OffsetVQueue* restrict q) {
    q->bottom = 0;
}

extern inline OffsetV* offsetVQueue_Read(OffsetVQueue* restrict q) {
    if (q->bottom >= q->top) {
        return NULL;
    }
    OffsetV* ret = q->list[q->bottom++];
    return ret;
}

extern inline int offsetVQueue_Len(const OffsetVQueue* restrict q) {
    return q->top;
}

extern inline int offsetVQueue_GetVertexIDInWhichOffsetID(const OffsetVQueue* restrict q, uint32_t v) {
    for (int i = 1; i < q->top; i++) {
        if (q->list[i]->startVertexID > v) {
            return i - 1;
        }
    }
    return q->top - 1;
}