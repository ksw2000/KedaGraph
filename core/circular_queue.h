#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

typedef struct circular_queue {
    uint32_t* list;
    int cap;
    int head;
    int len;
} circular_queue_t;

void circular_queue_init(circular_queue_t* restrict q, int initialCap);
void circular_queue_reset(circular_queue_t* restrict q);
void circular_queue_en(circular_queue_t* restrict q, uint32_t el);
uint32_t circular_queue_de(circular_queue_t* restrict q);
void circular_queue_decrease_len(circular_queue_t* restrict q, int newLen);
void circular_queue_destroy(circular_queue_t* q);