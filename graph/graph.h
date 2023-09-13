#pragma once
#include <assert.h>
#include <fcntl.h>  // open() posix_fadvise()
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>  // read() write() pread()

#include "../bitmap/bitmap.h"
#include "../config/config.h"
#include "../simple8b/decoding32.h"
#include "../util/util.h"
#include "../vector/vector.h"
#include "offset.h"

typedef struct {
    uint32_t U;
    uint32_t V;
} Edge;

typedef enum {
    Compress_None,
    Compress_VarLen,
    Compress_VarLen2,
    Compress_VarLen3,
    Compress_Simple8b,
    Compress_Simple8b2,
} CompressScheme;

typedef struct {
    uint32_t Vertices;
    uint32_t Partitions;
    uint64_t Edges;
    char* dataDirectory;
    OffsetQueue* offsets;
    CompressScheme compressScheme;
    // used for reading edges
    int fd;
    uint32_t threads;
    void* bufferInHeap;
    pthread_t* threadList;
    // used for reading compressed edges
    char* baseFilename;
} Graph;

typedef enum orientation {
    SourceOrient,
    DestinationOrient,
} Orient;

// └── dir
//     ├── block-0-0
//     ├── block-0-1
//     ├── block-1-1
//     ├── block-1-0
//     | ...
//     ├── column
//     ├── column_offset
//     ├── row
//     ├── row_offset
//     └── meta

// grid_i_j
// 4-byte source_vertex + 4-byte destination_vertex + ...

// → → → → → → row
// [0-0] [0-1] ...   ↓
// [1-0] [1-1] ...   ↓
// [2-0] [2-1] ...   ↓
// [3-0] [3-1] ...   ↓
//                 column

// column
// grid_0_0 + grid_1_0 + grid_2_0 + ... +

// row
// grid_0_0 + grid_0_1 + grid_0_2 + ... +

// row_offset
// 0 8-byte fileSize(grid_0_0) + 8-byte [fileSize(grid_0_0)+fileSize(grid_0_1)] + ...

// column_offset
// 0 8-byte fileSize(grid_0_0) + 8-byte [fileSize(grid_0_0)+fileSize(grid_1_0)] + ...

Graph* NewGraph(const char* restrict dir, CompressScheme compressScheme) {
    int edgeType;
    uint32_t vertices, partitions;
    uint64_t edges;

    // open meta file
    char* meta = calloc(strlen(dir) + 8, sizeof(char));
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
    int n = fscanf(f, "%d %u %lu %u", &edgeType, &vertices, &edges, &partitions);
    assert(n == 4);
    fclose(f);

    // generate instance
    Graph* g = calloc(1, sizeof(Graph));
    g->dataDirectory = calloc(strlen(dir) + 1, sizeof(char));
    strcpy(g->dataDirectory, dir);
    g->Vertices = vertices;
    g->Edges = edges;
    g->Partitions = partitions;
    g->compressScheme = compressScheme;
    return g;
}

extern inline uint32_t graph_GetPartitionID(const Graph* restrict g, uint32_t vertexID) {
    return util_GetPartitionID(g->Vertices, g->Partitions, vertexID);
}

static inline OffsetQueue* getOffsetWithoutCompressed(const Graph* restrict g, Orient orientation) {
    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "column_offset");
            break;
        case SourceOrient:
            strcat(input, "row_offset");
            break;
        default:
            assert(false);
    }

    // read offset file
    int fd = open(input, O_RDONLY);
    assert(fd != -1);
    free(input);

    size_t offsetLen = g->Partitions * g->Partitions + 1;

    // 8bytes ... 8bytes
    int64_t* offsets = calloc(offsetLen, sizeof(int64_t));
    int n = read(fd, offsets, offsetLen * sizeof(int64_t));
    assert(n == offsetLen * sizeof(int64_t));
    close(fd);

    // initialize queue
    OffsetQueue* queue = NewOffsetQueue();

    // generate offset
    int64_t offsetAccumulator = 0;
    int k = 0;
    for (int i = 0; i < g->Partitions; i++) {
        for (int j = 0; j < g->Partitions; j++) {
            int64_t beginOffset = offsets[i * g->Partitions + j];
            if (beginOffset - offsetAccumulator >= config.PAGESIZE) {
                offsetAccumulator = beginOffset / config.PAGESIZE * config.PAGESIZE;
            }
            int64_t endOffset = offsets[i * g->Partitions + j + 1];
            if (endOffset <= offsetAccumulator) {
                continue;
            }
            while (endOffset - offsetAccumulator >= config.IOSIZE) {
                Offset* off = calloc(1, sizeof(Offset));
                off->offset = offsetAccumulator;
                off->length = config.IOSIZE;
                off->mainAxis = i;
                off->crossAxis = j;
                off->offsetID = k;
                offsetQueue_Enqueue(queue, off);
                offsetAccumulator += config.IOSIZE;
                k++;
            }
            if (endOffset > offsetAccumulator) {
                Offset* off = calloc(1, sizeof(Offset));
                off->offset = offsetAccumulator;
                off->length = endOffset - offsetAccumulator;
                off->mainAxis = i;
                off->crossAxis = j;
                off->offsetID = k;
                offsetQueue_Enqueue(queue, off);
                offsetAccumulator += off->length;
                k++;
            }
        }
    }
    return queue;
}

