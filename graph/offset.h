#pragma once
#include <fcntl.h>

typedef struct offset {
    off_t offset;
    size_t length;
    // for selective scheduling
    int crossAxis;
    int mainAxis;
    int offsetID;
} Offset;

typedef struct {
    Offset** list;
    int cap;
    int top;
    int bottom;
} OffsetQueue;

OffsetQueue* NewOffsetQueue() {
    OffsetQueue* q = calloc(1, sizeof(OffsetQueue));
    q->list = calloc(1024, sizeof(Offset*));
    q->cap = 1024;
    q->top = 0;
    q->bottom = 0;
    return q;
}

extern inline void offsetQueue_Free(OffsetQueue* q) {
    for (int i = 0; i < q->top; i++) {
        free(q->list[i]);
    }
    free(q->list);
}

extern inline void offsetQueue_Enqueue(OffsetQueue* restrict q, Offset* off) {
    if (q->top == q->cap) {
        q->list = realloc(q->list, sizeof(Offset*) * q->cap << 1);
        assert(q->list);
        q->cap = q->cap << 1;
    }
    q->list[q->top++] = off;
}

// if get is non-null, copy the last element of q to the get
extern inline void offsetQueue_Dequeue(OffsetQueue* restrict q, Offset* get) {
    if (q->top == 0) return;
    Offset* off = q->list[q->top - 1];
    q->top--;
    if (get) {
        memcpy(get, off, sizeof(Offset));
    }
    free(off);
}

extern inline void offsetQueue_StartRead(OffsetQueue* restrict q) {
    q->bottom = 0;
}

extern inline Offset* offsetQueue_Read(OffsetQueue* restrict q) {
    if (q->bottom >= q->top) {
        return NULL;
    }
    Offset* ret = q->list[q->bottom++];
    return ret;
}

extern inline int offsetQueue_Len(const OffsetQueue* restrict q) {
    return q->top;
}