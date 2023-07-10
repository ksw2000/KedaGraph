#pragma once
#include <assert.h>
#include <fcntl.h>  // open() posix_fadvise()
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>  // read() write() pread()

#include "../bitmap/bitmap.h"
#include "../config/config.h"
#include "../type/type.h"
#include "../vector/vector.h"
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
    // used for reading edges
    int fd;
    uint32 threads;
    void* bufferInHeap;
    pthread_t* threadList;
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

    // open meta file
    char* meta = calloc(strlen(dir) + 10, sizeof(char));
    strcpy(meta, dir);
    strcat(meta, "meta");
    // read metadata from dir/meta
    FILE* f = fopen(meta, "r");
    if (f == NULL) {
        perror("fopen");
        exit(EXIT_FAILURE);
    }
    free(meta);

    // read meta file
    int n = fscanf(f, "%d %u %llu %u", &edgeType, &vertices, &edges, &partitions);
    assert(n == 4);
    fclose(f);

    // generate instance
    Graph* g = calloc(1, sizeof(Graph));
    g->dataDirectory = calloc(strlen(dir) + 1, sizeof(char));
    strcpy(g->dataDirectory, dir);
    g->Vertices = vertices;
    g->Edges = edges;
    g->Partitions = partitions;
    return g;
}

static inline uint32 getPartitionID(uint32 vertices, uint32 partitions, uint32 vertexID) {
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

// static void getPartitionRange(const Graph* g, uint32 partitionID, uint32* begin, uint32* end) {
//     uint32 splitPartition = g->Vertices % g->Partitions;
//     uint32 partitionSize = g->Vertices / g->Partitions + 1;
//     if (partitionID < splitPartition) {
//         *begin = partitionID * partitionSize;
//         *end = (partitionID + 1) * partitionSize;
//         return;
//     }
//     uint32 splitPoint = splitPartition * partitionSize;
//     *begin = splitPoint + (partitionID - splitPartition) * (partitionSize - 1);
//     *end = splitPoint + (partitionID - splitPartition + 1) * (partitionSize - 1);
// }

static inline OffsetQueue* getOffset(const Graph* g, Orient orientation) {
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
    free(input);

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

extern inline void graph_PreProcessForEachGrid(Graph* g, Orient orientation, uint32 threads) {
    g->offsets = getOffset(g, orientation);
    g->threads = threads;
    g->threadList = calloc(threads, sizeof(pthread_t));
    g->bufferInHeap = calloc(sizeof(Edge), config.IOSIZE * threads);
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
    g->fd = open(input, O_RDONLY);
    // posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);
    if (g->fd == -1) {
        perror("open");
        exit(EXIT_FAILURE);
    }
    free(input);
    return;
}

void* forEachGrid(void* args);
typedef struct {
    int tid;
    const Graph* graph;
    const void* channel;
    bool (*scheduler)(const Offset* off, const void* channel);
    void (*fg)(const Offset* off, const Edge* edgeList, int edgeListLen, const void* channel);
    // void (*fe)(const Edge* e, bool* shouldRepeat, const void* channel);
    // void (*intraPartition)(const Edge* e, bool* shouldRepeat, const void* channel);
} GridArgs;

extern inline void graph_ForEachGrid(const Graph* g, const Orient orientation, const void* channel,
                                     bool scheduler(const Offset* off, const void* channel),
                                     void fg(const Offset* off, const Edge* edgeList, int edgeListLen, const void* channel)
                                     //    void fe(const Edge* e, bool* shouldRepeat, const void* channel),
                                     //    void intraPartition(const Edge* e, bool* shouldRepeat, const void* channel)
) {
    offsetQueue_StartRead(g->offsets);
    for (int i = 0; i < g->threads; i++) {
        GridArgs* _channel = calloc(1, sizeof(GridArgs));
        _channel->tid = i;
        _channel->graph = g;
        _channel->channel = channel;
        _channel->scheduler = scheduler;
        _channel->fg = fg;
        // _channel->fe = fe;
        // _channel->intraPartition = intraPartition;
        pthread_create(g->threadList + i, NULL, forEachGrid, _channel);
    }
    for (int i = 0; i < g->threads; i++) {
        pthread_join(g->threadList[i], NULL);
    }
}

void* forEachGrid(void* _channel) {
    GridArgs* args = _channel;
    const Graph* g = args->graph;

    Edge* buffer = (g->bufferInHeap);
    buffer += config.IOSIZE * args->tid;
    for (Offset* off = offsetQueue_AtomicRead(g->offsets); off; off = offsetQueue_AtomicRead(g->offsets)) {
        if (!args->scheduler(off, args->channel)) continue;
        int n = pread(g->fd, buffer, off->length, off->offset);
        assert(n > 0);
        n = n >> 3;
        args->fg(off, buffer, n, args->channel);
    }
    return NULL;
}

extern inline void graph_PostProcessForEachUnweightedEdge(Graph* g) {
    free(g->bufferInHeap);
    free(g->threadList);
    close(g->fd);
}