#pragma once

#include <assert.h>
#include <fcntl.h>  // open()
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <sys/mman.h>  // mmap()
#include <unistd.h>    // write()

#include "../config/config.h"

typedef struct {
    size_t len;
    size_t unit;
    char* filename;
    int fd;
    bool inMemory;
    void* data;
} Vector;

Vector* NewVector(const char* filename, bool inMemory, size_t len, size_t unit) {
    Vector* vec = calloc(1, sizeof(Vector));
    vec->len = len;
    vec->unit = unit;
    vec->filename = calloc(strlen(filename) + 1, sizeof(char));
    strcpy(vec->filename, filename);
    vec->inMemory = inMemory;
    return vec;
}

static void vector_padding0(const Vector* vec) {
    size_t size = vec->len * vec->unit;
    char* buffer = calloc(config.PAGESIZE, sizeof(char));
    for (int i = size / config.PAGESIZE; i >= 0; i--) {
        assert(write(vec->fd, buffer, config.PAGESIZE) == config.PAGESIZE);
    }
    int j = size % config.PAGESIZE;
    if (j > 0) {
        assert(write(vec->fd, buffer, j) == j);
    }
}

extern inline void vector_Open(Vector* vec) {
    if (!vec->inMemory) {
        // -1 is returned if error
        vec->fd = open(vec->filename, /*O_CREAT |*/ O_RDWR /*| O_TRUNC*/, 0644);
        if (vec->fd == -1) {
            perror("open");
            exit(EXIT_FAILURE);
        }
        vector_padding0(vec);
        vec->data = mmap(NULL, vec->len * vec->unit, PROT_READ | PROT_WRITE, MAP_SHARED, vec->fd, 0);
        assert(vec->data != MAP_FAILED);
    } else {
        vec->data = calloc(vec->len, vec->unit);
    }
}

extern inline void vector_Close(Vector* vec) {
    if (!vec->inMemory) {
        // munmap() returns 0 if successful
        assert(munmap(vec->data, vec->len * vec->unit) == 0);
    } else {
        free(vec->data);
    }
    vec->data = NULL;
}

extern inline void vector_AtomicAddUint32(Vector* vec, int index, uint32_t adder) {
    __atomic_fetch_add_4((uint32_t*)vec->data + index, adder, __ATOMIC_SEQ_CST);
}

extern inline void vector_AtomicAddFloat32(Vector* vec, int index, float adder){
    volatile float newV, oldV;
    do{
        oldV = *((float*)vec->data + index);
        newV = oldV + adder;
    }while(!__sync_bool_compare_and_swap_4((float*)vec->data + index, oldV, newV));
}

extern inline void vector_AtomicSetUint32(Vector* vec, uint32_t index, uint32_t setter) {
    while(!__sync_bool_compare_and_swap_4((uint32_t*)vec->data + index, ((uint32_t*)vec->data)[index], setter));
}

extern inline void vector_setUint32(Vector* vec, uint32_t index, uint32_t setter) {
    memcpy(vec->data + index, &setter, 4);
}

extern inline void vector_setFloat32(Vector* vec, uint32_t index, uint64_t setter) {
    memcpy(vec->data + index, &setter, 4);
}

extern inline void vector_AtomicSetFloat32(Vector* vec, uint32_t index, float setterF) {
    uint32_t setter;
    do{
        memcpy(&setter, &setterF, 4);
    }while (__sync_bool_compare_and_swap_4((uint32_t*)vec->data + index, ((uint32_t*)vec->data)[index], setter));
}

extern inline void vector_AtomicSetuint64_t(Vector* vec, uint32_t index, uint64_t setter) {
    while(!__sync_bool_compare_and_swap_8((uint64_t*)vec->data + index, ((uint64_t*)vec->data)[index], setter));
}

extern inline uint32_t vector_GetUint32(const Vector* vec, uint32_t index) {
    // assert(index < vec->len);
    return ((uint32_t*)vec->data)[index];
}

extern inline float vector_GetFloat32(const Vector* vec, uint32_t index){
    return ((float*)vec->data)[index];
}

extern inline uint64_t vector_Getuint64_t(const Vector* vec, uint32_t index) {
    return ((uint64_t*)vec->data)[index];
}