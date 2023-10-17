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

extern inline void offsetQueue_Free(OffsetQueue* q){
    for(int i = 0; i < q->top; i++){
        free(q->list[i]);
    }
    free(q->list);
    free(q);
}

extern inline void offsetQueue_Enqueue(OffsetQueue* restrict q, Offset* off) {
    if (q->top == q->cap) {
        Offset** new = realloc(q->list, sizeof(Offset*) * q->cap << 1);
        assert(new != NULL);
        // memcpy(new, q->list, q->cap * sizeof(Offset*));
        q->list = new;
        q->cap = q->cap << 1;
    }
    q->list[q->top++] = off;
}

extern inline Offset* offsetQueue_Dequeue(OffsetQueue* restrict q) {
    if (q->top == 0) return NULL;
    Offset* off = q->list[q->top - 1];
    q->top--;
    return off;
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

extern inline int offsetQueue_Len(const OffsetQueue* restrict q){
    return q->top;
}