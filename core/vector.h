#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t len;
    uint64_t unit;
    char* filename;
    int fd;
    bool inMemory;
    void* data;
} Vector;

void vector_init(Vector* restrict vec, const char* restrict filename, bool inMemory, uint64_t len, uint64_t unit);

// unmap or free vec->data and then free(vec)
void vector_destroy(Vector* vec);
uint64_t vector_size(Vector* restrict vec);
void vector_mmapFileToMemory(Vector* vec, const char* fn);

// used when inMemory mode
void vector_inMemoryToMMapFile(Vector* vec);
void vector_atomicAddUint32(Vector* vec, int index, uint32_t adder);
void vector_atomicAddFloat32(Vector* vec, int index, float adder);
void vector_setUint32(Vector* vec, uint32_t index, uint32_t setter);
void vector_setFloat32(Vector* vec, uint32_t index, float setter);
void vector_atomicSetUint32(Vector* vec, uint32_t index, uint32_t setter);
void vector_atomicSetFloat32(Vector* vec, uint32_t index, float setterF);
void vector_atomicSetUint64(Vector* vec, uint32_t index, uint64_t setter);
uint32_t vector_getUint32(const Vector* restrict vec, uint32_t index);
float vector_getFloat32(const Vector* restrict vec, uint32_t index);
uint64_t vector_getUint64(const Vector* restrict vec, uint32_t index);