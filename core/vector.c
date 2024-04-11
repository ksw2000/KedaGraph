#include "vector.h"

#include <assert.h>
#include <fcntl.h>  // open()
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>  // mmap()
#include <unistd.h>    // write()

#include "config.h"

extern inline void vector_init(vector_t* restrict vec, const char* restrict filename, bool inMemory, uint64_t len, uint64_t unit) {
    vec->len = len;
    vec->unit = unit;
    vec->filename = calloc(strlen(filename) + 1, sizeof(char));
    assert(vec->filename);
    strcpy(vec->filename, filename);
    vec->inMemory = inMemory;

    if (!inMemory) {
        // -1 is returned if error
        vec->fd = open(vec->filename, O_CREAT | O_RDWR | O_TRUNC, 0666);
        if (vec->fd == -1) {
            perror("open");
            exit(EXIT_FAILURE);
        }

        size_t size = vec->len * vec->unit;
        char* buffer = calloc(config.PAGESIZE, sizeof(char));
        assert(buffer);
        for (int i = size / config.PAGESIZE; i >= 0; i--) {
            assert(write(vec->fd, buffer, config.PAGESIZE) == config.PAGESIZE);
        }
        int j = size % config.PAGESIZE;
        if (j > 0) {
            assert(write(vec->fd, buffer, j) == j);
        }

        vec->data = mmap(NULL, vec->len * vec->unit, PROT_READ | PROT_WRITE, MAP_SHARED, vec->fd, 0);
        assert(vec->data != MAP_FAILED);
    } else {
        vec->data = calloc(vec->len, vec->unit);
        assert(vec->data);
    }
    return;
}

// unmap or free vec->data and then free(vec)
extern inline void vector_destroy(vector_t* vec) {
    if (!vec->inMemory) {
        // munmap() returns 0 if successful
        assert(munmap(vec->data, vec->len * vec->unit) == 0);
    } else {
        free(vec->data);
    }
    vec->data = NULL;
    if (vec->filename) {
        free(vec->filename);
    }
}

extern inline uint64_t vector_size(vector_t* restrict vec) {
    return vec->len * vec->unit;
}

extern inline void vector_mmap_file_to_mem(vector_t* vec, const char* fn) {
    if (!vec->inMemory) return;
    // vec->filename = fn;
    vec->fd = open(fn, O_RDWR);
    assert(vec->fd != -1);
    uint64_t n = read(vec->fd, vec->data, vec->len * vec->unit);
    assert(n == vec->len * vec->unit);
    close(vec->fd);
}

// used when inMemory mode
extern inline void vector_in_mem_to_mmap(vector_t* vec) {
    if (!vec->inMemory) return;
    vec->fd = open(vec->filename, O_CREAT | O_RDWR, 0666);
    assert(vec->fd != -1);
    uint64_t n = write(vec->fd, vec->data, vec->len * vec->unit);
    assert(n == vec->len * vec->unit);
    close(vec->fd);
}

extern inline void vector_atomic_add_uint32(vector_t* vec, int index, uint32_t adder) {
    __atomic_fetch_add_4((uint32_t*)vec->data + index, adder, __ATOMIC_SEQ_CST);
}

extern inline void vector_atomic_add_float(vector_t* vec, int index, float adder) {
    // It is vital to add `volatile` before `newV`
    volatile union {
        uint32_t u32;
        float f32;
    } newV, oldV;
    do {
        oldV.f32 = ((float*)vec->data)[index];
        newV.f32 = oldV.f32 + adder;
    } while (!__sync_bool_compare_and_swap_4((uint32_t*)vec->data + index, oldV.u32, newV.u32));
}

extern inline void vector_set_uint32(vector_t* vec, uint32_t index, uint32_t setter) {
    memcpy(vec->data + index * vec->unit, &setter, 4);
}

extern inline void vector_set_float(vector_t* vec, uint32_t index, float setter) {
    memcpy(vec->data + index * vec->unit, &setter, 4);
}

extern inline void vector_atomic_set_uint32(vector_t* vec, uint32_t index, uint32_t setter) {
    while (!__sync_bool_compare_and_swap_4((uint32_t*)vec->data + index, ((uint32_t*)vec->data)[index], setter))
        ;
}

extern inline void vector_atomic_set_float(vector_t* vec, uint32_t index, float setterF) {
    union {
        uint32_t u32;
        float f32;
    } setter;
    do {
        setter.f32 = setterF;
    } while (!__sync_bool_compare_and_swap_4((uint32_t*)vec->data + index, ((uint32_t*)vec->data)[index], setter.u32));
}

extern inline void vector_atomic_set_uint64(vector_t* vec, uint32_t index, uint64_t setter) {
    while (!__sync_bool_compare_and_swap_8((uint64_t*)vec->data + index, ((uint64_t*)vec->data)[index], setter))
        ;
}

extern inline uint32_t vector_get_uint32(const vector_t* restrict vec, uint32_t index) {
    return ((uint32_t*)vec->data)[index];
}

extern inline float vector_get_float(const vector_t* restrict vec, uint32_t index) {
    return ((float*)vec->data)[index];
}

extern inline uint64_t vector_get_uint64(const vector_t* restrict vec, uint32_t index) {
    return ((uint64_t*)vec->data)[index];
}