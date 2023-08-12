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
#include "../util/util.h"
#include "../vector/vector.h"
#include "offset.h"

typedef struct {
    uint32 U;
    uint32 V;
} Edge;

typedef enum {
    Compress_None,
    Compress_Xor,
    Compress_VarLen,
} CompressScheme;

typedef struct {
    uint32 Vertices;
    uint32 Partitions;
    uint64 Edges;
    char* dataDirectory;
    OffsetQueue* offsets;
    CompressScheme compressScheme;
    // used for reading edges
    int fd;
    uint32 threads;
    void* bufferInHeap;
    pthread_t* threadList;
    // used for reading compressed edges
    char* baseFilename;
} Graph;

typedef enum {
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

Graph* NewGraph(const char* dir, CompressScheme compressScheme) {
    int edgeType;
    uint32 vertices, partitions;
    uint64 edges;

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
    g->compressScheme = compressScheme;
    return g;
}

extern inline uint32 graph_GetPartitionID(const Graph* g, uint32 vertexID) {
    return util_GetPartitionID(g->Vertices, g->Partitions, vertexID);
}

void searchBaseStart(uint64 start, uint64 end, uint64 target, const char* dataDir, Orient orientation, uint32* baseU, uint32* baseV, uint64* baseValidStartAt, uint64* baseValidUntil);

static inline OffsetQueue* getOffsetWithoutCompressed(const Graph* g, Orient orientation) {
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
    int64* offsets = calloc(offsetLen, sizeof(int64));
    int n = read(fd, offsets, offsetLen * sizeof(int64));
    assert(n == offsetLen * sizeof(int64));
    close(fd);

    // initialize queue
    OffsetQueue* queue = NewOffsetQueue();

    // generate offset
    int64 offsetAccumulator = 0;
    int k = 0;
    for (int i = 0; i < g->Partitions; i++) {
        for (int j = 0; j < g->Partitions; j++) {
            int64 beginOffset = offsets[i * g->Partitions + j];
            if (beginOffset - offsetAccumulator >= config.PAGESIZE) {
                offsetAccumulator = beginOffset / config.PAGESIZE * config.PAGESIZE;
            }
            int64 endOffset = offsets[i * g->Partitions + j + 1];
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

static inline OffsetQueue* getOffsetXORVer(const Graph* g, Orient orientation) {
    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "col-offset-compressed");
            break;
        case SourceOrient:
            strcat(input, "row-offset-compressed");
            break;
        default:
            assert(false);
    }

    // read offset file
    int fd = open(input, O_RDONLY);
    assert(fd != -1);
    free(input);

    size_t offsetLen = g->Partitions * g->Partitions + 1;

    offsetLen = offsetLen << 1;

    // 8bytes ... 8bytes
    int64* offsets = calloc(offsetLen, sizeof(int64));
    int n = read(fd, offsets, offsetLen * sizeof(int64));
    assert(n == offsetLen * sizeof(int64));
    close(fd);

    // initialize queue
    OffsetQueue* queue = NewOffsetQueue();

    // generate offset
    int64 offsetAccumulator = 0;
    int k = 0;
    for (int i = 0; i < g->Partitions; i++) {
        for (int j = 0; j < g->Partitions; j++) {
            int64 beginOffset = offsets[(i * g->Partitions + j) << 1];
            if (beginOffset - offsetAccumulator >= config.PAGESIZE) {
                offsetAccumulator = beginOffset / config.PAGESIZE * config.PAGESIZE;
            }
            int64 endOffset = offsets[(i * g->Partitions + j + 1) << 1];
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
                searchBaseStart(offsets[((i * g->Partitions + j) << 1) + 1],
                                offsets[((i * g->Partitions + j) << 1) + 3],
                                offsetAccumulator, g->dataDirectory, orientation,
                                &(off->decodingBaseU), &(off->decodingBaseV), &(off->decodingBaseStartAt), &(off->decodingBaseValidUntil));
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
                searchBaseStart(offsets[((i * g->Partitions + j) << 1) + 1],
                                offsets[((i * g->Partitions + j) << 1) + 3],
                                offsetAccumulator, g->dataDirectory, orientation,
                                &(off->decodingBaseU), &(off->decodingBaseV), &(off->decodingBaseStartAt), &(off->decodingBaseValidUntil));

                offsetQueue_Enqueue(queue, off);
                offsetAccumulator += off->length;
                k++;
            }
        }
    }
    return queue;
}

static inline OffsetQueue* getOffsetVarLenIntVer(const Graph* g, Orient orientation) {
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
        uint32 rowID;
        uint32 colID;
        uint64 offset;
        uint32 startU;
        uint32 startV;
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
        off->decodingBaseU = buffer.startU;
        off->decodingBaseV = buffer.startV;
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

extern inline void graph_PreProcessForEachGrid(Graph* g, Orient orientation, uint32 threads) {
    switch (g->compressScheme) {
        case Compress_None:
            g->offsets = getOffsetWithoutCompressed(g, orientation);
            break;
        case Compress_Xor:
            g->offsets = getOffsetXORVer(g, orientation);
            break;
        case Compress_VarLen:
            g->offsets = getOffsetVarLenIntVer(g, orientation);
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
    } else if (g->compressScheme == Compress_Xor) {
        switch (orientation) {
            case DestinationOrient:
                strcat(input, "col-compressed");
                g->baseFilename = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
                strcpy(g->baseFilename, g->dataDirectory);
                strcat(g->baseFilename, "col-base-compressed");
                break;
            case SourceOrient:
                strcat(input, "row-compressed");
                g->baseFilename = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
                strcpy(g->baseFilename, g->dataDirectory);
                strcat(g->baseFilename, "row-base-compressed");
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

void* forEachGrid(void* args);
void* forEachGridRawVer(void* args);

typedef struct {
    int tid;
    const Graph* graph;
    const void* channel;
    bool (*scheduler)(const Offset* off, const void* channel);
    void (*fg)(const Offset* off, const void* edgeList, int edgeListLen, const void* channel);
} GridArgs;

extern inline void graph_ForEachGrid(const Graph* g, const Orient orientation, const void* channel,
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
            case Compress_Xor:
            case Compress_VarLen:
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

extern inline void graph_PostProcessForEachGrid(Graph* g) {
    free(g->bufferInHeap);
    free(g->threadList);
    close(g->fd);
}

// TODO
// This is now search sequentially without binary search
void searchBaseStart(uint64 start, uint64 end, uint64 target, const char* dataDir, Orient orientation, uint32* baseU, uint32* baseV, uint64* baseValidStartAt, uint64* baseValidUntil) {
    // 在 start 和 end 中尋找 <= target 者的 offset 將其設為 baseValidStartAt
    char* offsetFileName = calloc(strlen(dataDir) + 32, sizeof(char));
    strcpy(offsetFileName, dataDir);
    if (orientation == DestinationOrient) {
        strcat(offsetFileName, "col-base-compressed");
    } else if (orientation == SourceOrient) {
        strcat(offsetFileName, "row-base-compressed");
    } else {
        assert(false);
    }

    uint64 lastUChanged = 0;  // the last offset of u changed
    uint64 lastVChanged = 0;  // the last offset of v changed

    FILE* f = fopen(offsetFileName, "r");
    assert(f);
    fseek(f, start, SEEK_SET);
    uint64 buffer = 0;
    uint64 current = start;

    for (int n = fread(&buffer, 8, 1, f); n > 0; n = fread(&buffer, 8, 1, f)) {
        // uint64 uvOffset = (buffer & 0x7FFFFFFFFFFF0000UL) >> 16;
        // uvOffset << 2
        uint64 uvOffset = (buffer & 0x7FFFFFFFFFFF0000UL) >> 14;
        if (uvOffset > target) {
            *baseValidUntil = uvOffset;
            break;
        }
        if (buffer & 0x8000000000000000UL) {
            lastVChanged = current;
            *baseV = (buffer & 0xFFFFUL) << 16;
        } else {
            lastUChanged = current;
            *baseU = (buffer & 0xFFFFUL) << 16;
        }
        current += 8;
    }

    // 存在一種可能當 offset 讀到底時，還是沒有觸擊到 target
    // 此時將 baseValidUntil 設為無限大
    if (*baseValidUntil <= target) {
        *baseValidUntil = 0xFFFFFFFFFFFFFFFFUL;
    }

    fclose(f);
    // printf("start:%llu end:%llu target:%llu baseValidUntil:%llu\n", start, end, target, *baseValidUntil);
    // printf("lastUChanged:%llu lastVChanged:%llu\n", lastUChanged, lastVChanged);
    // printf("------------------------------\n");
    assert(lastUChanged <= end);
    assert(lastVChanged <= end);
    *baseValidStartAt = lastUChanged < lastVChanged ? lastUChanged : lastVChanged;
}
