#include "vector.h"

#include <assert.h>

#include "../type/type.h"

void TestVectorInDiskMode() {
    uint32 list[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    int list_len = sizeof(list) / sizeof(list[0]);
    Vector* vec = NewVector("./test.txt", false, list_len, sizeof(list));
    vector_Open(vec);
#pragma omp parallel for schedule(dynamic) num_threads(10)
    int i, j;
    for (j = 0; j < 1000; j++) {
        for (i = 0; i < list_len; i++) {
            vector_AtomicAddUint32(vec, i, list[i]);
        }
    }
#pragma omp barrier
    for (i = 0; i < list_len; i++) {
        assert(vector_GetUint32(vec, i) == list[i] * 1000);
    }
    vector_Close(vec);
    printf(" - in disk mode:\n");
    printf("✅ Test vector_AtomicAddUint32() success\n");
    printf("✅ Test vector_GetUint64() success\n");
}

void TestVectorInMemoryMode() {
    uint32 list[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    int list_len = sizeof(list) / sizeof(list[0]);
    Vector* vec = NewVector("", true, list_len, sizeof(list));
    vector_Open(vec);
#pragma omp parallel for schedule(dynamic) num_threads(10)
    int i, j;
    for (j = 0; j < 1000; j++) {
        for (i = 0; i < list_len; i++) {
            vector_AtomicAddUint32(vec, i, list[i]);
        }
    }
#pragma omp barrier
    for (i = 0; i < list_len; i++) {
        assert(vector_GetUint32(vec, i) == list[i] * 1000);
    }
    vector_Close(vec);
    printf(" - in memory mode:\n");
    printf("✅ Test vector_AtomicAddUint32() success\n");
    printf("✅ Test vector_GetUint64() success\n");
}

int main() {
    TestVectorInDiskMode();
    TestVectorInMemoryMode();
    return 0;
}