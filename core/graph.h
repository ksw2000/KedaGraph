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
} graph_t;

typedef enum orientation {
    SourceOrient,
    DestinationOrient,
} orientation_t;

void graph_init(graph_t* restrict g, const char* restrict dir, compression_scheme_t compressScheme);
void graph_destroy(graph_t* restrict g);
uint32_t graph_get_partition_id(const graph_t* restrict g, uint32_t vertexID);
void graph_get_indegree(const graph_t* restrict g, vector_t* restrict indegree);
void graph_get_outdegree(const graph_t* restrict g, vector_t* restrict outdegree);
void graph_get_old_vertex_id_to_new_vertex_id(const graph_t* restrict g, vector_t* restrict otn);
void graph_get_new_vertex_id_to_old_vertex_id(const graph_t* restrict g, vector_t* restrict nto);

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
} offset_t;

// offset for strategy3
typedef struct offsetV {
    uint64_t offset;            // to read the corresponding edge file
    uint64_t edgeWeightOffset;  // to read the corresponding weight file
    size_t length;
    uint32_t startVertexID;
    uint32_t endVertexID;
    uint32_t numOfPacked;
    int offsetID;
    // for scheduling
    int priority;
} OffsetV;

// ------------------------------ STRATEGY1 ------------------------------
typedef struct grid_streamer_t {
    pthread_mutex_t lock;
    stack_t offsets;
    int offsetsReadAt;
    int fd;
    const graph_t* g;
    int threads;
    pthread_t* threadList;
    void* bufferInHeap;
    // mmap edge weight file
    int edgeWeightFd;
    void* edgeWeight;
} grid_streamer_t;

void grid_streamer_init(grid_streamer_t* restrict streamer,
                        const graph_t* g,
                        orientation_t orientation,
                        int threads);
void grid_streamer_destroy(grid_streamer_t* restrict streamer);
void grid_streamer_foreach(grid_streamer_t* streamer,
                           bool scheduler(const offset_t* off, void* channel),
                           int fg(const offset_t* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel),
                           void* channel);
void grid_streamer_sort_offsets_by_priority(grid_streamer_t* restrict streamer);

// ------------------------------ STRATEGY2 ------------------------------
typedef int8_t offsetStateFlag;
typedef struct advanced_streamer_t {
    graph_t* g;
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
                            graph_t* g,
                            orientation_t orientation,
                            int threads,
                            uint64_t cacheMemory);
void advanced_streamer_destroy(advanced_streamer_t* restrict streamer);
void advanced_streamer_foreach_primary(advanced_streamer_t* restrict streamer,
                                       bool scheduler(const offset_t* off, void* channel),
                                       void forEachGrid(const offset_t* off, const void* edgeList, int edgeListLen, void* channel),
                                       void forEachGridCanIntraPropagation(const offset_t* off, const void* edgeList, int edgeListLen, void* channel),
                                       void afterProcessingAShard(uint32_t vertexIDBegin, uint32_t vertexIDEnd, void* channel),
                                       void* channel);
void advanced_streamer_foreach_secondary(advanced_streamer_t* restrict streamer,
                                         bool scheduler(const offset_t* off, void* channel),
                                         void forEachGrid(const offset_t* off, const void* edgeList, int edgeListLen, void* channel),
                                         void* channel);

// ------------------------------ STRATEGY3 ------------------------------
typedef struct vertex_streamer_t {
    stack_t offsets;
    int offsetsReadAt;
    int fd;
    const graph_t* g;
    vector_t* inDegree;
    vector_t* outDegree;
    pthread_mutex_t lock;
    int threads;
    pthread_t* threadList;
    void* bufferInHeap;
    // mmap weight edge file
    int edgeWeightFd;
    void* edgeWeight;
    // for scheduling
    int priority;
} vertex_streamer_t;

void vertex_streamer_init(vertex_streamer_t* streamer, graph_t* g, vector_t* inDegree, vector_t* outDegree, int threads);
void vertex_streamer_destroy(vertex_streamer_t* streamer);
void vertex_streamer_foreach(vertex_streamer_t* restrict streamer,
                             bool scheduler(const OffsetV* off, void* channel),
                             void (*fv)(uint32_t vertex, const uint32_t* vertexList, int inEdgesLen, int outEdgesLen, const void* edgeWeightList, void* channel),
                             void* channel);
void vertex_streamer_sort_offsets_by_priority(vertex_streamer_t* restrict streamer);

//  ------------------------------ USED FOR DECODING COMPRESSED STREAM ------------------------------
int simple8bDecodeEdgeStream(const uint64_t* compressedEdgeList, int compressedEdgeListLen,
                             int (*fe)(const edge_t* eList, int eLen, void* channel), void* channel);

int simple8bDecodeWeightedEdgeStream(const uint64_t* compressedEdgeList, int compressedEdgeListLen, const void* edgeWeightList, size_t sizeOfEdgeWeight,
                                     int (*fe)(const weighted_edge_t* eList, int eLen, void* channel), void* channel);