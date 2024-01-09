#pragma once
#include <assert.h>
#include <fcntl.h>  // open() posix_fadvise()
#include <malloc.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>  // mmap()
#include <unistd.h>    // read() write() pread()

#include "../config/config.h"
#include "../simple8b/encoding.h"
#include "../time/time.h"
#include "../util/circularQueue.h"
#include "../util/util.h"
#include "../vector/vector.h"
#include "offset.h"
#include "offset_v.h"

typedef struct {
    uint32_t U;
    uint32_t V;
} Edge;

typedef struct {
    uint32_t U;
    uint32_t V;
    const void* W;
} WeightedEdge;

typedef enum {
    Compress_None,
    Compress_VarLen3,
    Compress_Simple8b2,
} CompressScheme;

typedef struct {
    uint32_t Vertices;
    uint32_t Partitions;
    uint64_t Edges;
    size_t SizeOfEdgeWeight;
    char* dataDirectory;
    CompressScheme compressScheme;
} Graph;

typedef enum orientation {
    SourceOrient,
    DestinationOrient,
} Orient;

// data structure

// vertexID: 4 byte

// └── dir
//     ├── col-simple8b
//     ├── col-offset-simple8b
//     ├── row-simple8b
//     ├── row-offset-simple8b
//     ├── nto.vector4              // new vertexID to old VertexID
//     ├── otn.vector4              // old vertexID to new VertexID
//     ├── in-degree.vector4        // corresponding to new vertexID
//     ├── out-degree.vector4       // corresponding to new vertexID
//     └── meta

Graph* NewGraph(const char* restrict dir, CompressScheme compressScheme) {
    size_t sizeOfEdgeWeight;
    uint32_t vertices, partitions;
    uint64_t edges;

    // open meta file
    // read metadata from dir/meta
    char* metaFn = util_JoinPath(dir, "meta");
    FILE* f = fopen(metaFn, "r");
    if (f == NULL) {
        perror("fopen");
        exit(EXIT_FAILURE);
    }
    free(metaFn);

    // read meta file
    int n = fscanf(f, "%lu %u %lu %u", &sizeOfEdgeWeight, &vertices, &edges, &partitions);
    assert(n == 4);
    fclose(f);

    // generate instance
    Graph* g = calloc(1, sizeof(Graph));
    g->dataDirectory = calloc(strlen(dir) + 1, sizeof(char));
    strcpy(g->dataDirectory, dir);
    g->Vertices = vertices;
    g->Edges = edges;
    g->SizeOfEdgeWeight = sizeOfEdgeWeight;
    g->Partitions = partitions;
    g->compressScheme = compressScheme;
    return g;
}

extern inline void graph_Free(Graph* restrict g) {
    free(g->dataDirectory);
}

extern inline uint32_t graph_GetPartitionID(const Graph* restrict g, uint32_t vertexID) {
    return util_GetPartitionID(g->Vertices, g->Partitions, vertexID);
}

// please call vector_Close() after using
extern inline Vector* graph_GetInDegree(const Graph* restrict g) {
    Vector* degree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    char* degreeFn = util_JoinPath(g->dataDirectory, "in-degree.vector4");
    vector_MMapFileToMemory(degree, degreeFn);
    free(degreeFn);
    return degree;
}

// please call vector_Close() after using
extern inline Vector* graph_GetOutDegree(const Graph* restrict g) {
    Vector* degree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    char* degreeFn = util_JoinPath(g->dataDirectory, "out-degree.vector4");
    vector_MMapFileToMemory(degree, degreeFn);
    free(degreeFn);
    return degree;
}

static inline void getOffset(OffsetQueue* queue, const Graph* restrict g, Orient orientation) {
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
    offsetQueue_Init(queue);

    // generate offset
    int64_t offsetAccumulator = 0;
    int k = 0;
    for (uint32_t i = 0; i < g->Partitions; i++) {
        for (uint32_t j = 0; j < g->Partitions; j++) {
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
}

static inline void getOffsetVarLenIntVer3(OffsetQueue* queue, const Graph* restrict g, Orient orientation) {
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

    FILE* f = fopen(input, "rb");
    assert(f);

    // [4-byte row] [4-byte column] [8-byte offset]
    struct {
        uint32_t mainAxis;
        uint32_t crossAxis;
        uint64_t offset;
    } buffer;

    // initialize queue
    offsetQueue_Init(queue);

    int k = 0;
    Offset* previousOff = NULL;
    for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
        Offset* off = calloc(1, sizeof(Offset));
        off->offset = buffer.offset;
        off->mainAxis = buffer.mainAxis;
        off->crossAxis = buffer.crossAxis;
        off->offsetID = k;
        offsetQueue_Enqueue(queue, off);

        if (k > 0) {
            previousOff->length = off->offset - previousOff->offset;
        }

        previousOff = off;
        k++;
    }
    offsetQueue_Dequeue(queue, NULL);

    fclose(f);
    free(input);
}

static inline void getOffsetSimple8b2(OffsetQueue* queue, const Graph* restrict g, Orient orientation) {
    char* input = util_JoinPath(g->dataDirectory, orientation == DestinationOrient ? "col-offset-simple8b" : "row-offset-simple8b");
    FILE* f = fopen(input, "rb");
    assert(f);
    free(input);

    struct __attribute__((__packed__)) {
        uint32_t mainAxis;
        uint32_t crossAxis;
        uint64_t length;
        uint64_t edges;
    } buffer;

    // initialize queue
    offsetQueue_Init(queue);

    int k = 0;
    uint64_t offsetAccumulator = 0;
    uint64_t edgesAccumulator = 0;

    for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
        Offset* off = calloc(1, sizeof(Offset));
        off->offset = offsetAccumulator;
        off->length = buffer.length;
        off->edgeWeightOffset = edgesAccumulator;
        off->mainAxis = buffer.mainAxis;
        off->crossAxis = buffer.crossAxis;
        off->offsetID = k;
        offsetQueue_Enqueue(queue, off);

        offsetAccumulator += buffer.length;
        edgesAccumulator += buffer.edges * g->SizeOfEdgeWeight;
        k++;
    }

    fclose(f);
}

