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
    Vector* restrict pagerank;
    Vector* restrict sum;
} PRChannel;

static inline void fe(const Edge* eList, int eLen, const void* channel) {
    const PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const Edge e = eList[i];
        vector_AtomicAddFloat32(ch->sum, e.V, vector_GetFloat32(ch->pagerank, e.U));
    }
}

extern inline void fg(const Offset* off, const void* rawEdgeList, int rawEdgeListLen, const void* channel) {
    simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
};

int main() {
    // config
    const int iterations = 10;
    const int threads = 8;
    const char* input = LiveJournalCGraphP4;
    printf("input = %s\n", input);

    // declare graph and vectors
    Graph* g = NewGraph(input, Compress_Simple8b2);
    int vertices = g->Vertices;

    char* degreeVectorFn = util_JoinPath(input, "degree.cgraph");
    Vector* degree = NewVector(degreeVectorFn, true, vertices, sizeof(int32_t));
    free(degreeVectorFn);

    char* pagerankVectorFn = util_JoinPath(input, "pagerank.cgraph");
    Vector* pagerank = NewVector(pagerankVectorFn, true, vertices, sizeof(float));
    free(pagerankVectorFn);

    char* sumVectorFn = util_JoinPath(input, "sum.cgraph");
    Vector* sum = NewVector(sumVectorFn, true, vertices, sizeof(float));
    free(sumVectorFn);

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
        .pagerank = pagerank,
        .sum = sum,
    };

    streamer = streamer_NewGridStreamer(g, DestinationOrient, threads);
    for (int i = 0; i < iterations; i++) {
        double eachIteration = time_Now();
        streamer_ForEachGrid(streamer, NULL, fg, &channel);
        if (i == iterations - 1) {
            for (int j = 0; j < vertices; j++) {
                vector_SetFloat32(pagerank, j, (0.15f + 0.85f * vector_GetFloat32(sum, j)));
            }
        } else {
            for (int j = 0; j < vertices; j++) {
                vector_SetFloat32(pagerank, j, (0.15f + 0.85f * vector_GetFloat32(sum, j)) / (float)vector_GetUint32(degree, j));
                vector_SetFloat32(sum, j, .0f);
            }
        }
        printf("iteration %d cost %.2lfs\n", i, time_Since(eachIteration));
    }
    streamer_FreeGridStreamer(streamer);
    free(streamer);

    vector_Close(sum);
    free(sum);
    vector_Close(degree);
    free(degree);

    printf("%d iterations of pagerank took %.2f seconds\n", iterations, time_Since(start));

    // vector_InMemoryToMMapFile(pagerank);
    vector_Close(pagerank);
    free(pagerank);

    graph_Free(g);
    free(g);

    return 0;
}