static inline OffsetQueue* getOffsetVarLenIntVer(const Graph* restrict g, Orient orientation) {
    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "col-offset-varlen");
            break;
        case SourceOrient:
            strcat(input, "row-offset-varlen");
            break;
        default:
            fprintf(stderr, "orientation error");
            exit(EXIT_FAILURE);
    }

    // read offset file
    FILE* f = fopen(input, "rb");
    assert(f);
    free(input);

    // [4-byte row] [4-byte column] [8-byte offset] [4-byte startU] [4-byte startV]
    struct {
        uint32_t rowID;
        uint32_t colID;
        uint64_t offset;
        uint32_t startU;
        uint32_t startV;
    } buffer;

    // initialize queue
    OffsetQueue* queue = NewOffsetQueue();

    int k = 0;
    Offset* previousOff = NULL;
    for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
        Offset* off = calloc(1, sizeof(Offset));
        off->offset = buffer.offset;
        // count length after reading off->length =
        off->mainAxis = buffer.rowID;
        off->crossAxis = buffer.colID;
        off->offsetID = k;
        offsetQueue_Enqueue(queue, off);

        if (k > 0) {
            previousOff->length = off->offset - previousOff->offset;
        }

        previousOff = off;
        k++;
    }
    offsetQueue_Dequeue(queue);

    fclose(f);
    return queue;
}

static inline OffsetQueue* getOffsetByGivenFilename(const Graph* restrict g, const char* restrict offsetFilename) {
    // read offset file
    FILE* f = fopen(offsetFilename, "rb");
    assert(f);

    // [4-byte row] [4-byte column] [8-byte offset]
    struct {
        uint32_t rowID;
        uint32_t colID;
        uint64_t offset;
    } buffer;

    // initialize queue
    OffsetQueue* queue = NewOffsetQueue();

    int k = 0;
    Offset* previousOff = NULL;
    for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
        Offset* off = calloc(1, sizeof(Offset));
        off->offset = buffer.offset;
        // count length after reading off->length =
        off->mainAxis = buffer.rowID;
        off->crossAxis = buffer.colID;
        off->offsetID = k;
        offsetQueue_Enqueue(queue, off);

        if (k > 0) {
            previousOff->length = off->offset - previousOff->offset;
        }

        previousOff = off;
        k++;
    }
    offsetQueue_Dequeue(queue);

    fclose(f);
    return queue;
}

static inline OffsetQueue* getOffsetVarLenIntVer2(const Graph* restrict g, Orient orientation) {
    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "col-offset-varlen2");
            break;
        case SourceOrient:
            strcat(input, "row-offset-varlen2");
            break;
        default:
            fprintf(stderr, "orientation error");
            exit(EXIT_FAILURE);
    }
    OffsetQueue* queue = getOffsetByGivenFilename(g, input);
    free(input);
    return queue;
}

static inline OffsetQueue* getOffsetVarLenIntVer3(const Graph* restrict g, Orient orientation) {
    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "col-offset-varlen3");
            break;
        case SourceOrient:
            strcat(input, "row-offset-varlen3");
            break;
        default:
            fprintf(stderr, "orientation error");
            exit(EXIT_FAILURE);
    }
    OffsetQueue* queue = getOffsetByGivenFilename(g, input);
    free(input);
    return queue;
}

static inline OffsetQueue* getOffsetSimple8b(const Graph* restrict g, Orient orientation) {
    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "col-offset-simple8b");
            break;
        case SourceOrient:
            strcat(input, "row-offset-simple8b");
            break;
        default:
            fprintf(stderr, "orientation error");
            exit(EXIT_FAILURE);
    }
    OffsetQueue* queue = getOffsetByGivenFilename(g, input);
    free(input);
    return queue;
}

