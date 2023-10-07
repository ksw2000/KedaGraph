#include <stdio.h>

#include "graph/graph.h"
#include "simple8b/decoding32.h"
#include "time/time.h"

const char* LiveJournal = "/home/inhpc/Documents/data/LiveJournal/";
const char* Twitter2010 = "/home/inhpc/Documents/data/Twitter2010/";
const char* LiveJournalHDD = "/mnt/7AE2D5D5E2D595AB/data/LiveJournal/";
const char* Twitter2010HDD = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010/";

static inline void feCountDegree(const Edge* eList, int eLen, const void* channel) {
    Vector* degree = (Vector*)channel;
    for (int i = 0; i < eLen; i++) {
        const Edge e = eList[i];
        vector_AtomicAddUint32(degree, e.U, 1);
    }
}

extern inline void fgCountDegree(const Offset* off, const void* rawEdgeList, int rawEdgeListLen, const void* channel) {
    simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, feCountDegree, channel);
};

typedef struct {
    Vector* restrict degree;
    Vector* restrict pagerank;
    Vector* restrict sum;
    Vector* restrict sumSecond;
    int shard;
    bool isLastIteration;
} PRChannel;

static inline void postProcessForEachShard(uint32_t vertexIDBegin, uint32_t vertexIDEnd, const void* channel) {
    const PRChannel* ch = channel;
    if (!ch->isLastIteration) {
        for (int j = vertexIDBegin; j <= vertexIDEnd; j++) {
            float sumJ = vector_GetFloat32(ch->sum, j);
            float degreeJ = (float)vector_GetUint32(ch->degree, j);
            vector_SetFloat32(ch->sum, j, (.15f + .85f * sumJ) / degreeJ);
        }
    }
}

static inline void feWithCrossProp(const Edge* eList, int eLen, const void* channel) {
    const PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const Edge e = eList[i];
        assert(e.U < e.V);
        // write_add(&sum[e.target], pagerank[e.source]);
        vector_AtomicAddFloat32(ch->sum, e.V, vector_GetFloat32(ch->pagerank, e.U));
        // write_add(&second_sum[e.target], sum[e.source]);
        vector_AtomicAddFloat32(ch->sumSecond, e.V, vector_GetFloat32(ch->sum, e.U));
    }
}

static inline void fe(const Edge* eList, int eLen, const void* channel) {
    const PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const Edge e = eList[i];
        vector_AtomicAddFloat32(ch->sum, e.V, vector_GetFloat32(ch->pagerank, e.U));
    }
}

extern inline void fgPrimary(const Offset* off, const void* rawEdgeList, int rawEdgeListLen, const void* channel) {
    if (off->mainAxis > off->crossAxis) {
        simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, feWithCrossProp, channel);
    } else {
        simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
    }
};

extern inline void fgSecondary(const Offset* off, const void* rawEdgeList, int rawEdgeListLen, const void* channel) {
    if (off->mainAxis <= off->crossAxis) {
        simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
    }
};

extern inline void fvInitializePagerank(uint32_t vertexIDBegin, uint32_t vertexIDEnd, const void* channel) {
    const PRChannel* ch = channel;
    for (uint32_t i = vertexIDBegin; i <= vertexIDEnd; i++) {
        vector_SetFloat32(ch->pagerank, i, 1.f / (float)vector_GetUint32(ch->degree, i));
    }
}

extern inline void fvPostProcessAfterStreamPrimaryEdges(uint32_t vertexIDBegin, uint32_t vertexIDEnd, const void* channel) {
    const PRChannel* ch = channel;
    for (uint32_t i = vertexIDBegin; i <= vertexIDEnd; i++) {
        vector_SetFloat32(ch->pagerank, i, vector_GetFloat32(ch->sum, i));
        vector_SetFloat32(ch->sum, i, vector_GetFloat32(ch->sumSecond, i));
    }
}

extern inline void fvPostProcessAfterStreamSecondaryEdges(uint32_t vertexIDBegin, uint32_t vertexIDEnd, const void* channel) {
    const PRChannel* ch = channel;
    for (uint32_t i = vertexIDBegin; i <= vertexIDEnd; i++) {
        float sumI = vector_GetFloat32(ch->sum, i);
        float degreeI = (float)vector_GetUint32(ch->degree, i);
        vector_SetFloat32(ch->pagerank, i, (.15f + .85f * sumI) / degreeI);
        vector_SetFloat32(ch->sum, i, .0f);
        vector_SetFloat32(ch->sumSecond, i, .0f);
    }
}