static inline int graph_openEdgesFile(const Graph* restrict g, Orient orientation) {
    char* input;
    if (g->compressScheme == Compress_None) {
        switch (orientation) {
            case DestinationOrient:
                input = util_JoinPath(g->dataDirectory, "column");
                break;
            case SourceOrient:
                input = util_JoinPath(g->dataDirectory, "row");
                break;
            default:
                assert(false);
        }
    } else if (g->compressScheme == Compress_VarLen3) {
        switch (orientation) {
            case DestinationOrient:
                input = util_JoinPath(g->dataDirectory, "col-compressed-varlen3");
                break;
            case SourceOrient:
                input = util_JoinPath(g->dataDirectory, "row-compressed-varlen3");
                break;
            default:
                assert(false);
        }
    } else if (g->compressScheme == Compress_Simple8b2) {
        switch (orientation) {
            case DestinationOrient:
                input = util_JoinPath(g->dataDirectory, "col-simple8b");
                break;
            case SourceOrient:
                input = util_JoinPath(g->dataDirectory, "row-simple8b");
                break;
            default:
                assert(false);
        }
    } else {
        assert(false);
    }

    // read edges
    int fd = open(input, O_RDONLY);
    assert(fd != -1);
    // posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);
    free(input);

    return fd;
}

// ------------------------------ STRATEGY2 ------------------------------

void* forEachPrimaryGrid(void*);
void* forEachSecondaryGrid(void*);

typedef int8_t offsetStateFlag;
const offsetStateFlag offsetState_beProcessed = 0;
const offsetStateFlag offsetState_waiting = 1;
const offsetStateFlag offsetState_waitingIntraPropagation = 2;

typedef int8_t shardLevelStateFlag;
const shardLevelStateFlag shardLevelState_someThreadsIsProcessingAfterProcessingShardFunc = -1;
const shardLevelStateFlag shardLevelState_afterProcessingFuncIsDone = -2;
const shardLevelStateFlag shardLevelState_done = -3;

typedef struct {
    Graph* g;
    pthread_mutex_t lock;
    OffsetQueue offsets;
    offsetStateFlag* offsetStates;
    int* offsetShardLevelUnDoneNumber;
    int* offsetShardLevelUnDoneNumber2;
    int fd;
    int threads;
    pthread_t* threadList;
    void* bufferInHeap;
    void* cachedBlock;
    bool intraPropagation;
} PrimaryGridStreamer;

