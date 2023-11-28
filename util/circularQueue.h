#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct circularWaitingQueue {
    uint32_t* list;
    int cap;
    int head;
    int len;
} CircularQueue;

extern inline CircularQueue* NewCircularQueue(int initialCap) {
    CircularQueue* q = calloc(1, sizeof(CircularQueue));
    assert(q);
    q->list = calloc(initialCap, sizeof(uint32_t));
    assert(q->list);
    q->cap = initialCap;
    q->head = 0;
    q->len = 0;
    return q;
}

extern inline void circularQueue_Reset(CircularQueue* restrict q) {
    q->len = 0;
    q->head = 0;
}

extern inline void circularQueue_EnQueue(CircularQueue* restrict q, uint32_t el) {
    if (q->len == q->cap) {
        uint32_t* newList = calloc(q->cap << 1, sizeof(uint32_t));
        assert(newList);
        for (int i = 0; i < q->len; i++) {
            newList[i] = q->list[(q->head + i) & (q->cap - 1)];
        }
        free(q->list);
        q->list = newList;
        q->head = 0;
        q->cap = q->cap << 1;
    }
    q->list[(q->head + q->len) & (q->cap - 1)] = el;
    q->len++;
}

extern inline uint32_t circularQueue_DeQueue(CircularQueue* restrict q) {
    assert(q->len > 0);
    assert(q->list);
    assert(q->head >= 0 && q->head < q->cap);
    uint32_t ret = q->list[q->head];
    q->head = (q->head + 1) & (q->cap - 1);
    q->len--;
    return ret;
}

extern inline void circularQueue_DecreaseLen(CircularQueue* restrict q, int newLen) {
    if (newLen < q->len) {
        q->head = (q->head + (q->len - newLen)) & (q->cap - 1);
        q->len = newLen;
    }
}

extern inline void circularQueue_Free(CircularQueue* q) {
    free(q->list);
}