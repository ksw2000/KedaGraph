#pragma once

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "stack.h"
#include "vector.h"

typedef struct edge_t {
    uint32_t U;
    uint32_t V;
} edge_t;

typedef struct weighted_edge_t {
    uint32_t U;
    uint32_t V;
    const void* W;
} weighted_edge_t;

typedef enum compression_scheme_t {
    Compress_None,
    Compress_VarLen3,
    Compress_Simple8b2,
} compression_scheme_t;

typedef struct graph_t {
    uint32_t Vertices;
    uint32_t Partitions;
    uint64_t Edges;
    size_t SizeOfEdgeWeight;
    char* dataDirectory;
    compression_scheme_t compressScheme;
} Graph;

typedef enum orientation {
    SourceOrient,
    DestinationOrient,
} orientation_t;

void graph_init(Graph* restrict g, const char* restrict dir, compression_scheme_t compressScheme);
void graph_destroy(Graph* restrict g);
uint32_t graph_GetPartitionID(const Graph* restrict g, uint32_t vertexID);

// -------------------------------- OFFSET -------------------------------
// offset for strategy1 & strategy2
typedef struct offset {
    uint64_t offset;            // to read the corresponding edge file
    uint64_t edgeWeightOffset;  // to read the corresponding weight file
    uint64_t length;
    // for selective scheduling
    uint32_t mainAxis;
    uint32_t crossAxis;
    int offsetID;
    int priority;
    void* cached;
} Offset;

// offset for strategy3
typedef struct offsetV {
    uint64_t offset;            // to read the corresponding edge file
    uint64_t edgeWeightOffset;  // to read the corresponding weight file
    size_t length;
    uint32_t startVertexID;
    uint32_t endVertexID;
    uint32_t numOfPacked;
    int offsetID;
} OffsetV;

// ------------------------------ STRATEGY1 ------------------------------
typedef struct grid_streamer_t {
    pthread_mutex_t lock;
    stack_t offsets;
    int offsetsReadAt;
    int fd;
    const Graph* g;
    int threads;
    pthread_t* threadList;
    void* bufferInHeap;
    // mmap edge weight file
    int edgeWeightFd;
    void* edgeWeight;
} grid_streamer_t;

void grid_streamer_init(grid_streamer_t* restrict streamer,
                        const Graph* g,
                        orientation_t orientation,
                        int threads);
void grid_streamer_destroy(grid_streamer_t* restrict streamer);
void grid_streamer_foreach(grid_streamer_t* streamer,
                           bool scheduler(const Offset* off, void* channel),
                           void fg(const Offset* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel),
                           void* channel);

// ------------------------------ STRATEGY2 ------------------------------
typedef int8_t offsetStateFlag;
typedef struct advanced_streamer_t {
    Graph* g;
    pthread_mutex_t lock;
    stack_t offsets;
    int offsetsReadAt;
    offsetStateFlag* offsetStates;
    int* offsetShardLevelUnDoneNumber;
    int* offsetShardLevelUnDoneNumber2;
    int fd;
    int threads;
    pthread_t* threadList;
    void* bufferInHeap;
    void* cachedBlock;
    bool intraPropagation;
} advanced_streamer_t;

void advanced_streamer_init(advanced_streamer_t* restrict streamer,
                            Graph* g,
                            orientation_t orientation,
                            int threads,
                            uint64_t cacheMemory);
void advanced_streamer_destroy(advanced_streamer_t* restrict streamer);
void advanced_streamer_foreach_primary(advanced_streamer_t* restrict streamer,
                                       bool scheduler(const Offset* off, void* channel),
                                       void forEachGrid(const Offset* off, const void* edgeList, int edgeListLen, void* channel),
                                       void forEachGridCanIntraPropagation(const Offset* off, const void* edgeList, int edgeListLen, void* channel),
                                       void afterProcessingAShard(uint32_t vertexIDBegin, uint32_t vertexIDEnd, void* channel),
                                       void* channel);
void advanced_streamer_foreach_secondary(advanced_streamer_t* restrict streamer,
                                         bool scheduler(const Offset* off, void* channel),
                                         void forEachGrid(const Offset* off, const void* edgeList, int edgeListLen, void* channel),
                                         void* channel);

// ------------------------------ STRATEGY3 ------------------------------
typedef struct vertex_streamer_t {
    stack_t offsets;
    int offsetsReadAt;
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
} vertex_streamer_t;

void vertex_streamer_init(vertex_streamer_t* streamer, Graph* g, Vector* inDegree, Vector* outDegree, int threads);
void vertex_streamer_destroy(vertex_streamer_t* streamer);
void vertex_streamer_foreach(vertex_streamer_t* restrict streamer,
                             bool scheduler(const OffsetV* off, void* channel),
                             void (*fv)(uint32_t vertex, const uint32_t* vertexList, int inEdgesLen, int outEdgesLen, const void* edgeWeightList, void* channel),
                             void* channel);

//  ------------------------------ USED FOR DECODING COMPRESSED STREAM ------------------------------
void simple8bDecodeEdgeStream(const uint64_t* compressedEdgeList, int compressedEdgeListLen,
                              void (*fe)(const edge_t* eList, int eLen, void* channel), void* channel);

void simple8bDecodeWeightedEdgeStream(const uint64_t* compressedEdgeList, int compressedEdgeListLen, const void* edgeWeightList, size_t sizeOfEdgeWeight,
                                      void (*fe)(const weighted_edge_t* eList, int eLen, void* channel), void* channel);