extern inline PrimaryGridStreamer* graph_NewPrimaryGridStreamer(Graph* restrict g, Orient orientation, int threads, uint64_t cacheMemory) {
    PrimaryGridStreamer* streamer = calloc(1, sizeof(PrimaryGridStreamer));
    streamer->g = g;

    switch (g->compressScheme) {
        case Compress_None:
            getOffset(&streamer->offsets, g, orientation);
            break;
        case Compress_VarLen3:
            getOffsetVarLenIntVer3(&streamer->offsets, g, orientation);
            break;
        case Compress_Simple8b2:
            getOffsetSimple8b2(&streamer->offsets, g, orientation);
            break;
        default:
            assert(false);
    }

    streamer->fd = graph_openEdgesFile(g, orientation);  // open fd in this function
    pthread_mutex_init(&streamer->lock, NULL);
    streamer->offsetStates = calloc(offsetQueue_Len(&streamer->offsets), sizeof(offsetStateFlag));
    streamer->offsetShardLevelUnDoneNumber = calloc(g->Partitions, sizeof(int));
    streamer->offsetShardLevelUnDoneNumber2 = calloc(g->Partitions, sizeof(int));
    streamer->threads = threads;
    streamer->threadList = calloc(threads, sizeof(pthread_t));
    streamer->bufferInHeap = memalign(config.PAGESIZE, config.IOSIZE * threads);
    assert(streamer->bufferInHeap);

    uint64_t atMostCachedBytes = 0;
    uint64_t theSpaceForUsingIntraPartition = 0;
    // compute the storage of secondary edges we real need
    offsetQueue_StartRead(&streamer->offsets);
    Offset* off = offsetQueue_Read(&streamer->offsets);
    while (off) {
        if (off->mainAxis <= off->crossAxis) {
            atMostCachedBytes += off->length;
        }
        if (off->mainAxis <= off->crossAxis) {
            theSpaceForUsingIntraPartition += off->length;
        }
        off = offsetQueue_Read(&streamer->offsets);
    }

    printf("atMostCachedBytes: %ld\n", atMostCachedBytes);
    printf("theSpaceForUsingIntraPartition: %ld\n", theSpaceForUsingIntraPartition);

    // align cache memory
    cacheMemory = cacheMemory / (uint64_t)config.IOSIZE * (uint64_t)config.IOSIZE;

    // align atMostCachedBytes
    if (atMostCachedBytes % (uint64_t)config.IOSIZE) {
        atMostCachedBytes += (uint64_t)config.IOSIZE;
    }
    atMostCachedBytes = atMostCachedBytes / (uint64_t)config.IOSIZE * (uint64_t)config.IOSIZE;

    if (cacheMemory > atMostCachedBytes) {
        cacheMemory = atMostCachedBytes;
    }

    if (cacheMemory >= theSpaceForUsingIntraPartition) {
        streamer->intraPropagation = true;
    }

    printf("atMostCachedBytes (Align): %ld\n", atMostCachedBytes);
    printf("cacheMemory (Align): %ld\n", cacheMemory);

    streamer->cachedBlock = memalign(config.PAGESIZE, cacheMemory);
    assert(streamer->cachedBlock);

    uint64_t i = 0;
    if (streamer->intraPropagation) {
        // load mainAxis == crossAxis edges to cachedBlock
        offsetQueue_StartRead(&streamer->offsets);
        for (off = offsetQueue_Read(&streamer->offsets); off && i < cacheMemory; off = offsetQueue_Read(&streamer->offsets)) {
            if (off->mainAxis == off->crossAxis) {
                int n = pread(streamer->fd, streamer->cachedBlock + i, off->length, off->offset);
                assert(n == off->length);
                off->cached = streamer->cachedBlock + i;
                i += off->length;
            }
        }

        // load secondary edges to cachedBlock
        offsetQueue_StartRead(&streamer->offsets);
        for (off = offsetQueue_Read(&streamer->offsets); off && i < cacheMemory; off = offsetQueue_Read(&streamer->offsets)) {
            if (off->mainAxis < off->crossAxis) {
                int n = pread(streamer->fd, streamer->cachedBlock + i, off->length, off->offset);
                assert(n == off->length);
                off->cached = streamer->cachedBlock + i;
                i += off->length;
            }
        }
    } else {
        // load secondary edges to cachedBlock
        off = offsetQueue_Read(&streamer->offsets);
        for (offsetQueue_StartRead(&streamer->offsets); off && i < cacheMemory; offsetQueue_StartRead(&streamer->offsets)) {
            if (off->mainAxis <= off->crossAxis) {
                int n = pread(streamer->fd, streamer->cachedBlock + i, off->length, off->offset);
                assert(n == off->length);
                off->cached = streamer->cachedBlock + i;
                i += off->length;
            }
        }
    }

    return streamer;
}

extern inline void streamer_FreePrimaryGridStreamer(PrimaryGridStreamer* streamer) {
    pthread_mutex_destroy(&streamer->lock);
    offsetQueue_Free(&streamer->offsets);
    close(streamer->fd);
    free(streamer->offsetStates);
    free(streamer->offsetShardLevelUnDoneNumber);
    free(streamer->offsetShardLevelUnDoneNumber2);
    free(streamer->threadList);
    free(streamer->bufferInHeap);
    free(streamer->cachedBlock);
}

typedef struct {
    int tid;
    PrimaryGridStreamer* streamer;
    const void* channel;  // user defined channel
    bool (*scheduler)(const Offset* off, const void* channel);
    void (*forEachGrid)(const Offset* off, const void* edgeList, int edgeListLen, const void* channel);
    void (*forEachGridCanIntraPropagation)(const Offset* off, const void* edgeList, int edgeListLen, const void* channel);
    void (*afterProcessingAShard)(uint32_t vertexIDBegin, uint32_t vertexIDEnd, const void* channel);
} PrimaryGridArgs;

