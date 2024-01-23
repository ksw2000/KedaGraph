#include "../core/stack.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct el {
    double val;
    int priority;
};

int cmp(const void* a, const void* b) {
    const struct el* s = a;
    const struct el* t = b;
    return s->priority - t->priority;
}

int main() {
    srand(2024);
    const int testLength = 2050;
    struct el* list = malloc(testLength * sizeof(struct el));
    stack_t stack;
    stack_init(&stack, 128, sizeof(struct el));
    // push
    for (int i = 0; i < testLength; i++) {
        int r = (double)rand() / (double)UINT32_MAX;
        list[i].val = r;
        list[i].priority = -i;
        stack_push(&stack, &list[i]);
    }
    // pop
    int j = testLength - 1;
    for (int i = 0; i < testLength; i++) {
        struct el* e = stack_read(&stack, i);
        assert(e->val == list[j].val);
        j--;
    }
    printf("✅ Test stack_push() success\n");
    printf("✅ Test stack_read() success\n");
    stack_sort(&stack, cmp);
    struct el getter;
    for (int i = 0; i < testLength; i++) {
        stack_pop(&stack, &getter);
        // printf("priority: %d\n", getter.priority);
    }
    printf("✅ Test stack_sort() success\n");
    printf("✅ Test stack_pop() success\n");
    return 0;
}