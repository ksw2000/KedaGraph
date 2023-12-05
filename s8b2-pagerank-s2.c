#include <stdio.h>

#include "graph/graph.h"
#include "simple8b/decoding32.h"
#include "time/time.h"

const char* LiveJournal = "/home/inhpc/Documents/data/LiveJournal/";
const char* LiveJournalCGraphP4 = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4/";
const char* LiveJournalCGraphP8 = "/home/inhpc/Documents/data/LiveJournal_cgraph_p8/";
const char* Twitter2010 = "/home/inhpc/Documents/data/Twitter2010/";
const char* Twitter2010CGraphP32 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p32/";
const char* Twitter2010CGraphP48 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p48/";
const char* Twitter2010CGraphP64 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p64/";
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
} PRChannel;

static inline void postProcessForEachShard(uint32_t vertexIDBegin, uint32_t vertexIDEnd, const void* channel) {
    const PRChannel* ch = channel;
    // not include vertexIDEnd
    for (uint32_t i = vertexIDBegin; i < vertexIDEnd; i++) {
        float sum = vector_GetFloat32(ch->sum, i);
        float degree = (float)vector_GetUint32(ch->degree, i);
        vector_SetFloat32(ch->sum, i, (.15f + .85f * sum) / degree);
    }
}

static inline void feWithCrossProp(const Edge* eList, int eLen, const void* channel) {
    const PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const Edge e = eList[i];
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
    simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
};

int main(int argc, char** args) {
    // config
    const int iterations = 10;
    const char* input = LiveJournalCGraphP4;
    const int threads = 8;
    printf("input = %s\n", input);

    // declare graph and vectors
    Graph* g = NewGraph(input, Compress_Simple8b2);
    const int vertices = g->Vertices;

    char* degreeVectorFn = util_JoinPath(input, "degree.lumoslike.cgraph");
    Vector* degree = NewVector(degreeVectorFn, true, vertices, sizeof(uint32_t));
    free(degreeVectorFn);

    char* pagerankVectorFn = util_JoinPath(input, "pagerank.v.lumoslike.cgraph");
    Vector* pagerank = NewVector(pagerankVectorFn, true, vertices, sizeof(float));
    free(pagerankVectorFn);

    char* sumVectorFn = util_JoinPath(input, "sum.lumoslike.cgraph");
    Vector* sum = NewVector(sumVectorFn, true, vertices, sizeof(float));
    free(sumVectorFn);

    char* sumSecondVectorFn = util_JoinPath(input, "sum.second.lumoslike.cgraph");
    Vector* sumSecond = NewVector(sumSecondVectorFn, true, vertices, sizeof(float));
    free(sumSecondVectorFn);

    // initialize
    double start = time_Now();

    // counting degree
    GridStreamer* streamer = streamer_NewGridStreamer(g, SourceOrient, threads);
    streamer_ForEachGrid(streamer, NULL, fgCountDegree, degree);
    streamer_FreeGridStreamer(streamer);
    free(streamer);

    // initialize pagerank
    for (int i = 0; i < vertices; i++) {
        vector_SetFloat32(pagerank, i, 1.f / (float)vector_GetUint32(degree, i));
    }

    printf("degree calculation used %.2f seconds\n", time_Since(start));

    start = time_Now();

    PRChannel channel = {
        .degree = degree,
        .pagerank = pagerank,
        .sum = sum,
        .sumSecond = sumSecond,
    };

    PrimaryGridStreamer* primaryGridStreamer = graph_NewPrimaryGridStreamer(g, DestinationOrient, threads);
    for (int i = 0; i < iterations; i++) {
        if (i % 2 == 0) {
            double startPrimary = time_Now();
            streamer_ForPrimaryGrids(primaryGridStreamer, NULL, fgPrimary, i != iterations - 1 ? postProcessForEachShard : NULL, &channel);

            if (i != iterations - 1) {
                for (int j = 0; j < vertices; j++) {
                    vector_SetFloat32(pagerank, j, vector_GetFloat32(sum, j));
                    vector_SetFloat32(sum, j, vector_GetFloat32(sumSecond, j));
                }
            }
            printf("iteration %d cost %.2lfs\n", i, time_Since(startPrimary));
        } else {
            double startSecondary = time_Now();
            streamer_ForSecondaryGrids(primaryGridStreamer, NULL, fgSecondary, &channel);
            if (i != iterations - 1) {
                for (int j = 0; j < vertices; j++) {
                    float sumJ = vector_GetFloat32(sum, j);
                    float degreeJ = (float)vector_GetUint32(degree, j);
                    vector_SetFloat32(pagerank, j, (.15f + .85f * sumJ) / degreeJ);
                    vector_SetFloat32(sum, j, .0f);
                    vector_SetFloat32(sumSecond, j, .0f);
                }
            }
            printf("iteration %d cost %.2lfs\n", i, time_Since(startSecondary));
        }

        if (i == iterations - 1) {
            for (int j = 0; j < vertices; j++) {
                vector_SetFloat32(pagerank, j, (.15f + .85f * vector_GetFloat32(sum, j)));
            }
        }
    }

    printf("%d iterations of pagerank took %.2f seconds\n", iterations, time_Since(start));
    streamer_FreePrimaryGridStreamer(primaryGridStreamer);
    free(primaryGridStreamer);

    vector_Close(sum);
    free(sum);
    vector_Close(sumSecond);
    free(sumSecond);
    vector_Close(degree);
    free(degree);

    // Vector* newVertexIDToOldVertexID = NewVector("", true, g->Vertices, sizeof(uint32_t));
    // vector_MMapFileToMemory(newVertexIDToOldVertexID, util_JoinPath(input, "nto"));

    // Vector* pagerank2 = NewVector(util_JoinPath(input, "pagerank.lumoslike.cgraph"), true, g->Vertices, sizeof(uint32_t));
    // for(int i = 0; i < vertices; i++){
    //      uint32_t j = vector_GetUint32(newVertexIDToOldVertexID, i);
    //      vector_SetFloat32(pagerank2, j, vector_GetFloat32(pagerank, i));
    // }
    // vector_InMemoryToMMapFile(pagerank2);
    // vector_Close(pagerank2);

    // vector_InMemoryToMMapFile(pagerank);
    vector_Close(pagerank);
    free(pagerank);
    graph_Free(g);
    free(g);

    return 0;
}