// only support destination orientation
extern inline void streamer_ForPrimaryGrids(PrimaryGridStreamer* restrict streamer,
                                            bool scheduler(const Offset* off, const void* channel),
                                            void forEachGrid(const Offset* off, const void* edgeList, int edgeListLen, const void* channel),
                                            void forEachGridCanIntraPropagation(const Offset* off, const void* edgeList, int edgeListLen, const void* channel),
                                            void afterProcessingAShard(uint32_t vertexIDBegin, uint32_t vertexIDEnd, const void* channel),
                                            const void* channel) {
    int offsetLen = offsetQueue_Len(&streamer->offsets);
    for (uint32_t i = 0; i < streamer->g->Partitions; i++) {
        streamer->offsetShardLevelUnDoneNumber[i] = 0;
        streamer->offsetShardLevelUnDoneNumber2[i] = 0;
    }
    for (int i = 0; i < offsetLen; i++) {
        streamer->offsetStates[i] = offsetState_waiting;
        streamer->offsetShardLevelUnDoneNumber[streamer->offsets.list[i]->mainAxis]++;
        if (streamer->intraPropagation) {
            if (streamer->offsets.list[i]->mainAxis == streamer->offsets.list[i]->crossAxis) {
                streamer->offsetShardLevelUnDoneNumber2[streamer->offsets.list[i]->mainAxis]++;
            }
        }
    }

    PrimaryGridArgs* channelSenderList = calloc(streamer->threads, sizeof(PrimaryGridArgs));
    for (int i = 0; i < streamer->threads; i++) {
        PrimaryGridArgs* channelSender = channelSenderList + i;
        channelSender->tid = i;
        channelSender->streamer = streamer;
        channelSender->channel = channel;
        channelSender->scheduler = scheduler;
        channelSender->forEachGrid = forEachGrid;
        channelSender->forEachGridCanIntraPropagation = forEachGridCanIntraPropagation;
        channelSender->afterProcessingAShard = afterProcessingAShard;

        switch (streamer->g->compressScheme) {
            case Compress_VarLen3:
            case Compress_None:
                fprintf(stderr, "@TODO");
                fprintf(stderr, "@Not implemented");
                break;
            case Compress_Simple8b2:
                pthread_create(streamer->threadList + i, NULL, forEachPrimaryGrid, channelSender);
                break;
            default:
                assert(false);
        }
    }
    for (int i = 0; i < streamer->threads; i++) {
        pthread_join(streamer->threadList[i], NULL);
    }
    free(channelSenderList);
}

extern inline void streamer_ForSecondaryGrids(PrimaryGridStreamer* restrict streamer,
                                              bool scheduler(const Offset* off, const void* channel),
                                              void forEachGrid(const Offset* off, const void* edgeList, int edgeListLen, const void* channel),
                                              const void* channel) {
    offsetQueue_StartRead(&streamer->offsets);
    PrimaryGridArgs* channelSenderList = calloc(streamer->threads, sizeof(PrimaryGridArgs));
    for (int i = 0; i < streamer->threads; i++) {
        PrimaryGridArgs* channelSender = channelSenderList + i;
        channelSender->tid = i;
        channelSender->channel = channel;
        channelSender->streamer = streamer;
        channelSender->scheduler = scheduler;
        channelSender->forEachGrid = forEachGrid;
        switch (streamer->g->compressScheme) {
            case Compress_None:
            case Compress_VarLen3:
                fprintf(stderr, "@TODO");
                fprintf(stderr, "@Not implemented");
                break;
            case Compress_Simple8b2:
                pthread_create(streamer->threadList + i, NULL, forEachSecondaryGrid, channelSender);
                break;
            default:
                assert(false);
                break;
        }
    }

    for (int i = 0; i < streamer->threads; i++) {
        pthread_join(streamer->threadList[i], NULL);
    }
    free(channelSenderList);
}

