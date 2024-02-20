#include "graph.h"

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

#include "circular_queue.h"
#include "config.h"
// #include "offset.h"
// #include "offset_v.h"
#include "simple8b.h"
#include "stack.h"
#include "time.h"
#include "util.h"
#include "vector.h"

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
extern inline void graph_init(graph_t* restrict g, const char* restrict dir, compression_scheme_t compressScheme) {
    size_t sizeOfEdgeWeight;
    uint32_t vertices, partitions;
    uint64_t edges;

    // open meta file
    // read metadata from dir/meta
    char* metaFn = util_join_path(dir, "meta");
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
    g->dataDirectory = calloc(strlen(dir) + 1, sizeof(char));
    strcpy(g->dataDirectory, dir);
    g->Vertices = vertices;
    g->Edges = edges;
    g->SizeOfEdgeWeight = sizeOfEdgeWeight;
    g->Partitions = partitions;
    g->compressScheme = compressScheme;
    return;
}

extern inline void graph_destroy(graph_t* restrict g) {
    free(g->dataDirectory);
}

extern inline uint32_t graph_get_partition_id(const graph_t* restrict g, uint32_t vertexID) {
    return util_get_partition_id(g->Vertices, g->Partitions, vertexID);
}

extern inline void graph_get_indegree(const graph_t* restrict g, vector_t* restrict indegree) {
    vector_init(indegree, "", true, g->Vertices, sizeof(uint32_t));
    char* inDegreeFn = util_join_path(g->dataDirectory, "in-degree.vector4");
    vector_mmap_file_to_mem(indegree, inDegreeFn);
    free(inDegreeFn);
}

extern inline void graph_get_outdegree(const graph_t* restrict g, vector_t* restrict outdegree) {
    vector_init(outdegree, "", true, g->Vertices, sizeof(uint32_t));
    char* outDegreeFn = util_join_path(g->dataDirectory, "out-degree.vector4");
    vector_mmap_file_to_mem(outdegree, outDegreeFn);
    free(outDegreeFn);
}

extern inline void graph_get_old_vertex_id_to_new_vertex_id(const graph_t* restrict g, vector_t* restrict otn) {
    vector_init(otn, "", true, g->Vertices, sizeof(uint32_t));
    char* fn = util_join_path(g->dataDirectory, "otn.vector4");
    vector_mmap_file_to_mem(otn, fn);
    free(fn);
}

extern inline void graph_get_new_vertex_id_to_old_vertex_id(const graph_t* restrict g, vector_t* restrict nto) {
    vector_init(nto, "", true, g->Vertices, sizeof(uint32_t));
    char* fn = util_join_path(g->dataDirectory, "nto.vector4");
    vector_mmap_file_to_mem(nto, fn);
    free(fn);
}

static inline void getOffsetSimple8b2(stack_t* stack, const graph_t* restrict g, orientation_t orientation) {
    char* input = util_join_path(g->dataDirectory, orientation == DestinationOrient ? "col-offset-simple8b" : "row-offset-simple8b");
    FILE* f = fopen(input, "rb");
    assert(f);
    free(input);

    struct __attribute__((__packed__)) {
        uint32_t mainAxis;
        uint32_t crossAxis;
        uint64_t length;
        uint64_t edges;
    } buffer;

    stack_init(stack, 256, sizeof(offset_t));

    int k = 0;
    uint64_t offsetAccumulator = 0;
    uint64_t edgesAccumulator = 0;

    offset_t off;
    for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
        off.offset = offsetAccumulator;
        off.edgeWeightOffset = edgesAccumulator;
        off.length = buffer.length;
        off.mainAxis = buffer.mainAxis;
        off.crossAxis = buffer.crossAxis;
        off.offsetID = k;
        off.priority = 0;
        off.cached = NULL;
        stack_push(stack, &off);

        offsetAccumulator += buffer.length;
        edgesAccumulator += buffer.edges * g->SizeOfEdgeWeight;
        k++;
    }

    fclose(f);
}

