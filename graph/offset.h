#pragma once
#include <fcntl.h>
#include <pthread.h>  // mutex_lock

typedef struct offset {
    off_t offset;
    size_t length;
    // for selective scheduling
    int crossAxis;
    int mainAxis;
    int offsetID;
    // used for processing compressed data
    uint64 decodingBaseStartAt;
    uint32 decodingBaseU;
    uint32 decodingBaseV;
    uint64 decodingBaseValidUntil;
} Offset;

typedef struct {
    Offset** list;
    int cap;
    int top;
    int bottom;
    pthread_mutex_t mutex;
} OffsetQueue;

OffsetQueue* NewOffsetQueue() {
    OffsetQueue* q = calloc(1, sizeof(OffsetQueue));
    q->list = calloc(1024, sizeof(Offset*));
    q->cap = 16;
    q->top = 0;
    q->bottom = 0;
    pthread_mutex_init(&(q->mutex), NULL);
    return q;
}

extern inline void offsetQueue_Enqueue(OffsetQueue* __restrict__ q, Offset* off) {
    if (q->top == q->cap) {
        Offset** new = realloc(q->list, sizeof(Offset*) * q->cap << 1);
        assert(new != NULL);
        // memcpy(new, q->list, q->cap * sizeof(Offset*));
        q->list = new;
        q->cap = q->cap << 1;
    }
    q->list[q->top++] = off;
}

Offset* offsetQueue_Dequeue(OffsetQueue* q) {
    if (q->top == 0) return NULL;
    Offset* off = q->list[q->top - 1];
    q->top--;
    return off;
}

extern inline void offsetQueue_StartRead(OffsetQueue* __restrict__ q) {
    q->bottom = 0;
}

extern inline Offset* offsetQueue_AtomicRead(OffsetQueue* __restrict__ q) {
    pthread_mutex_lock(&q->mutex);
    if (q->bottom >= q->top) {
        pthread_mutex_unlock(&q->mutex);
        return NULL;
    }
    Offset* ret = q->list[q->bottom++];
    pthread_mutex_unlock(&q->mutex);
    return ret;
}