void* forEachPrimaryGrid(void* receiver) {
    PrimaryGridArgs* args = receiver;
    PrimaryGridStreamer* streamer = args->streamer;
    const Graph* g = args->streamer->g;
    const OffsetQueue* offsets = &streamer->offsets;
    offsetStateFlag* offsetStates = streamer->offsetStates;
    int* offsetShardLevelUnDoneNumber = streamer->offsetShardLevelUnDoneNumber;
    int* offsetShardLevelUnDoneNumber2 = streamer->offsetShardLevelUnDoneNumber2;

    void* buffer = streamer->bufferInHeap + config.IOSIZE * args->tid;

    while (true) {
        // find the grid that can be processed
        int offID = -1;
        int doAfterProcessingAShardFunction = -1;
        bool offIDisForIntraPropagation = false;

        pthread_mutex_lock(&streamer->lock);
        for (uint32_t i = 0; i < g->Partitions; i++) {
            // register that `afterProcessingAShardFunction` is now being processing
            if (offsetShardLevelUnDoneNumber[i] == 0) {
                doAfterProcessingAShardFunction = i;
                offsetShardLevelUnDoneNumber[i] = shardLevelState_someThreadsIsProcessingAfterProcessingShardFunc;
                break;
            } else if (offsetShardLevelUnDoneNumber[i] == shardLevelState_afterProcessingFuncIsDone) {
                for (int j = 0; j < offsetQueue_Len(offsets); j++) {
                    if (offsets->list[j]->mainAxis == i && offsets->list[j]->crossAxis == i) {
                        offsetStates[j] = offsetState_waitingIntraPropagation;
                    }
                }
                offsetShardLevelUnDoneNumber[i] = shardLevelState_done;
            }
        }

        for (int i = 0; i < offsetQueue_Len(offsets); i++) {
            if (offsetStates[i] == offsetState_waiting) {
                if (offsets->list[i]->mainAxis <= offsets->list[i]->crossAxis) {
                    // process the grid that cannot be used to compute future value
                    offID = i;
                    offsetStates[i] = offsetState_beProcessed;
                    break;
                } else {
                    bool ok = true;
                    for (uint32_t j = 0; j <= offsets->list[i]->crossAxis; j++) {
                        ok = ok && (offsetShardLevelUnDoneNumber[j] == shardLevelState_afterProcessingFuncIsDone || offsetShardLevelUnDoneNumber[j] == shardLevelState_done);
                    }
                    if (ok) {
                        offID = i;
                        offsetStates[i] = offsetState_beProcessed;
                        break;
                    }
                }
            } else if (offsetStates[i] == offsetState_waitingIntraPropagation) {
                offID = i;
                offsetStates[i] = offsetState_beProcessed;
                offIDisForIntraPropagation = true;
                break;
            }
        }

        pthread_mutex_unlock(&streamer->lock);

        if (offID == -1 && doAfterProcessingAShardFunction == -1) {
            break;
        }

        if (doAfterProcessingAShardFunction >= 0) {
            // printf("do callback = %d\n", doAfterProcessingAShardFunction);
            if (args->afterProcessingAShard) {
                uint32_t vertexIDBegin, vertexIDEnd;
                util_GetPartitionRange(g->Vertices, g->Partitions, doAfterProcessingAShardFunction, &vertexIDBegin, &vertexIDEnd);
                // [vertexIDBegin, vertexIDEnd)
                args->afterProcessingAShard(vertexIDBegin, vertexIDEnd, args->channel);
            }

            // register that `doAfterProcessingAShardFunction` is done
            pthread_mutex_lock(&streamer->lock);
            if (streamer->intraPropagation) {
                offsetShardLevelUnDoneNumber[doAfterProcessingAShardFunction] = shardLevelState_afterProcessingFuncIsDone;
            } else {
                offsetShardLevelUnDoneNumber[doAfterProcessingAShardFunction] = shardLevelState_done;
            }
            pthread_mutex_unlock(&streamer->lock);
        }

        if (offID >= 0) {
            Offset* off = offsets->list[offID];
            // printf("do offset [%d][%d] (id=%d) (intra=%s)\n", off->mainAxis, off->crossAxis, off->offsetID, offIDisForIntraPropagation ? "true" : "false");

            if (!args->scheduler || args->scheduler(off, args->channel)) {
                if (off->cached) {
                    if (off->length > 0) {
                        if (offIDisForIntraPropagation) {
                            args->forEachGridCanIntraPropagation(off, off->cached, off->length, args->channel);
                        } else {
                            args->forEachGrid(off, off->cached, off->length, args->channel);
                        }
                    }
                } else {
                    int n = pread(streamer->fd, buffer, off->length, off->offset);
                    assert(n >= 0);
                    if (n > 0) {
                        args->forEachGrid(off, buffer, n, args->channel);
                    }
                }
            }

            pthread_mutex_lock(&streamer->lock);
            if (!offIDisForIntraPropagation) {
                offsetShardLevelUnDoneNumber[off->mainAxis]--;
            } else {
                offsetShardLevelUnDoneNumber2[off->mainAxis]--;
            }
            pthread_mutex_unlock(&streamer->lock);
        }
    }
    return NULL;
}

void* forEachSecondaryGrid(void* receiver) {
    PrimaryGridArgs* args = receiver;
    PrimaryGridStreamer* streamer = args->streamer;

    void* buffer = streamer->bufferInHeap + config.IOSIZE * args->tid;

    Offset* off = NULL;
    pthread_mutex_lock(&streamer->lock);
    off = offsetQueue_Read(&streamer->offsets);
    pthread_mutex_unlock(&streamer->lock);

    for (; off;) {
        if ((streamer->intraPropagation && off->mainAxis < off->crossAxis) || (!streamer->intraPropagation && off->mainAxis <= off->crossAxis)) {
            if (!args->scheduler || args->scheduler(off, args->channel)) {
                // printf("do offset [%d][%d] (id=%d)\n", off->mainAxis, off->crossAxis, off->offsetID);
                if (off->cached) {
                    if (off->length > 0) {
                        args->forEachGrid(off, off->cached, off->length, args->channel);
                    }
                } else {
                    int n = pread(streamer->fd, buffer, off->length, off->offset);
                    assert(n >= 0);
                    if (n > 0) {
                        args->forEachGrid(off, buffer, n, args->channel);
                    }
                }
            }
        }
        pthread_mutex_lock(&streamer->lock);
        off = offsetQueue_Read(&streamer->offsets);
        pthread_mutex_unlock(&streamer->lock);
    }
    return NULL;
}

