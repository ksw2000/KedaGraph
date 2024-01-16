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
} vector_t;

void vector_init(vector_t* restrict vec, const char* restrict filename, bool inMemory, uint64_t len, uint64_t unit);

// unmap or free vec->data and then free(vec)
void vector_destroy(vector_t* vec);
uint64_t vector_size(vector_t* restrict vec);
void vector_mmap_file_to_mem(vector_t* vec, const char* fn);

// used when inMemory mode
void vector_in_mem_to_mmap(vector_t* vec);
void vector_atomic_add_uint32(vector_t* vec, int index, uint32_t adder);
void vector_atomic_add_float(vector_t* vec, int index, float adder);
void vector_set_uint32(vector_t* vec, uint32_t index, uint32_t setter);
void vector_set_float(vector_t* vec, uint32_t index, float setter);
void vector_atomic_set_uint32(vector_t* vec, uint32_t index, uint32_t setter);
void vector_atomic_set_float(vector_t* vec, uint32_t index, float setterF);
void vector_atomic_set_uint64(vector_t* vec, uint32_t index, uint64_t setter);
uint32_t vector_get_uint32(const vector_t* restrict vec, uint32_t index);
float vector_get_float(const vector_t* restrict vec, uint32_t index);
uint64_t vector_get_uint64(const vector_t* restrict vec, uint32_t index);