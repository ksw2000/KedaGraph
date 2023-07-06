#pragma once

#include <assert.h>
#include <fcntl.h>  // open()
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>  // read() write() pread()

#include "../bitmap/bitmap.h"
#include "../config/config.h"
#include "../vector/vector.h"
#include "../type/type.h"
#include "offset.h"

typedef struct {
    uint32 U;
    uint32 V;
} Edge;

typedef struct {
    uint32 Vertices;
    uint32 Partitions;
    uint64 Edges;
    char* dataDirectory;
    OffsetQueue* offsets;
} Graph;

typedef enum {
    SourceOrient,
    DestinationOrient,
    SourceOrientTurnBack,
    DestinationOrientTurnBack,
    CompressedSourceOrient
} Orient;

Graph* NewGraph(const char* dir) {
    int edgeType;
    uint32 vertices, partitions;
    uint64 edges;
    char* meta = calloc(strlen(dir) + 10, sizeof(char));
    strcpy(meta, dir);
    strcat(meta, "meta");
    // read metadata from dir/meta
    FILE* f = fopen(meta, "r");
    if (f == NULL) {
        perror("fopen");
        exit(EXIT_FAILURE);
    }
    int n = fscanf(f, "%d %u %llu %u", &edgeType, &vertices, &edges, &partitions);
    assert(n == 4);
    fclose(f);

    Graph* g = calloc(1, sizeof(Graph));
    g->dataDirectory = calloc(strlen(dir) + 1, sizeof(char));
    strcpy(g->dataDirectory, dir);
    g->Vertices = vertices;
    g->Edges = edges;
    g->Partitions = partitions;
    return g;
}

static uint32 getPartitionID(uint32 vertices, uint32 partitions, uint32 vertexID) {
    uint32 partitionSize = vertices / partitions;
    if (vertices % partitions == 0) {
        return vertexID / partitionSize;
    }
    partitionSize = vertices / partitions + 1;
    uint32 splitPoint = vertices % partitions * partitionSize;
    if (vertexID < splitPoint) {
        return vertexID / partitionSize;
    }
    return (vertexID - splitPoint) / (partitionSize - 1) + (vertices % partitions);
}

extern inline uint32 graph_GetPartitionID(const Graph* g, uint32 vertexID) {
    return getPartitionID(g->Vertices, g->Partitions, vertexID);
}

static void getPartitionRange(const Graph* g, uint32 partitionID, uint32* begin, uint32* end) {
    uint32 splitPartition = g->Vertices % g->Partitions;
    uint32 partitionSize = g->Vertices / g->Partitions + 1;
    if (partitionID < splitPartition) {
        *begin = partitionID * partitionSize;
        *end = (partitionID + 1) * partitionSize;
        return;
    }
    uint32 splitPoint = splitPartition * partitionSize;
    *begin = splitPoint + (partitionID - splitPartition) * (partitionSize - 1);
    *end = splitPoint + (partitionID - splitPartition + 1) * (partitionSize - 1);
}

static OffsetQueue* graph_getOffset(const Graph* g, Orient orientation) {
    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "column_offset");
            break;
        case SourceOrient:
            strcat(input, "row_offset");
            break;
        case DestinationOrientTurnBack:
            strcat(input, "columnR_offset");
            break;
        default:
            fprintf(stderr, "TODO");
            exit(EXIT_FAILURE);
    }

    // read offset file
    int fd = open(input, O_RDONLY);
    assert(fd != -1);

    size_t offsetLen = g->Partitions * g->Partitions + 1;
    int64* offsets = calloc(offsetLen, sizeof(int64));
    int n = read(fd, offsets, offsetLen * sizeof(int64));
    assert(n == offsetLen * sizeof(int64));
    close(fd);

    // initialize queue
    OffsetQueue* queue = NewOffsetQueue();

    // generate offset
    int64 offset = 0;
    int k = 0;
    for (int i = 0; i < g->Partitions; i++) {
        for (int j = 0; j < g->Partitions; j++) {
            int64 beginOffset = offsets[i * g->Partitions + j];
            if (beginOffset - offset >= config.PAGESIZE) {
                offset = beginOffset / config.PAGESIZE * config.PAGESIZE;
            }
            int64 endOffset = offsets[i * g->Partitions + j + 1];
            if (endOffset <= offset) {
                continue;
            }
            while (endOffset - offset >= config.IOSIZE) {
                Offset* off = calloc(1, sizeof(Offset));
                off->offset = offset;
                off->length = config.IOSIZE;
                off->mainAxis = i;
                off->crossAxis = j;
                off->offsetID = k;
                // printf("s1 %d %d %ld %ld\n", i, j, off->offset, off->length);
                offsetQueue_Enqueue(queue, off);
                offset += config.IOSIZE;
                k++;
            }
            if (endOffset > offset) {
                Offset* off = calloc(1, sizeof(Offset));
                off->offset = offset;
                off->length = (endOffset - offset + config.PAGESIZE - 1) / config.PAGESIZE * config.PAGESIZE;
                off->mainAxis = i;
                off->crossAxis = j;
                off->offsetID = k;
                // printf("s2 %d %d %ld %ld\n", i, j, off->offset, off->length);
                offsetQueue_Enqueue(queue, off);
                offset += (endOffset - offset + config.PAGESIZE - 1) / config.PAGESIZE * config.PAGESIZE;
                k++;
            }
        }
    }
    return queue;
}

void graph_PreProcessForEachUnweightedEdge(Graph* g, Orient orientation) {
    g->offsets = graph_getOffset(g, orientation);
    return;
}

void graph_ForEachUnweightedEdge(const Graph* g, const Orient orientation, const void* channel,
                                 bool (*scheduler)(const Offset* off, const void* channel),
                                 void (*fe)(const Edge* e, const void* channel)) {
    char* input = calloc(strlen(g->dataDirectory) + 16, sizeof(char));
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "column");
            break;
        case SourceOrient:
            strcat(input, "row");
            break;
        case DestinationOrientTurnBack:
            strcat(input, "columnR");
            break;
        default:
            fprintf(stderr, "TODO");
            exit(EXIT_FAILURE);
    }
    // read edges
    int fd = open(input, O_RDONLY);
    if (fd == -1) {
        perror("open");
        exit(EXIT_FAILURE);
    }
    offsetQueue_StartRead(g->offsets);
#pragma omp parallel for schedule(dynamic) num_threads(8)
    Edge* buffer = calloc(sizeof(Edge), config.IOSIZE);
    for (Offset* off = offsetQueue_AtomicRead(g->offsets); off; off = offsetQueue_AtomicRead(g->offsets)) {
        if (!scheduler(off, channel)) continue;
        int n = pread(fd, buffer, off->length, off->offset);
        assert(n > 0);
        n = n >> 3;
        for (int i = 0; i < n; i++) {
            fe(buffer + i, channel);
        }
    }
    free(buffer);
#pragma omp barrier
    close(fd);
}