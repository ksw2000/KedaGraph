#include "../core/bitmap.h"

#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define test_atomic_set_len 8000000
#define test_atomic_set_threads 8

bool inList(int* list, int list_len, int n) {
    int i = 0;
    for (i = 0; i < list_len; i++) {
        if (list[i] == n) {
            return true;
        }
    }
    return false;
}

void* writeBitmap(void* args);

struct writeBitmapArgs {
    bitmap_t* map;
    int tid;
};

int main() {
    for (int i = 1; i < 1000; i++) {
        bitmap_t bp;
        bitmap_init(&bp, i);
        bitmap_set_all(&bp);
        int bits = bitmap_get_set_bits(&bp);
        assert(bits == i);
        bitmap_destroy(&bp);
    }
    printf("✅ Test bitmap_set_all() success\n");
    printf("✅ Test bitmap_get_set_bits() success\n");

    const uint32_t size = 127;
    bitmap_t bp;
    bitmap_init(&bp, size);
    int set[] = {0, 2, 3, 7, 10, 17, 20, 35, 67, 89, 102, 108};
    int set_len = sizeof(set) / sizeof(set[0]);
    for (int i = 0; i < set_len; i++) {
        bitmap_set(&bp, set[i]);
    }
    for (int i = 0; i < size; i++) {
        assert(!(bitmap_get(&bp, i) ^ inList(set, set_len, i)));
    }

    assert(bitmap_get_set_bits(&bp) == set_len);
    printf("✅ Test bitmap_set() success\n");
    printf("✅ Test bitmap_get() success\n");

    for (int i = 0; i < set_len / 2; i++) {
        bitmap_clear(&bp, set[i]);
    }
    assert(bitmap_get_set_bits(&bp) == set_len - set_len / 2);
    printf("✅ Test bitmap_clear() success\n");

    pthread_t* threads = malloc(sizeof(pthread_t) * test_atomic_set_threads);
    struct writeBitmapArgs* channelList = malloc(sizeof(struct writeBitmapArgs) * test_atomic_set_threads);
    bitmap_t bp2;
    bitmap_init(&bp2, test_atomic_set_len);
    for (int i = 0; i < test_atomic_set_threads; i++) {
        channelList[i].map = &bp2;
        channelList[i].tid = i;
        pthread_create(threads + i, NULL, writeBitmap, channelList + i);
    }
    for (int i = 0; i < test_atomic_set_threads; i++) {
        pthread_join(threads[i], NULL);
    }

    assert(bitmap_get_set_bits(&bp2) == test_atomic_set_len);
    printf("✅ Test bitmap_atomic_set() success\n");

    bitmap_destroy(&bp);
    bitmap_destroy(&bp2);

    free(threads);
    free(channelList);

    return 0;
}

void* writeBitmap(void* _args) {
    struct writeBitmapArgs* args = _args;
    for (int k = 0; test_atomic_set_threads * k + args->tid < test_atomic_set_len; k++) {
        bitmap_atomic_set(args->map, test_atomic_set_threads * k + args->tid);
    }
}