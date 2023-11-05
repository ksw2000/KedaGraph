#include "vector.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

void TestVectorInDiskMode() {
    uint32_t list[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    int list_len = sizeof(list) / sizeof(list[0]);
    Vector* vec = NewVector("./test.txt", false, list_len, sizeof(list));
#pragma omp parallel for schedule(dynamic) num_threads(10)
    for (int j = 0; j < 100000; j++) {
        for (int i = 0; i < list_len; i++) {
            vector_AtomicAddUint32(vec, i, list[i]);
        }
    }
#pragma omp barrier
    for (int i = 0; i < list_len; i++) {
        assert(vector_GetUint32(vec, i) == list[i] * 100000);
    }
    vector_Close(vec);
    printf(" - in disk mode:\n");
    printf("✅ Test vector_AtomicAddUint32() success\n");
    printf("✅ Test vector_GetUint64() success\n");
}

void TestVectorInMemoryMode() {
    uint32_t list[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    int list_len = sizeof(list) / sizeof(list[0]);
    Vector* vec = NewVector("", true, list_len, sizeof(list));
#pragma omp parallel for schedule(dynamic) num_threads(10)
    for (int j = 0; j < 100000; j++) {
        for (int i = 0; i < list_len; i++) {
            vector_AtomicAddUint32(vec, i, list[i]);
        }
    }
#pragma omp barrier
    for (int i = 0; i < list_len; i++) {
        assert(vector_GetUint32(vec, i) == list[i] * 100000);
    }
    vector_Close(vec);
    printf(" - in memory mode:\n");
    printf("✅ Test vector_AtomicAddUint32() success\n");
    printf("✅ Test vector_GetUint64() success\n");
}

void TestInMemoryToMMapFileAndMMapFileToMemory() {
    Vector* vec = NewVector("memToMemory", true, 1024, sizeof(uint32_t));
    for (uint32_t i = 0; i < 1024; i++) {
        vector_SetUint32(vec, i, i * 9999);
    }
    vector_InMemoryToMMapFile(vec);

    Vector* vec2 = NewVector("", true, 1024, sizeof(uint32_t));
    vector_MMapFileToMemory(vec, "memToMemory");
    for (uint32_t i = 0; i < 1024; i++) {
        assert(i * 9999 == vector_GetUint32(vec, i));
    }
    printf(" - in memory mode:\n");
    printf("✅ Test vector_InMemoryToMMapFile() success\n");
    printf("✅ Test vector_MMapFileToMemory() success\n");
}

// gcc vector_test.c -fopenmp -o vector_test
int main() {
    TestVectorInDiskMode();
    TestVectorInMemoryMode();
    TestInMemoryToMMapFileAndMMapFileToMemory();
    return 0;
}