// ------------------------------ STRATEGY1 ------------------------------

void* forEachGrid(void*);

typedef struct {
    pthread_mutex_t lock;
    OffsetQueue offsets;
    int fd;
    const Graph* g;
    int threads;
    pthread_t* threadList;
    void* bufferInHeap;
    // mmap edge weight file
    int edgeWeightFd;
    void* edgeWeight;
} GridStreamer;

extern inline GridStreamer* streamer_NewGridStreamer(const Graph* g, Orient orientation, int threads) {
    GridStreamer* streamer = calloc(1, sizeof(GridStreamer));
    streamer->g = g;

    switch (g->compressScheme) {
        case Compress_None:
            getOffset(&streamer->offsets, g, orientation);
            break;
        case Compress_VarLen3:
            getOffsetVarLenIntVer3(&streamer->offsets, g, orientation);
            break;
        case Compress_Simple8b2:
            getOffsetSimple8b2(&streamer->offsets, g, orientation);
            break;
        default:
            assert(false);
    }

    streamer->fd = graph_openEdgesFile(g, orientation);  // open fd in this function
    if (g->SizeOfEdgeWeight) {
        char* weightFileFn = util_JoinPath(g->dataDirectory, orientation == DestinationOrient ? "col-weight" : "row-weight");
        streamer->edgeWeightFd = open(weightFileFn, O_RDONLY, 0);
        assert(streamer->edgeWeightFd != -1);
        streamer->edgeWeight = mmap(NULL, g->Edges * g->SizeOfEdgeWeight, PROT_READ, MAP_PRIVATE, streamer->edgeWeightFd, 0);
        assert(streamer->edgeWeight != MAP_FAILED);
        free(weightFileFn);
    } else {
        streamer->edgeWeight = NULL;
    }

    pthread_mutex_init(&streamer->lock, NULL);
    streamer->threads = threads;
    streamer->threadList = calloc(threads, sizeof(pthread_t));
    streamer->bufferInHeap = malloc(config.IOSIZE * threads);
    assert(streamer->bufferInHeap);
    return streamer;
}

extern inline void streamer_FreeGridStreamer(GridStreamer* streamer) {
    pthread_mutex_destroy(&streamer->lock);
    offsetQueue_Free(&streamer->offsets);
    close(streamer->fd);
    if (streamer->edgeWeight) {
        munmap(streamer->edgeWeight, streamer->g->Edges * streamer->g->SizeOfEdgeWeight);
        close(streamer->edgeWeightFd);
    }
    free(streamer->threadList);
    free(streamer->bufferInHeap);
}

typedef struct {
    int tid;
    void* channel;
    GridStreamer* streamer;
    bool (*scheduler)(const Offset* off, void* channel);
    void (*fg)(const Offset* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel);
} GridArgs;

extern inline void streamer_ForEachGrid(GridStreamer* streamer,
                                        bool scheduler(const Offset* off, void* channel),
                                        void fg(const Offset* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel),
                                        void* channel) {
    offsetQueue_StartRead(&streamer->offsets);
    GridArgs* channelSenderList = calloc(streamer->threads, sizeof(GridArgs));
    for (int i = 0; i < streamer->threads; i++) {
        GridArgs* channelSender = channelSenderList + i;
        channelSender->tid = i;
        channelSender->channel = channel;
        channelSender->streamer = streamer;
        channelSender->scheduler = scheduler;
        channelSender->fg = fg;
        switch (streamer->g->compressScheme) {
            case Compress_None:
                printf("@deprecated\n");
                assert(false);
                break;
            case Compress_VarLen3:
            case Compress_Simple8b2:
                pthread_create(streamer->threadList + i, NULL, forEachGrid, channelSender);
                break;
            default:
                assert(false);
                break;
        }
    }

    for (int i = 0; i < streamer->threads; i++) {
        pthread_join(streamer->threadList[i], NULL);
    }

    free(channelSenderList);
}

void* forEachGrid(void* receiver) {
    GridArgs* args = receiver;
    GridStreamer* streamer = args->streamer;
    void* buffer = streamer->bufferInHeap + config.IOSIZE * args->tid;

    Offset* off = NULL;
    pthread_mutex_lock(&streamer->lock);
    off = offsetQueue_Read(&streamer->offsets);
    pthread_mutex_unlock(&streamer->lock);

    while (off) {
        if (!args->scheduler || args->scheduler(off, args->channel)) {
            int n = pread(streamer->fd, buffer, off->length, off->offset);
            assert(n >= 0);
            if (n > 0) {
                if (streamer->edgeWeight) {
                    args->fg(off, buffer, n, streamer->edgeWeight + off->edgeWeightOffset, args->channel);
                } else {
                    args->fg(off, buffer, n, NULL, args->channel);
                }
            }
        }

        pthread_mutex_lock(&streamer->lock);
        off = offsetQueue_Read(&streamer->offsets);
        pthread_mutex_unlock(&streamer->lock);
    }
    return NULL;
}

