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
    const int iterations = 20;
    const char* input = Twitter2010;

    // declare graph and vectors
    Graph* g = NewGraph(input, Compress_Simple8b2);
    int vertices = g->Vertices;
    char* degreeFile = calloc(strlen(input) + 64, sizeof(char));
    strcpy(degreeFile, input);
    strcat(degreeFile, "degree8.cgraph");
    char* pagerankFile = calloc(strlen(input) + 64, sizeof(char));
    strcpy(pagerankFile, input);
    strcat(pagerankFile, "pagerank8.cgraph");
    char* sumFile = calloc(strlen(input) + 64, sizeof(char));
    strcpy(sumFile, input);
    strcat(sumFile, "sum.cgraph");

    Vector* degree = NewVector(degreeFile, true, vertices, sizeof(int32_t));
    Vector* pagerank = NewVector(pagerankFile, true, vertices, sizeof(float));
    Vector* sum = NewVector(sumFile, true, vertices, sizeof(float));

    vector_Open(degree);
    vector_Open(pagerank);
    vector_Open(sum);

    // initialize
    double start = time_Now();

    // counting degree
    graph_PreProcessForEachGrid(g, SourceOrient, 8);
    graph_ForEachGrid(g, SourceOrient, degree, NULL, fgCountDegree);
    graph_PostProcessForEachGrid(g);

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

    graph_PreProcessForEachGrid(g, DestinationOrient, 8);
    for (int i = 0; i < iterations; i++) {
        graph_ForEachGrid(g, DestinationOrient, &channel, NULL, fg);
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
    }
    graph_PostProcessForEachGrid(g);

    vector_Close(sum);
    vector_Close(degree);

    printf("%d iterations of pagerank took %.2f seconds\n", iterations, time_Since(start));

    // vector_inMemoryToMMapFile(pagerank);
    vector_Close(pagerank);

    return 0;
}
