#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

typedef struct circularWaitingQueue {
    uint32_t* list;
    int cap;
    int head;
    int len;
} CircularQueue;

CircularQueue* NewCircularQueue(int initialCap);
void circularQueue_Reset(CircularQueue* restrict q);
void circularQueue_EnQueue(CircularQueue* restrict q, uint32_t el) ;
uint32_t circularQueue_DeQueue(CircularQueue* restrict q);
void circularQueue_DecreaseLen(CircularQueue* restrict q, int newLen);
void circularQueue_Free(CircularQueue* q) ;