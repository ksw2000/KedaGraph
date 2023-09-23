#include <stdio.h>

#include "graph/graph.h"
#include "time/time.h"

const char* LiveJournal = "/home/inhpc/Documents/data/LiveJournal/";
const char* Twitter2010 = "/home/inhpc/Documents/data/Twitter2010/";
const char* LiveJournalHDD = "/mnt/7AE2D5D5E2D595AB/data/LiveJournal/";
const char* Twitter2010HDD = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010/";

int decodeX(const uint8_t* restrict encoded, int maxEncodedLen, uint32_t* restrict decodedU, uint32_t* restrict decodedV) {
    register int i = 0;
    register int shift = 0;
    
    // decode u
    *decodedU = 0;
    while (!(*encoded >> 7 & 1)) {
        *decodedU = *decodedU | ((*encoded & 0x7F) << shift);
        i++;
        shift += 7;
        encoded++;
    }
    shift--;

    // decode v
    *decodedV = 0;
    shift = 0;
    while (i < maxEncodedLen && (*encoded >> 7 & 1)) {
        *decodedV = *decodedV | ((*encoded & 0x7F) << shift);
        i++;
        encoded++;
        shift += 7;
    }
    shift--;

    return i;
}

extern inline void fgCountDegree(const Offset* off, const void* rawEdgeList, int rawEdgeListLen, const void* channel) {
    Vector* degree = (Vector*)channel;
    uint32_t u = 0;
    uint32_t v = 0;
    uint32_t decodedDeltaU, decodedDeltaV;
    for (uint64_t i = 0; i < rawEdgeListLen;) {
        i += decodeX((uint8_t*)rawEdgeList + i, rawEdgeListLen - i, &decodedDeltaU, &decodedDeltaV);

        u = u ^ decodedDeltaU;
        v = v ^ decodedDeltaV;

        vector_AtomicAddUint32(degree, u, 1);
    }
};

typedef struct {
    Vector* restrict pagerank;
    Vector* restrict sum;
} PRChannel;

extern inline void fg(const Offset* off, const void* rawEdgeList, int rawEdgeListLen, const void* channel) {
    PRChannel* ch = (PRChannel*)channel;
    uint32_t u = 0;
    uint32_t v = 0;
    uint32_t decodedDeltaU, decodedDeltaV;
    for (uint64_t i = 0; i < rawEdgeListLen;) {
        i += decodeX((uint8_t*)rawEdgeList + i, rawEdgeListLen - i, &decodedDeltaU, &decodedDeltaV);

        u = u ^ decodedDeltaU;
        v = v ^ decodedDeltaV;

        vector_AtomicAddFloat32(ch->sum, v, vector_GetFloat32(ch->pagerank, u));
    }
};

int main() {
    // config
    const int iterations = 20;
    const char* input = Twitter2010;

    // declare graph and vectors
    Graph* g = NewGraph(input, Compress_VarLen3);
    int vertices = g->Vertices;
    char* degreeFile = calloc(strlen(input) + 64, sizeof(char));
    strcpy(degreeFile, input);
    strcat(degreeFile, "degree.varlen3.cgraph");
    char* pagerankFile = calloc(strlen(input) + 64, sizeof(char));
    strcpy(pagerankFile, input);
    strcat(pagerankFile, "pagerank.varlen3.cgraph");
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