// ------------------------------ STRATEGY3 ------------------------------

typedef struct {
    OffsetVQueue offsets;
    int fd;
    const Graph* g;
    Vector* inDegree;
    Vector* outDegree;
    pthread_mutex_t lock;
    int threads;
    pthread_t* threadList;
    void* bufferInHeap;
    // mmap weight edge file
    int edgeWeightFd;
    void* edgeWeight;
} VertexStreamer;

extern inline VertexStreamer* streamer_NewVertexStreamer(Graph* g, Vector* inDegree, Vector* outDegree, int threads) {
    VertexStreamer* streamer = calloc(1, sizeof(VertexStreamer));
    assert(streamer);

    streamer->g = g;
    streamer->inDegree = inDegree;
    streamer->outDegree = outDegree;
    streamer->threads = threads;
    offsetVQueue_Init(&streamer->offsets);

    char* vertexOffsetFn = util_JoinPath(g->dataDirectory, "vertex-compressed-offset");
    FILE* f = fopen(vertexOffsetFn, "rb");
    assert(f);
    free(vertexOffsetFn);

    struct __attribute__((__packed__)) {
        uint32_t startVertexID;
        uint32_t numOfPacked;
        uint64_t start;
        uint64_t len;
    } buffer;

    uint64_t edgesAccumulator = 0;
    OffsetV* preOff = NULL;
    int k = 0;
    for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
        OffsetV* off = calloc(1, sizeof(OffsetV));
        assert(off);
        off->length = buffer.len;
        off->edgeWeightOffset = edgesAccumulator;
        off->offset = buffer.start;
        off->startVertexID = buffer.startVertexID;
        off->endVertexID = g->Vertices - 1;
        if (preOff) {
            preOff->endVertexID = buffer.startVertexID - 1;
        }
        preOff = off;
        off->numOfPacked = buffer.numOfPacked;
        off->offsetID = k;
        offsetVQueue_Enqueue(&streamer->offsets, off);
        k++;
        edgesAccumulator += buffer.numOfPacked * g->SizeOfEdgeWeight;
    }
    fclose(f);

    char* streamFn = util_JoinPath(g->dataDirectory, "vertex-compressed");
    streamer->fd = open(streamFn, O_RDONLY);
    assert(streamer->fd != -1);
    free(streamFn);

    pthread_mutex_init(&streamer->lock, NULL);
    streamer->threadList = calloc(threads, sizeof(pthread_t));
    streamer->bufferInHeap = memalign(config.PAGESIZE, config.IOSIZE * threads);
    assert(streamer->bufferInHeap);

    if (g->SizeOfEdgeWeight) {
        char* weightFileFn = util_JoinPath(g->dataDirectory, "vertex-centric-edge-weight");
        streamer->edgeWeightFd = open(weightFileFn, O_RDONLY, 0);
        assert(streamer->edgeWeightFd != -1);
        streamer->edgeWeight = mmap(NULL, g->Edges * g->SizeOfEdgeWeight * 2, PROT_READ, MAP_PRIVATE, streamer->edgeWeightFd, 0);
        assert(streamer->edgeWeight != MAP_FAILED);
        free(weightFileFn);
    } else {
        streamer->edgeWeight = NULL;
    }

    return streamer;
}

extern inline void streamer_FreeVertexStreamer(VertexStreamer* streamer) {
    free(streamer->threadList);
    pthread_mutex_destroy(&streamer->lock);
    offsetVQueue_Free(&streamer->offsets);
    close(streamer->fd);
    free(streamer->bufferInHeap);
    if (streamer->edgeWeight) {
        munmap(streamer->edgeWeight, streamer->g->Edges * streamer->g->SizeOfEdgeWeight * 2);
        close(streamer->edgeWeightFd);
    }
}

typedef struct {
    int tid;
    VertexStreamer* streamer;
    void* channel;  // user defined channel
    bool (*scheduler)(const OffsetV* off, void* channel);
    void (*fv)(uint32_t vertex, uint32_t* vertexList, int inEdgesLen, int outEdgesLen, const void* edgeWeightList, void* channel);
} VertexStreamerGridArgs;

void* forEachVertexShard(void*);

extern inline void streamer_ForVertexShard(VertexStreamer* restrict streamer,
                                           bool scheduler(const OffsetV* off, void* channel),
                                           void (*fv)(uint32_t vertex, uint32_t* vertexList, int inEdgesLen, int outEdgesLen, const void* edgeWeightList, void* channel),
                                           void* channel) {
    offsetVQueue_StartRead(&streamer->offsets);
    VertexStreamerGridArgs* channelSenderList = calloc(streamer->threads, sizeof(VertexStreamerGridArgs));
    for (int i = 0; i < streamer->threads; i++) {
        VertexStreamerGridArgs* channelSender = channelSenderList + i;
        channelSender->tid = i;
        channelSender->channel = channel;
        channelSender->streamer = streamer;
        channelSender->scheduler = scheduler;
        channelSender->fv = fv;
        pthread_create(streamer->threadList + i, NULL, forEachVertexShard, channelSender);
    }

    for (int i = 0; i < streamer->threads; i++) {
        pthread_join(streamer->threadList[i], NULL);
    }
    free(channelSenderList);
}