static inline int graph_openEdgesFile(const graph_t* restrict g, orientation_t orientation) {
    char* input;
    if (g->compressScheme == Compress_None) {
        switch (orientation) {
            case DestinationOrient:
                input = util_join_path(g->dataDirectory, "column");
                break;
            case SourceOrient:
                input = util_join_path(g->dataDirectory, "row");
                break;
            default:
                assert(false);
        }
    } else if (g->compressScheme == Compress_VarLen3) {
        switch (orientation) {
            case DestinationOrient:
                input = util_join_path(g->dataDirectory, "col-compressed-varlen3");
                break;
            case SourceOrient:
                input = util_join_path(g->dataDirectory, "row-compressed-varlen3");
                break;
            default:
                assert(false);
        }
    } else if (g->compressScheme == Compress_Simple8b2) {
        switch (orientation) {
            case DestinationOrient:
                input = util_join_path(g->dataDirectory, "col-simple8b");
                break;
            case SourceOrient:
                input = util_join_path(g->dataDirectory, "row-simple8b");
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

extern inline void advanced_streamer_init(advanced_streamer_t* restrict streamer,
                                          graph_t* g,
                                          orientation_t orientation,
                                          int threads,
                                          uint64_t cacheMemory) {
    streamer->g = g;

    if (g->compressScheme == Compress_Simple8b2) {
        stack_init(&streamer->offsets, 256, sizeof(offset_t));
        getOffsetSimple8b2(&streamer->offsets, g, orientation);
    } else {
        printf("NOT SUPPORT\n");
        assert(false);
    }

    streamer->fd = graph_openEdgesFile(g, orientation);  // open fd in this function
    pthread_mutex_init(&streamer->lock, NULL);
    streamer->offsetStates = calloc(streamer->offsets.len, sizeof(offsetStateFlag));
    streamer->offsetShardLevelUnDoneNumber = calloc(g->Partitions, sizeof(int));
    streamer->offsetShardLevelUnDoneNumber2 = calloc(g->Partitions, sizeof(int));
    streamer->threads = threads;
    streamer->threadList = calloc(threads, sizeof(pthread_t));
    streamer->bufferInHeap = memalign(config.PAGESIZE, config.IOSIZE * threads);
    assert(streamer->bufferInHeap);

    uint64_t atMostCachedBytes = 0;
    uint64_t theSpaceForUsingIntraPartition = 0;

    // compute the storage of secondary edges we real need
    for (int i = 0; i < streamer->offsets.len; i++) {
        offset_t* off = stack_read(&streamer->offsets, i);
        if (off->mainAxis <= off->crossAxis) {
            atMostCachedBytes += off->length;
        }
        if (off->mainAxis == off->crossAxis) {
            theSpaceForUsingIntraPartition += off->length;
        }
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
        for (int j = 0; j < streamer->offsets.len && i < cacheMemory; j++) {
            offset_t* off = stack_read(&streamer->offsets, j);
            if (off->mainAxis == off->crossAxis) {
                int n = pread(streamer->fd, streamer->cachedBlock + i, off->length, off->offset);
                assert(n == off->length);
                off->cached = streamer->cachedBlock + i;
                i += off->length;
            }
        }

        // load secondary edges to cachedBlock
        for (int j = 0; j < streamer->offsets.len && i < cacheMemory; j++) {
            offset_t* off = stack_read(&streamer->offsets, j);
            if (off->mainAxis < off->crossAxis) {
                int n = pread(streamer->fd, streamer->cachedBlock + i, off->length, off->offset);
                assert(n == off->length);
                off->cached = streamer->cachedBlock + i;
                i += off->length;
            }
        }
    } else {
        // load secondary edges to cachedBlock
        for (int j = 0; j < streamer->offsets.len && i < cacheMemory; j++) {
            offset_t* off = stack_read(&streamer->offsets, j);
            if (off->mainAxis <= off->crossAxis) {
                int n = pread(streamer->fd, streamer->cachedBlock + i, off->length, off->offset);
                assert(n == off->length);
                off->cached = streamer->cachedBlock + i;
                i += off->length;
            }
        }
    }
}

extern inline void advanced_streamer_destroy(advanced_streamer_t* restrict streamer) {
    pthread_mutex_destroy(&streamer->lock);
    stack_destroy(&streamer->offsets);
    close(streamer->fd);
    free(streamer->offsetStates);
    free(streamer->offsetShardLevelUnDoneNumber);
    free(streamer->offsetShardLevelUnDoneNumber2);
    free(streamer->threadList);
    free(streamer->bufferInHeap);
    free(streamer->cachedBlock);
}

typedef struct advance_grid_args_t {
    int tid;
    advanced_streamer_t* streamer;
    void* channel;  // user defined channel
    bool (*scheduler)(const offset_t* off, void* channel);
    void (*forEachGrid)(const offset_t* off, const void* edgeList, int edgeListLen, void* channel);
    void (*forEachGridCanIntraPropagation)(const offset_t* off, const void* edgeList, int edgeListLen, void* channel);
    void (*afterProcessingAShard)(uint32_t vertexIDBegin, uint32_t vertexIDEnd, void* channel);
} advance_grid_args_t;

// only support destination orientation
extern inline void advanced_streamer_foreach_primary(advanced_streamer_t* restrict streamer,
                                                     bool scheduler(const offset_t* off, void* channel),
                                                     void forEachGrid(const offset_t* off, const void* edgeList, int edgeListLen, void* channel),
                                                     void forEachGridCanIntraPropagation(const offset_t* off, const void* edgeList, int edgeListLen, void* channel),
                                                     void afterProcessingAShard(uint32_t vertexIDBegin, uint32_t vertexIDEnd, void* channel),
                                                     void* channel) {
    for (uint32_t i = 0; i < streamer->g->Partitions; i++) {
        streamer->offsetShardLevelUnDoneNumber[i] = 0;
        streamer->offsetShardLevelUnDoneNumber2[i] = 0;
    }
    for (int i = 0; i < streamer->offsets.len; i++) {
        offset_t* off = stack_read(&streamer->offsets, i);
        streamer->offsetStates[i] = offsetState_waiting;
        streamer->offsetShardLevelUnDoneNumber[off->mainAxis]++;
        if (streamer->intraPropagation) {
            if (off->mainAxis == off->crossAxis) {
                streamer->offsetShardLevelUnDoneNumber2[off->mainAxis]++;
            }
        }
    }

    advance_grid_args_t* channelSenderList = calloc(streamer->threads, sizeof(advance_grid_args_t));
    for (int i = 0; i < streamer->threads; i++) {
        advance_grid_args_t* channelSender = channelSenderList + i;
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

extern inline void advanced_streamer_foreach_secondary(advanced_streamer_t* restrict streamer,
                                                       bool scheduler(const offset_t* off, void* channel),
                                                       void forEachGrid(const offset_t* off, const void* edgeList, int edgeListLen, void* channel),
                                                       void* channel) {
    streamer->offsetsReadAt = 0;
    advance_grid_args_t* channelSenderList = calloc(streamer->threads, sizeof(advance_grid_args_t));
    for (int i = 0; i < streamer->threads; i++) {
        advance_grid_args_t* channelSender = channelSenderList + i;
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
    advance_grid_args_t* args = receiver;
    advanced_streamer_t* streamer = args->streamer;
    const graph_t* g = args->streamer->g;
    const stack_t* offsets = &streamer->offsets;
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
                for (int j = 0; j < offsets->len; j++) {
                    offset_t* off = stack_read(offsets, j);
                    if (off->mainAxis == i && off->crossAxis == i) {
                        offsetStates[j] = offsetState_waitingIntraPropagation;
                    }
                }
                offsetShardLevelUnDoneNumber[i] = shardLevelState_done;
            }
        }

        for (int i = 0; i < offsets->len; i++) {
            if (offsetStates[i] == offsetState_waiting) {
                offset_t* off = stack_read(offsets, i);
                if (off->mainAxis <= off->crossAxis) {
                    // process the grid that cannot be used to compute future value
                    offID = i;
                    offsetStates[i] = offsetState_beProcessed;
                    break;
                } else {
                    bool ok = true;
                    for (uint32_t j = 0; j <= off->crossAxis; j++) {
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
                util_get_partition_range(g->Vertices, g->Partitions, doAfterProcessingAShardFunction, &vertexIDBegin, &vertexIDEnd);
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
            offset_t* off = stack_read(offsets, offID);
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
                    assert(n == off->length);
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
    advance_grid_args_t* args = receiver;
    advanced_streamer_t* streamer = args->streamer;

    void* buffer = streamer->bufferInHeap + config.IOSIZE * args->tid;

    offset_t* off = NULL;
    pthread_mutex_lock(&streamer->lock);
    if (streamer->offsetsReadAt < streamer->offsets.len) {
        off = stack_read(&streamer->offsets, streamer->offsetsReadAt);
        streamer->offsetsReadAt++;
    } else {
        off = NULL;
    }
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
                    assert(n == off->length);
                    if (n > 0) {
                        args->forEachGrid(off, buffer, n, args->channel);
                    }
                }
            }
        }
        pthread_mutex_lock(&streamer->lock);
        if (streamer->offsetsReadAt < streamer->offsets.len) {
            off = stack_read(&streamer->offsets, streamer->offsetsReadAt);
            streamer->offsetsReadAt++;
        } else {
            off = NULL;
        }
        pthread_mutex_unlock(&streamer->lock);
    }
    return NULL;
}

// ------------------------------ STRATEGY1 ------------------------------

void* forEachGrid(void*);

extern inline void grid_streamer_init(grid_streamer_t* restrict streamer, const graph_t* g, orientation_t orientation, int threads) {
    streamer->g = g;

    switch (g->compressScheme) {
        case Compress_Simple8b2:
            getOffsetSimple8b2(&streamer->offsets, g, orientation);
            break;
        default:
            assert(false);
    }

    streamer->fd = graph_openEdgesFile(g, orientation);  // open fd in this function
    if (g->SizeOfEdgeWeight) {
        char* weightFileFn = util_join_path(g->dataDirectory, orientation == DestinationOrient ? "col-weight" : "row-weight");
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
    return;
}

extern inline void grid_streamer_destroy(grid_streamer_t* restrict streamer) {
    pthread_mutex_destroy(&streamer->lock);
    stack_destroy(&streamer->offsets);
    close(streamer->fd);
    if (streamer->edgeWeight) {
        munmap(streamer->edgeWeight, streamer->g->Edges * streamer->g->SizeOfEdgeWeight);
        close(streamer->edgeWeightFd);
    }
    free(streamer->threadList);
    free(streamer->bufferInHeap);
}

static inline int sort_priority_compare(const void* a, const void* b) {
    const offset_t* s = a;
    const offset_t* t = b;
    if (s->priority == t->priority) {
        return s->offsetID - t->offsetID;
    }
    return t->priority - s->priority;
}

extern inline void grid_streamer_sort_offsets_by_priority(grid_streamer_t* restrict streamer) {
    stack_sort(&streamer->offsets, sort_priority_compare);
}

typedef struct grid_args_t {
    int tid;
    void* channel;
    grid_streamer_t* streamer;
    bool (*scheduler)(const offset_t* off, void* channel);
    int (*fg)(const offset_t* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel);
} grid_args_t;

extern inline void grid_streamer_foreach(grid_streamer_t* streamer,
                                         bool scheduler(const offset_t* off, void* channel),
                                         int fg(const offset_t* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel),
                                         void* channel) {
    streamer->offsetsReadAt = 0;
    grid_args_t* channelSenderList = calloc(streamer->threads, sizeof(grid_args_t));
    for (int i = 0; i < streamer->threads; i++) {
        grid_args_t* channelSender = channelSenderList + i;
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
    grid_args_t* args = receiver;
    grid_streamer_t* streamer = args->streamer;
    void* buffer = streamer->bufferInHeap + config.IOSIZE * args->tid;

    offset_t* off = NULL;
    pthread_mutex_lock(&streamer->lock);
    if (streamer->offsetsReadAt < streamer->offsets.len) {
        off = stack_read(&streamer->offsets, streamer->offsetsReadAt);
        streamer->offsetsReadAt++;
    } else {
        off = NULL;
    }
    pthread_mutex_unlock(&streamer->lock);

    while (off) {
        if (!args->scheduler || args->scheduler(off, args->channel)) {
            int n = pread(streamer->fd, buffer, off->length, off->offset);
            assert(n == off->length);
            if (n > 0) {
                if (streamer->edgeWeight) {
                    off->priority = args->fg(off, buffer, n, streamer->edgeWeight + off->edgeWeightOffset, args->channel);
                } else {
                    off->priority = args->fg(off, buffer, n, NULL, args->channel);
                }
            }
        }

        pthread_mutex_lock(&streamer->lock);
        if (streamer->offsetsReadAt < streamer->offsets.len) {
            off = stack_read(&streamer->offsets, streamer->offsetsReadAt);
            streamer->offsetsReadAt++;
        } else {
            off = NULL;
        }
        pthread_mutex_unlock(&streamer->lock);
    }
    return NULL;
}

// ------------------------------ STRATEGY3 ------------------------------
extern inline void vertex_streamer_init(vertex_streamer_t* streamer, graph_t* g, vector_t* inDegree, vector_t* outDegree, int threads) {
    streamer->g = g;
    streamer->inDegree = inDegree;
    streamer->outDegree = outDegree;
    streamer->threads = threads;
    stack_init(&streamer->offsets, 512, sizeof(OffsetV));

    char* vertexOffsetFn = util_join_path(g->dataDirectory, "vertex-compressed-offset");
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
    OffsetV off;
    int k = 0;
    for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
        off.length = buffer.len;
        off.edgeWeightOffset = edgesAccumulator;
        off.offset = buffer.start;
        off.startVertexID = buffer.startVertexID;
        off.endVertexID = g->Vertices - 1;
        off.numOfPacked = buffer.numOfPacked;
        off.offsetID = k;
        stack_push(&streamer->offsets, &off);
        k++;
        edgesAccumulator += buffer.numOfPacked * g->SizeOfEdgeWeight;
    }
    // adjust the member of startVertexID
    for (int i = 0; i < streamer->offsets.len - 1; i++) {
        OffsetV* current = stack_read(&streamer->offsets, i);
        const OffsetV* next = stack_read(&streamer->offsets, i + 1);
        current->endVertexID = next->startVertexID - 1;
    }
    fclose(f);

    char* streamFn = util_join_path(g->dataDirectory, "vertex-compressed");
    streamer->fd = open(streamFn, O_RDONLY);
    assert(streamer->fd != -1);
    free(streamFn);

    pthread_mutex_init(&streamer->lock, NULL);
    streamer->threadList = calloc(threads, sizeof(pthread_t));
    streamer->bufferInHeap = memalign(config.PAGESIZE, config.IOSIZE * threads);
    assert(streamer->bufferInHeap);

    if (g->SizeOfEdgeWeight) {
        char* weightFileFn = util_join_path(g->dataDirectory, "vertex-centric-edge-weight");
        streamer->edgeWeightFd = open(weightFileFn, O_RDONLY, 0);
        assert(streamer->edgeWeightFd != -1);
        streamer->edgeWeight = mmap(NULL, g->Edges * g->SizeOfEdgeWeight * 2, PROT_READ, MAP_PRIVATE, streamer->edgeWeightFd, 0);
        assert(streamer->edgeWeight != MAP_FAILED);
        free(weightFileFn);
    } else {
        streamer->edgeWeight = NULL;
    }
}

extern inline void vertex_streamer_destroy(vertex_streamer_t* streamer) {
    free(streamer->threadList);
    pthread_mutex_destroy(&streamer->lock);
    stack_destroy(&streamer->offsets);
    close(streamer->fd);
    free(streamer->bufferInHeap);
    if (streamer->edgeWeight) {
        munmap(streamer->edgeWeight, streamer->g->Edges * streamer->g->SizeOfEdgeWeight * 2);
        close(streamer->edgeWeightFd);
    }
}

extern inline void vertex_streamer_sort_offsets_by_priority(vertex_streamer_t* restrict streamer) {
    stack_sort(&streamer->offsets, sort_priority_compare);
}

typedef struct {
    int tid;
    vertex_streamer_t* streamer;
    void* channel;  // user defined channel
    bool (*scheduler)(const OffsetV* off, void* channel);
    void (*fv)(uint32_t vertex, const uint32_t* vertexList, int inEdgesLen, int outEdgesLen, const void* edgeWeightList, void* channel);
} vertex_streamer_grid_args_t;

void* forEachVertexShard(void*);

extern inline void vertex_streamer_foreach(vertex_streamer_t* restrict streamer,
                                           bool scheduler(const OffsetV* off, void* channel),
                                           void (*fv)(uint32_t vertex, const uint32_t* vertexList, int inEdgesLen, int outEdgesLen, const void* edgeWeightList, void* channel),
                                           void* channel) {
    streamer->offsetsReadAt = 0;
    vertex_streamer_grid_args_t* channelSenderList = calloc(streamer->threads, sizeof(vertex_streamer_grid_args_t));
    for (int i = 0; i < streamer->threads; i++) {
        vertex_streamer_grid_args_t* channelSender = channelSenderList + i;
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
    vertex_streamer_grid_args_t* args = receiver;
    vertex_streamer_t* streamer = args->streamer;
    void* buffer = streamer->bufferInHeap + config.IOSIZE * args->tid;
    circular_queue_t q;
    circular_queue_init(&q, 1024);

    OffsetV* off = NULL;
    pthread_mutex_lock(&streamer->lock);
    if (streamer->offsetsReadAt < streamer->offsets.len) {
        off = stack_read(&streamer->offsets, streamer->offsetsReadAt);
        streamer->offsetsReadAt++;
    } else {
        off = NULL;
    }
    pthread_mutex_unlock(&streamer->lock);

    while (off) {
        if (!args->scheduler || args->scheduler(off, args->channel)) {
            int n = pread(streamer->fd, buffer, off->length, off->offset);
            assert(n == off->length);
            if (n > 0) {
                // unpacked data
                uint32_t v = (uint32_t)off->startVertexID;
                int inEdges = (int)vector_get_uint32(streamer->inDegree, v);
                int outEdges = (int)vector_get_uint32(streamer->outDegree, v);
                uint32_t decoded[256];
                uint32_t delta = 0;
                uint64_t* compressedData = buffer;
                circular_queue_reset(&q);

                void* edgeWeightList = streamer->edgeWeight + off->edgeWeightOffset;

                for (uint32_t m = off->numOfPacked; m > 0;) {
                    int unpacked = simple8b_decode32(decoded, *compressedData);
                    compressedData++;
                    m -= unpacked;
                    // producer
                    for (int j = 0; j < unpacked; j++) {
                        delta = delta ^ decoded[j];
                        circular_queue_en(&q, delta);
                    }
                    // consumer
                    while (q.len >= inEdges + outEdges) {
                        uint32_t* vertexList = NULL;
                        bool needFree = false;
                        if (q.head + inEdges + outEdges < q.cap) {
                            vertexList = q.list + q.head;
                            circular_queue_decrease_len(&q, q.len - inEdges - outEdges);
                        } else {
                            vertexList = malloc(sizeof(uint32_t) * (inEdges + outEdges));
                            needFree = true;
                            for (int i = 0; i < inEdges + outEdges; i++) {
                                vertexList[i] = circular_queue_de(&q);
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
                        inEdges = vector_get_uint32(streamer->inDegree, v);
                        outEdges = vector_get_uint32(streamer->outDegree, v);
                    }
                }
            }
        }

        pthread_mutex_lock(&streamer->lock);
        if (streamer->offsetsReadAt < streamer->offsets.len) {
            off = stack_read(&streamer->offsets, streamer->offsetsReadAt);
            streamer->offsetsReadAt++;
        } else {
            off = NULL;
        }
        pthread_mutex_unlock(&streamer->lock);
    }

    circular_queue_destroy(&q);

    return NULL;
}

//  ------------------------------ USED FOR DECODING COMPRESSED STREAM ------------------------------
int simple8bDecodeEdgeStream(const uint64_t* compressedEdgeList, int compressedEdgeListLen,
                             int (*fe)(const edge_t* eList, int eLen, void* channel), void* channel) {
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
    edge_t eList[eCap];
    int eLen = 0;
    // double cost = .0;
    int accumulator = 0;
    for (int i = 0; i < compressedEdgeListLen; i++) {
        double start = time_now();
        int unpacked = simple8b_decode32(decodedReceiver, compressedEdgeList[i]);
        // cost += time_since(start);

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
                accumulator += fe(eList, eLen, channel);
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
        accumulator += fe(eList, eLen, channel);
        eLen = 0;
    }
    return accumulator;
}

int simple8bDecodeWeightedEdgeStream(const uint64_t* compressedEdgeList, int compressedEdgeListLen, const void* edgeWeightList, size_t sizeOfEdgeWeight,
                                     int (*fe)(const weighted_edge_t* eList, int eLen, void* channel), void* channel) {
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
    weighted_edge_t eList[eCap];
    int eLen = 0;
    int accumulator = 0;
    for (int i = 0; i < compressedEdgeListLen; i++) {
        int unpacked = simple8b_decode32(decodedReceiver, compressedEdgeList[i]);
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
                accumulator += fe(eList, eLen, channel);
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
        accumulator += fe(eList, eLen, channel);
        eLen = 0;
    }
    return accumulator;
}