#include "stack.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern inline void stack_init(stack_t* restrict s, size_t initialLength, size_t unit) {
    s->list = calloc(initialLength, unit);
    s->cap = initialLength;
    s->len = 0;
    s->unit = unit;
}

extern inline void stack_destroy(stack_t* s) {
    free(s->list);
}

extern inline void stack_push(stack_t* s, const void* restrict el) {
    if (s->len == s->cap) {
        s->cap = s->cap << 1;
        s->list = realloc(s->list, s->unit * s->cap);
        assert(s->list);
    }
    memcpy(s->list + s->len * s->unit, el, s->unit);
    s->len++;
}

// return the value to el, where el should be larger than s->unit
extern inline void stack_pop(stack_t* restrict s, void* restrict el) {
    memcpy(el, s->list + s->len * s->unit, s->unit);
    s->len--;
}

// returns non-null pointer to the element if index < the length of stack
// else returns null pointer
extern inline void* stack_read(const stack_t* restrict s, int index) {
    return index < s->len ? s->list + index * s->unit : NULL;
}

extern inline void stack_sort(stack_t* restrict s, __compar_fn_t cmp) {
    qsort(s->list, s->len, s->unit, cmp);
}

// static inline int sortByPriority_compare(const void* a, const void* b) {
//     const offset_t* s = a;
//     const offset_t* t = b;
//     if (s->priority == t->priority) {
//         return t->offsetID - s->offsetID;
//     }
//     return s->priority - t->priority;
// }
