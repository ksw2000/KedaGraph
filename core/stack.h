#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct stack_t {
    void* list;
    size_t len;
    size_t cap;
    size_t unit;
} stack_t;

void stack_init(stack_t* restrict s, size_t initialLength, size_t unit);
void stack_destroy(stack_t* s);
void stack_push(stack_t* s, const void* restrict el);
void stack_pop(stack_t* restrict s, void* restrict el);
void* stack_read(const stack_t* restrict s, int index);
void stack_sort(stack_t* restrict s, __compar_fn_t cmp);
