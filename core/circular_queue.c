#include "circular_queue.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

extern inline void circular_queue_init(circular_queue_t* restrict q, int initialCap) {
    q->list = calloc(initialCap, sizeof(uint32_t));
    assert(q->list);
    q->cap = initialCap;
    q->head = 0;
    q->len = 0;
}

extern inline void circular_queue_reset(circular_queue_t* restrict q) {
    q->len = 0;
    q->head = 0;
}

extern inline void circular_queue_en(circular_queue_t* restrict q, uint32_t el) {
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

extern inline uint32_t circular_queue_de(circular_queue_t* restrict q) {
    assert(q->len > 0);
    assert(q->list);
    assert(q->head >= 0 && q->head < q->cap);
    uint32_t ret = q->list[q->head];
    q->head = (q->head + 1) & (q->cap - 1);
    q->len--;
    return ret;
}

extern inline void circular_queue_decrease_len(circular_queue_t* restrict q, int newLen) {
    if (newLen < q->len) {
        q->head = (q->head + (q->len - newLen)) & (q->cap - 1);
        q->len = newLen;
    }
}

extern inline void circular_queue_destroy(circular_queue_t* q) {
    free(q->list);
}