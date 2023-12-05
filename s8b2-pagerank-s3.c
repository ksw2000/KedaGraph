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

typedef struct {
    Vector* restrict inDegree;
    Vector* restrict outDegree;
    Vector* restrict pr;
    Vector* restrict prevPR;
} PRChannel;

extern inline void fv(uint32_t vertex, CircularQueue* edgeQueue, int inEdgesLen, int outEdgesLen, const void* channel) {
    const PRChannel* ch = channel;
    float sum = 0;
    for (uint32_t i = 0; i < inEdgesLen; i++) {
        sum += vector_GetFloat32(ch->prevPR, circularQueue_DeQueue(edgeQueue));
    }

    vector_SetFloat32(ch->pr, vertex, (0.15f + 0.85f * sum) / (float)outEdgesLen);
}

extern inline void fvLastIteration(uint32_t vertex, CircularQueue* edgeQueue, int inEdgesLen, int outEdgesLen, const void* channel) {
    const PRChannel* ch = channel;
    float sum = 0;
    for (uint32_t i = 0; i < inEdgesLen; i++) {
        sum += vector_GetFloat32(ch->prevPR, circularQueue_DeQueue(edgeQueue));
    }

    vector_SetFloat32(ch->pr, vertex, 0.15f + 0.85f * sum);
}

int main(int argc, char** args) {
    // config
    const int iterations = 2;
    const char* input = LiveJournalCGraphP4;
    const int threads = 8;
    printf("input = %s\n", input);

    // declare graph and vectors
    Graph* g = NewGraph(input, Compress_Simple8b2);
    const int vertices = g->Vertices;

    char* prVectorFn = util_JoinPath(input, "pr.v.cgraph.2");
    Vector* pr = NewVector(prVectorFn, true, vertices, sizeof(float));
    free(prVectorFn);

    char* prevPRVectorFn = util_JoinPath(input, "prevPR.v.cgraph");
    Vector* prevPR = NewVector(prevPRVectorFn, true, vertices, sizeof(float));
    free(prevPRVectorFn);

    double start = time_Now();

    Vector* inDegree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    char* inDegreeFn = util_JoinPath(input, "indegree.cgraph");
    vector_MMapFileToMemory(inDegree, inDegreeFn);
    free(inDegreeFn);

    Vector* outDegree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    char* outDegreeFn = util_JoinPath(input, "outdegree.cgraph");
    vector_MMapFileToMemory(outDegree, outDegreeFn);
    free(outDegreeFn);

    printf("load degree used %.2f seconds\n", time_Since(start));

    // initialize pagerank
    for (int i = 0; i < vertices; i++) {
        vector_SetFloat32(prevPR, i, 1.f / (float)vector_GetUint32(outDegree, i));
    }

    start = time_Now();

    PRChannel channel = {
        .inDegree = inDegree,
        .outDegree = outDegree,
        .pr = pr,
        .prevPR = prevPR,
    };

    VertexStreamer* streamer = graph_NewVertexStreamer(g, inDegree, outDegree, threads);
    for (int i = 0; i < iterations; i++) {
        double eachIteration = time_Now();
        streamer_ForVertexShard(streamer, NULL, i == iterations - 1 ? fvLastIteration : fv, &channel);

        // swap pr, prevPR
        if(i != iterations -1){
            for (int j = 0; j < vertices; j++) {
                vector_SetFloat32(prevPR, j, vector_GetFloat32(pr, j));
            }
        }
        
        printf("iteration %d cost %.2lfs\n", i, time_Since(eachIteration));
    }
    streamer_FreeVertexStreamer(streamer);
    free(streamer);

    printf("%d iterations of pagerank took %.2f seconds\n", iterations, time_Since(start));

    vector_InMemoryToMMapFile(pr);

    vector_Close(prevPR);
    free(prevPR);
    vector_Close(inDegree);
    free(inDegree);
    vector_Close(outDegree);
    free(outDegree);
    vector_Close(pr);
    free(pr);
    graph_Free(g);
    free(g);

    return 0;
}
