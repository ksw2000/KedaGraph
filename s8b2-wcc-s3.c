#include <stdio.h>

#include "graph/graph.h"
#include "simple8b/decoding32.h"
#include "time/time.h"
#include "util/circularQueue.h"

typedef struct {
    Graph* graph;
    volatile int* restrict activity;
    Vector* restrict label;
    Bitmap* restrict activitiesReader;
    Bitmap* restrict activitiesWriter;
} WCCChannel;

extern inline bool scheduler(const OffsetV* restrict off, const void* restrict channel) {
    for(int i = off->startVertexID; i <= off->endVertexID; i++){
        if(bitmap_Get(((WCCChannel*)channel)->activitiesReader, i)){
            return true;
        }
    }
    printf("skip successful\n");
    return false;
}

extern inline void fv(uint32_t vertex, CircularQueue* edgeQueue, int inEdgesLen, int outEdgesLen, const void* channel) {
    const WCCChannel* restrict ch = channel;
    // process inEdges
    for (uint32_t i = 0; i < inEdgesLen; i++) {
        uint32_t u = circularQueue_DeQueue(edgeQueue);
        uint32_t labelU = vector_GetUint32(ch->label, u);
        uint32_t labelV = vector_GetUint32(ch->label, vertex);
        if (labelU < labelV) {
            vector_AtomicSetUint32(ch->label, vertex, labelU);
            *(ch->activity) = *(ch->activity) + 1;
            bitmap_Set(ch->activitiesWriter, vertex);
        }
    }

    // process outEdges
    for (uint32_t i = 0; i < outEdgesLen; i++) {
        uint32_t v = circularQueue_DeQueue(edgeQueue);
        uint32_t labelU = vector_GetUint32(ch->label, vertex);
        uint32_t labelV = vector_GetUint32(ch->label, v);
        if (labelU < labelV) {
            vector_AtomicSetUint32(ch->label, v, labelU);
            *(ch->activity) = *(ch->activity) + 1;
            bitmap_Set(ch->activitiesWriter, v);
        }
    }
}

int main() {
    const char* input = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4_with_v/";
    Graph* g = NewGraph(input, Compress_Simple8b2, 8);

    Vector* inDegree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(inDegree, util_JoinPath(input, "indegree.cgraph"));

    Vector* outDegree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(outDegree, util_JoinPath(input, "outdegree.cgraph"));

    VertexStreamer* streamer = graph_NewVertexStreamer(g, inDegree, outDegree);

    // label
    Vector* label = NewVector(util_JoinPath(input, "label.simple8b2.cgraph"), true, g->Vertices, 4);
    for (int i = 0; i < g->Vertices; i++) {
        vector_SetUint32(label, i, i);
    }

    volatile int activity = g->Vertices;
    int iteration = 0;
    WCCChannel channel = {
        .graph = g,
        .activity = &activity,
        .label = label,
        .activitiesReader = NewBitmap(g->Vertices),
        .activitiesWriter = NewBitmap(g->Vertices),
    };
    bitmap_SetAll(channel.activitiesReader);

    double start = time_Now();
    while (activity > 0) {
        printf("%7d: %d\n", iteration, activity);
        activity = 0;
        streamer_ForVertexShard(streamer, scheduler, fv, &channel);

        // swap activitiesReader and activitiesWriter
        Bitmap* tmp = channel.activitiesReader;
        channel.activitiesReader = channel.activitiesWriter;
        channel.activitiesWriter = tmp;
        iteration++;
    }
    double took = time_Since(start);

    Bitmap* counter = NewBitmap(g->Vertices);
    for (int i = 0; i < g->Vertices; i++) {
        uint32_t j = vector_GetUint32(label, i);
        bitmap_Set(counter, j);
    }
    vector_Close(label);

    // LiveJournal  397380   / 388749 (after remap)
    // Twitter2010 6271207

    printf("bitmap counter wcc: %d took: %fs\n", bitmap_GetSetBits(counter), took);
    return 0;
}

// LiveJournal(SSD threads=8) without scheduling
// bitmap counter wcc: 388749 took: 3.218239s