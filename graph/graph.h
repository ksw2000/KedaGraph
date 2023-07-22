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

typedef struct {
    uint16 U;
    uint16 V;
} CompressedEdge;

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
    // used for reading compressed edges
    char* baseFilename;
} Graph;

typedef enum {
    SourceOrient,
    DestinationOrient,
    SourceOrientTurnBack,
    DestinationOrientTurnBack,
    CompressedSourceOrient,
    CompressedDestinationOrient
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

extern inline uint32 graph_GetPartitionID(const Graph* g, uint32 vertexID) {
    return util_GetPartitionID(g->Vertices, g->Partitions, vertexID);
}

void searchBaseStart(uint64 start, uint64 end, uint64 target, const char* dataDir, Orient orientation, uint32* baseU, uint32* baseV, uint64* baseValidStartAt, uint64* baseValidUntil);

static inline OffsetQueue* getOffset(const Graph* g, Orient orientation) {
    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    bool compressed = false;
    strcpy(input, g->dataDirectory);
    switch (orientation) {
        case DestinationOrient:
            strcat(input, "column_offset");
            break;
        case SourceOrient:
            strcat(input, "row_offset");
            break;
        case CompressedDestinationOrient:
            strcat(input, "col-offset-compressed");
            compressed = true;
            break;
        case CompressedSourceOrient:
            strcat(input, "row-offset-compressed");
            compressed = true;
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
    if (compressed) {
        offsetLen = offsetLen << 1;
    }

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
            int64 beginOffset = compressed ? offsets[(i * g->Partitions + j) << 1] : offsets[i * g->Partitions + j];
            if (beginOffset - offsetAccumulator >= config.PAGESIZE) {
                offsetAccumulator = beginOffset / config.PAGESIZE * config.PAGESIZE;
            }
            int64 endOffset = compressed ? offsets[(i * g->Partitions + j + 1) << 1] : offsets[i * g->Partitions + j + 1];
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
                if (compressed) {
                    searchBaseStart(offsets[((i * g->Partitions + j) << 1) + 1],
                                         offsets[((i * g->Partitions + j) << 1) + 3],
                                         offsetAccumulator, g->dataDirectory, orientation,
                                         &(off->decodingBaseU), &(off->decodingBaseV), &(off->decodingBaseStartAt), &(off->decodingBaseValidUntil));
                }
                // printf("s1 %d %d %ld %ld\n", i, j, off->offset, off->length);
                offsetQueue_Enqueue(queue, off);
                offsetAccumulator += config.IOSIZE;
                k++;
            }
            if (endOffset > offsetAccumulator) {
                Offset* off = calloc(1, sizeof(Offset));
                off->offset = offsetAccumulator;
                // off->length = (endOffset - offsetAccumulator + config.PAGESIZE - 1) / config.PAGESIZE * config.PAGESIZE;
                off->length = endOffset - offsetAccumulator;
                // Logic in GridGraph is below
                off->mainAxis = i;
                off->crossAxis = j;
                off->offsetID = k;
                // printf("s2 %d %d %ld %ld\n", i, j, off->offset, off->length);
                if (compressed) {
                    searchBaseStart(offsets[((i * g->Partitions + j) << 1) + 1],
                                         offsets[((i * g->Partitions + j) << 1) + 3],
                                         offsetAccumulator, g->dataDirectory, orientation,
                                         &(off->decodingBaseU), &(off->decodingBaseV), &(off->decodingBaseStartAt), &(off->decodingBaseValidUntil));
                }
                offsetQueue_Enqueue(queue, off);
                offsetAccumulator += off->length;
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

    // g->bufferInHeap = calloc(sizeof(Edge), config.IOSIZE * threads);
    g->bufferInHeap = calloc(1, config.IOSIZE * threads);
    assert(g->bufferInHeap);

    char* input = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
    strcpy(input, g->dataDirectory);

    switch (orientation) {
        case DestinationOrient:
            strcat(input, "column");
            break;
        case SourceOrient:
            strcat(input, "row");
            break;
        case CompressedDestinationOrient:
            strcat(input, "col-compressed");
            g->baseFilename = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
            strcpy(g->baseFilename, g->dataDirectory);
            strcat(g->baseFilename, "col-base-compressed");
            break;
        case CompressedSourceOrient:
            strcat(input, "row-compressed");
            g->baseFilename = calloc(strlen(g->dataDirectory) + 32, sizeof(char));
            strcpy(g->baseFilename, g->dataDirectory);
            strcat(g->baseFilename, "row-base-compressed");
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
void* forEachGridCompressedVersion(void* args);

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
        if (orientation == CompressedDestinationOrient || orientation == CompressedSourceOrient) {
            pthread_create(g->threadList + i, NULL, forEachGridCompressedVersion, _channel);
        } else {
            pthread_create(g->threadList + i, NULL, forEachGrid, _channel);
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

void* forEachGridCompressedVersion(void* _channel) {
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
    if (orientation == CompressedDestinationOrient) {
        strcat(offsetFileName, "col-base-compressed");
    } else if (orientation == CompressedSourceOrient) {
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
    if(*baseValidUntil <= target){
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