static inline OffsetQueue* getOffsetSimple8b2(const Graph* restrict g, Orient orientation) {
    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "col-offset-simple8b2");
            break;
        case SourceOrient:
            strcat(input, "row-offset-simple8b2");
            break;
        default:
            fprintf(stderr, "orientation error");
            exit(EXIT_FAILURE);
    }
    OffsetQueue* queue = getOffsetByGivenFilename(g, input);
    free(input);
    return queue;
}

extern inline void graph_PreProcessForEachGrid(Graph* restrict g, Orient orientation, uint32_t threads) {
    switch (g->compressScheme) {
        case Compress_None:
            g->offsets = getOffsetWithoutCompressed(g, orientation);
            break;
        case Compress_VarLen:
            g->offsets = getOffsetVarLenIntVer(g, orientation);
            break;
        case Compress_VarLen2:
            g->offsets = getOffsetVarLenIntVer2(g, orientation);
            break;
        case Compress_VarLen3:
            g->offsets = getOffsetVarLenIntVer3(g, orientation);
            break;
        case Compress_Simple8b:
            g->offsets = getOffsetSimple8b(g, orientation);
            break;
        case Compress_Simple8b2:
            g->offsets = getOffsetSimple8b2(g, orientation);
            break;
        default:
            assert(false);
    }

    g->threads = threads;
    g->threadList = calloc(threads, sizeof(pthread_t));
    g->bufferInHeap = calloc(1, config.IOSIZE * threads);
    assert(g->bufferInHeap);

    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);

    if (g->compressScheme == Compress_None) {
        switch (orientation) {
            case DestinationOrient:
                strcat(input, "column");
                break;
            case SourceOrient:
                strcat(input, "row");
                break;
            default:
                assert(false);
        }
    } else if (g->compressScheme == Compress_VarLen) {
        switch (orientation) {
            case DestinationOrient:
                strcat(input, "col-compressed-varlen");
                break;
            case SourceOrient:
                strcat(input, "row-compressed-varlen");
                break;
            default:
                assert(false);
        }
    } else if (g->compressScheme == Compress_VarLen2) {
        switch (orientation) {
            case DestinationOrient:
                strcat(input, "col-compressed-varlen2");
                break;
            case SourceOrient:
                strcat(input, "row-compressed-varlen2");
                break;
            default:
                assert(false);
        }
    } else if (g->compressScheme == Compress_VarLen3) {
        switch (orientation) {
            case DestinationOrient:
                strcat(input, "col-compressed-varlen3");
                break;
            case SourceOrient:
                strcat(input, "row-compressed-varlen3");
                break;
            default:
                assert(false);
        }
    } else if (g->compressScheme == Compress_Simple8b) {
        switch (orientation) {
            case DestinationOrient:
                strcat(input, "col-compressed-simple8b");
                break;
            case SourceOrient:
                strcat(input, "row-compressed-simple8b");
                break;
            default:
                assert(false);
        }
    } else if (g->compressScheme == Compress_Simple8b2) {
        switch (orientation) {
            case DestinationOrient:
                strcat(input, "col-compressed-simple8b2");
                break;
            case SourceOrient:
                strcat(input, "row-compressed-simple8b2");
                break;
            default:
                assert(false);
        }
    } else {
        assert(false);
    }

    // read edges
    g->fd = open(input, O_RDONLY);
    assert(g->fd != -1);
    // posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);
    free(input);
    return;
}

void* forEachGrid(void*);
void* forEachGridRawVer(void*);

typedef struct {
    int tid;
    const Graph* graph;
    const void* channel;
    bool (*scheduler)(const Offset* off, const void* channel);
    void (*fg)(const Offset* off, const void* edgeList, int edgeListLen, const void* channel);
} GridArgs;

extern inline void graph_ForEachGrid(const Graph* restrict g, const Orient orientation, const void* channel,
                                     bool scheduler(const Offset* off, const void* channel),
                                     void fg(const Offset* off, const void* edgeList, int edgeListLen, const void* channel)) {
    offsetQueue_StartRead(g->offsets);
    for (int i = 0; i < g->threads; i++) {
        GridArgs* _channel = calloc(1, sizeof(GridArgs));
        _channel->tid = i;
        _channel->graph = g;
        _channel->channel = channel;
        _channel->scheduler = scheduler;
        _channel->fg = fg;
        switch (g->compressScheme) {
            case Compress_None:
                pthread_create(g->threadList + i, NULL, forEachGrid, _channel);
                break;
            case Compress_VarLen:
            case Compress_VarLen2:
            case Compress_VarLen3:
            case Compress_Simple8b:
            case Compress_Simple8b2:
                pthread_create(g->threadList + i, NULL, forEachGridRawVer, _channel);
                break;
            default:
                assert(false);
                break;
        }
    }
    for (int i = 0; i < g->threads; i++) {
        pthread_join(g->threadList[i], NULL);
    }
}

