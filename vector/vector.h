#pragma once

#include <assert.h>
#include <fcntl.h>  // open()
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>  // mmap()
#include <unistd.h>    // write()

#include "../config/config.h"
#include "../type/type.h"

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

extern inline void vector_AtomicAddUint32(Vector* vec, int index, uint32 adder) {
    __atomic_fetch_add_4((uint32*)vec->data + index, adder, __ATOMIC_SEQ_CST);
}

extern inline void vector_AtomicSetUint32(Vector* vec, int index, uint32 setter) {
    __sync_bool_compare_and_swap_4((uint32*)vec->data + index, ((uint32*)vec->data)[index], setter);
}

extern inline void vector_AtomicSetUint64(Vector* vec, int index, uint64 setter) {
    __sync_bool_compare_and_swap_8((uint64*)vec->data + index, ((uint64*)vec->data)[index], setter);
}

extern inline uint32 vector_GetUint32(const Vector* vec, uint32 index) {
    // assert(index < vec->len);
    return ((uint32*)vec->data)[index];
}

extern inline uint64 vector_GetUint64(const Vector* vec, uint32 index) {
    return ((uint64*)vec->data)[index];
}