extern inline void fvLastIterationOfPR(uint32_t vertexIDBegin, uint32_t vertexIDEnd, const void* channel) {
    const PRChannel* ch = channel;
    for (uint32_t i = vertexIDBegin; i <= vertexIDEnd; i++) {
        vector_SetFloat32(ch->pagerank, i, (.15f + .85f * vector_GetFloat32(ch->sum, i)));
    }
}

int main() {
    // config
    const int iterations = 20;
    const char* input = Twitter2010;

    // declare graph and vectors
    Graph* g = NewGraph(input, Compress_Simple8b2);
    int vertices = g->Vertices;
    char* degreeFile = calloc(strlen(input) + 64, sizeof(char));
    strcpy(degreeFile, input);
    strcat(degreeFile, "degree8.lumoslike.cgraph");
    char* pagerankFile = calloc(strlen(input) + 64, sizeof(char));
    strcpy(pagerankFile, input);
    strcat(pagerankFile, "pagerank8.v.lumoslike.cgraph");
    char* sumFile = calloc(strlen(input) + 64, sizeof(char));
    strcpy(sumFile, input);
    strcat(sumFile, "sum.lumoslike.cgraph");
    char* sumSecondFile = calloc(strlen(input) + 64, sizeof(char));
    strcpy(sumSecondFile, input);
    strcat(sumSecondFile, "sum.second.lumoslike.cgraph");

    Vector* degree = NewVector(degreeFile, true, vertices, sizeof(uint32_t));
    Vector* pagerank = NewVector(pagerankFile, true, vertices, sizeof(float));
    Vector* sum = NewVector(sumFile, true, vertices, sizeof(float));
    Vector* sumSecond = NewVector(sumSecondFile, true, vertices, sizeof(float));

    vector_Open(degree);
    vector_Open(pagerank);
    vector_Open(sum);
    vector_Open(sumSecond);

    PRChannel channel = {
        .degree = degree,
        .pagerank = pagerank,
        .sum = sum,
        .sumSecond = sumSecond,
    };

    // initialize
    double start = time_Now();

    // counting degree
    graph_PreProcessForEachGrid(g, SourceOrient, 8);
    graph_ForEachGrid(g, SourceOrient, degree, NULL, fgCountDegree);
    graph_PostProcessForEachGrid(g);

    // initialize pagerank
    // for (int i = 0; i < vertices; i++) {
    //     vector_SetFloat32(pagerank, i, 1.f / (float)vector_GetUint32(degree, i));
    // }
    graph_ForEachVertexShard(g, fvInitializePagerank, &channel);

    printf("degree calculation used %.2f seconds\n", time_Since(start));

    start = time_Now();

    graph_PreProcessForEachGrid(g, DestinationOrient, 8);
    for (int i = 0; i < iterations; i++) {
        // printf("process %d\n", i);
        if (i % 2 == 0) {
            // Stream primary edges shards by shards
            // for (int p = 0; p < g->Partitions; p++) {
            channel.shard = g->Partitions;
            channel.isLastIteration = i == iterations - 1;
            graph_ForEachGridInShardP(g, DestinationOrient, &channel, NULL, fgPrimary, postProcessForEachShard);
            if (i != iterations - 1) {
                // for (int j = 0; j < vertices; j++) {
                //     vector_SetFloat32(pagerank, j, vector_GetFloat32(sum, j));
                //     vector_SetFloat32(sum, j, vector_GetFloat32(sumSecond, j));
                // }
                graph_ForEachVertexShard(g, fvPostProcessAfterStreamPrimaryEdges, &channel);
            }
        } else {
            graph_ForEachGrid(g, DestinationOrient, &channel, NULL, fgSecondary);
            if (i != iterations - 1) {
                // for (int j = 0; j < vertices; j++) {
                //     float sumJ = vector_GetFloat32(sum, j);
                //     float degreeJ = (float)vector_GetUint32(degree, j);
                //     vector_SetFloat32(pagerank, j, (.15f + .85f * sumJ) / degreeJ);
                //     vector_SetFloat32(sum, j, .0f);
                //     vector_SetFloat32(sumSecond, j, .0f);
                // }
                graph_ForEachVertexShard(g, fvPostProcessAfterStreamSecondaryEdges, &channel);
            }
        }

        if (i == iterations - 1) {
            // for (int j = 0; j < vertices; j++) {
            //     vector_SetFloat32(pagerank, j, (.15f + .85f * vector_GetFloat32(sum, j)));
            // }
            graph_ForEachVertexShard(g, fvLastIterationOfPR, &channel);
        }
    }
    graph_PostProcessForEachGrid(g);

    vector_Close(sum);
    vector_Close(degree);

    printf("%d iterations of pagerank took %.2f seconds\n", iterations, time_Since(start));

    vector_InMemoryToMMapFile(pagerank);
    vector_Close(pagerank);

    return 0;
}
