#include "../core/vector.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

void TestVectorInDiskMode() {
    uint32_t list[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    int list_len = sizeof(list) / sizeof(list[0]);
    const char* vecFilename = "test.vector4";
    vector_t vec;
    vector_init(&vec, vecFilename, false, list_len, sizeof(uint32_t));
#pragma omp parallel for schedule(dynamic) num_threads(10)
    for (int j = 0; j < 100000; j++) {
        for (int i = 0; i < list_len; i++) {
            vector_atomic_add_uint32(&vec, i, list[i]);
        }
    }
#pragma omp barrier
    for (int i = 0; i < list_len; i++) {
        assert(vector_get_uint32(&vec, i) == list[i] * 100000);
    }
    vector_destroy(&vec);
    printf(" - in disk mode:\n");
    printf("✅ Test vector_atomic_add_uint32() success\n");
    printf("✅ Test vector_get_uint32() success\n");
    remove(vecFilename);
}

void TestVectorInMemoryMode() {
    uint32_t list[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    int list_len = sizeof(list) / sizeof(list[0]);
    vector_t vec;
    vector_init(&vec, "", true, list_len, sizeof(list));
#pragma omp parallel for schedule(dynamic) num_threads(10)
    for (int j = 0; j < 100000; j++) {
        for (int i = 0; i < list_len; i++) {
            vector_atomic_add_uint32(&vec, i, list[i]);
        }
    }
#pragma omp barrier
    for (int i = 0; i < list_len; i++) {
        assert(vector_get_uint32(&vec, i) == list[i] * 100000);
    }
    vector_destroy(&vec);
    printf(" - in memory mode:\n");
    printf("✅ Test vector_atomic_add_uint32() success\n");
    printf("✅ Test vector_get_uint32() success\n");
}

void TestInMemoryToMMapFileAndMMapFileToMemory() {
    const char* vecFilename = "memToMemory.vector4";
    vector_t vec;
    vector_init(&vec, vecFilename, true, 1024, sizeof(uint32_t));
    for (uint32_t i = 0; i < 1024; i++) {
        vector_set_uint32(&vec, i, i * 9999);
    }
    vector_in_mem_to_mmap(&vec);

    vector_t vec2;
    vector_init(&vec2, "", true, 1024, sizeof(uint32_t));
    vector_mmap_file_to_mem(&vec, vecFilename);
    for (uint32_t i = 0; i < 1024; i++) {
        assert(i * 9999 == vector_get_uint32(&vec, i));
    }
    printf(" - in memory mode:\n");
    printf("✅ Test vector_in_mem_to_mmap() success\n");
    printf("✅ Test vector_mmap_file_to_mem() success\n");

    vector_destroy(&vec);
    vector_destroy(&vec2);
    remove(vecFilename);
}

// compile this file with flag `-fopenmp`
int main() {
    TestVectorInDiskMode();
    TestVectorInMemoryMode();
    TestInMemoryToMMapFileAndMMapFileToMemory();
    return 0;
}