void* forEachVertexShard(void* receiver) {
    VertexStreamerGridArgs* args = receiver;
    VertexStreamer* streamer = args->streamer;
    void* buffer = streamer->bufferInHeap + config.IOSIZE * args->tid;
    CircularQueue* q = NewCircularQueue(1024);

    OffsetV* off = NULL;
    pthread_mutex_lock(&streamer->lock);
    off = offsetVQueue_Read(&streamer->offsets);
    pthread_mutex_unlock(&streamer->lock);

    while (off) {
        if (!args->scheduler || args->scheduler(off, args->channel)) {
            int n = pread(streamer->fd, buffer, off->length, off->offset);
            if (n > 0) {
                // unpacked data
                uint32_t v = (uint32_t)off->startVertexID;
                int inEdges = (int)vector_GetUint32(streamer->inDegree, v);
                int outEdges = (int)vector_GetUint32(streamer->outDegree, v);
                uint32_t decoded[256];
                uint32_t delta = 0;
                uint64_t* compressedData = buffer;
                circularQueue_Reset(q);

                void* edgeWeightList = streamer->edgeWeight + off->edgeWeightOffset;

                for (uint32_t m = off->numOfPacked; m > 0;) {
                    int unpacked = Simple8bDecode(decoded, *compressedData);
                    compressedData++;
                    m -= unpacked;
                    // producer
                    for (int j = 0; j < unpacked; j++) {
                        delta = delta ^ decoded[j];
                        circularQueue_EnQueue(q, delta);
                    }
                    // consumer
                    while (q->len >= inEdges + outEdges) {
                        uint32_t* vertexList = NULL;
                        bool needFree = false;
                        if (q->head + inEdges + outEdges < q->cap) {
                            vertexList = q->list + q->head;
                            circularQueue_DecreaseLen(q, q->len - inEdges - outEdges);
                        } else {
                            vertexList = malloc(sizeof(uint32_t) * (inEdges + outEdges));
                            needFree = true;
                            for (int i = 0; i < inEdges + outEdges; i++) {
                                vertexList[i] = circularQueue_DeQueue(q);
                            }
                        }

                        args->fv(v, vertexList, inEdges, outEdges, edgeWeightList, args->channel);
                        edgeWeightList += (inEdges + outEdges) * streamer->g->SizeOfEdgeWeight;

                        if (needFree) {
                            free(vertexList);
                        }

                        // consumer next
                        v++;
                        if (v > off->endVertexID) break;
                        inEdges = vector_GetUint32(streamer->inDegree, v);
                        outEdges = vector_GetUint32(streamer->outDegree, v);
                    }
                }
            }
        }

        pthread_mutex_lock(&streamer->lock);
        off = offsetVQueue_Read(&streamer->offsets);
        pthread_mutex_unlock(&streamer->lock);
    }

    circularQueue_Free(q);
    free(q);

    return NULL;
}

//  ------------------------------ USED FOR DECODING COMPRESSED STREAM ------------------------------
void simple8bDecodeEdgeStream(const uint64_t* compressedEdgeList, int compressedEdgeListLen,
                              void (*fe)(const Edge* eList, int eLen, void* channel), void* channel) {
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
    Edge eList[eCap];
    int eLen = 0;
    double cost = .0;
    for (int i = 0; i < compressedEdgeListLen; i++) {
        double start = time_Now();
        int unpacked = Simple8bDecode(decodedReceiver, compressedEdgeList[i]);
        cost += time_Since(start);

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

    // show the uncompressed time
    // printf("cost: %lf\n", cost);

    if (eLen) {
        fe(eList, eLen, channel);
        eLen = 0;
    }
}

void simple8bDecodeWeightedEdgeStream(const uint64_t* compressedEdgeList, int compressedEdgeListLen, const void* edgeWeightList, size_t sizeOfEdgeWeight,
                                      void (*fe)(const WeightedEdge* eList, int eLen, void* channel), void* channel) {
    uint32_t u = 0;
    uint32_t v = 0;
    int unpackedU = 0;
    int unpackedV = 0;
    uint64_t weightedEdgeOffset = 0;

    // 這裡的 queue 不會可能會超過 240
    // 且 enqueue 後一定會 dequeue 到 empty 才會觸發下一次 enqueue
    uint32_t decodedReceiver[256];
    uint32_t wq[256];
    int wqLeft = 0;
    int wqLen = 0;
    uint32_t* uList;
    uint32_t* vList;

    const int eCap = 2048;
    WeightedEdge eList[eCap];
    int eLen = 0;
    for (int i = 0; i < compressedEdgeListLen; i++) {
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
            eList[eLen].W = edgeWeightList + weightedEdgeOffset;
            eLen++;
            weightedEdgeOffset += sizeOfEdgeWeight;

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
}