void* forEachGrid(void* _channel) {
    GridArgs* args = _channel;
    const Graph* g = args->graph;

    Edge* buffer = g->bufferInHeap + config.IOSIZE * args->tid;
    for (Offset* off = offsetQueue_AtomicRead(g->offsets); off; off = offsetQueue_AtomicRead(g->offsets)) {
        if (!args->scheduler(off, args->channel)) continue;
        int n = pread(g->fd, buffer, off->length, off->offset);
        assert(n > 0);
        n = n >> 3;
        args->fg(off, buffer, n, args->channel);
    }
    return NULL;
}

void* forEachGridRawVer(void* _channel) {
    GridArgs* args = _channel;
    const Graph* g = args->graph;

    void* buffer = g->bufferInHeap + config.IOSIZE * args->tid;
    for (Offset* off = offsetQueue_AtomicRead(g->offsets); off; off = offsetQueue_AtomicRead(g->offsets)) {
        if (!args->scheduler(off, args->channel)) continue;
        int n = pread(g->fd, buffer, off->length, off->offset);
        assert(n >= 0);
        if (n > 0) {
            args->fg(off, buffer, n, args->channel);
        }
    }
    return NULL;
}

void simple8bDecodeEdgeStream(const uint64_t* compressedEdgeList, int compressedEdgeListLen,
                              void (*fe)(const Edge* eList, int eLen, const void* channel), const void* channel) {
    uint32_t u = 0;
    uint32_t v = 0;
    int unpackedU = 0;
    int unpackedV = 0;

    // 這裡的 queue 不會可能會超過 240
    // 且 enqueue 後一定會 dequeue 到 empty 才會觸發下一次 enqueue
    uint32_t decodedReceiver[256];
    uint32_t wq[256];
    int wqLeft = 0;
    int wqLen = 0;
    uint32_t* uList;
    uint32_t* vList;

    const int eCap = 2048;
    Edge eList[eCap];// = calloc(1024, sizeof(Edge));
    int eLen = 0;

    for (uint64_t i = 0; i < compressedEdgeListLen; i++) {
        int unpacked = Simple8bDecode(decodedReceiver, compressedEdgeList[i]);
        if (unpackedU == 0) {
            unpackedU = unpacked;
            uList = decodedReceiver;
            vList = wq + wqLeft;
        } else {
            unpackedV = unpacked;
            uList = wq + wqLeft;
            vList = decodedReceiver;
        }
        int minOfUnpackedUAndV = unpackedU < unpackedV ? unpackedU : unpackedV;

        for (int j = 0; j < minOfUnpackedUAndV; j++) {
            u = uList[j] ^ u;
            v = vList[j] ^ v;

            eList[eLen].U = u;
            eList[eLen].V = v;
            eLen++;

            if (eLen == eCap) {
                fe(eList, eLen, channel);
                eLen = 0;
            }
        }
        unpackedU -= minOfUnpackedUAndV;
        unpackedV -= minOfUnpackedUAndV;
        wqLen -= minOfUnpackedUAndV;
        wqLeft += minOfUnpackedUAndV;
        unpacked -= minOfUnpackedUAndV;

        // 如同前面所述
        // enqueue 後一定是發生在 dequeue 到 empty 才會觸發下一次 enqueue
        if (wqLen == 0) {
            for (int j = 0; j < unpacked; j++) {
                // wq[wqLeft + wqLen] = decodedReceiver[minOfUnpackedUAndV + j];
                // 當能觸發該 for 迴圈時 wqLeft 必定為 0
                wq[j] = decodedReceiver[minOfUnpackedUAndV + j];
            }
            wqLeft = 0;
            wqLen += unpacked;
        }
    }

    if (eLen) {
        fe(eList, eLen, channel);
        eLen = 0;
    }
    // free(eList);
}

extern inline void graph_PostProcessForEachGrid(const Graph* restrict g) {
    free(g->bufferInHeap);
    free(g->threadList);
    close(g->fd);
}

// vertex-centric processing
// extern inline void graph_ForEachVertices(const Graph* restrict g, const Orient orientation, const void* channel,
//                                      bool scheduler(const Offset* off, const void* channel),
//                                      void fg(const Offset* off, const void* edgeList, int edgeListLen, const void* channel)) {

// }