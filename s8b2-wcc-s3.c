#include <stdio.h>

#include "graph/graph.h"
#include "simple8b/decoding32.h"
#include "time/time.h"
#include "util/circularQueue.h"
#include "bitmap/bitmap.h"

typedef struct {
    Graph* graph;
    volatile int* restrict activity;
    Vector* restrict label;
    OffsetVQueue* restrict offsets;
    Bitmap* restrict activitiesReader;
    Bitmap* restrict activitiesWriter;
} WCCChannel;

extern inline bool scheduler(const OffsetV* restrict off, const void* restrict channel) {
    return bitmap_Get(((WCCChannel*)channel)->activitiesReader, off->offsetID) > 0;
}

extern inline void fv(uint32_t vertex, CircularQueue* edgeQueue, int inEdgesLen, int outEdgesLen, const void* channel) {
    const WCCChannel* restrict ch = channel;
    // process inEdges
    uint32_t labelVertex = vector_GetUint32(ch->label, vertex);
    uint32_t minLabelU = labelVertex;
    for (uint32_t i = 0; i < inEdgesLen; i++) {
        uint32_t u = circularQueue_DeQueue(edgeQueue);
        uint32_t labelU = vector_GetUint32(ch->label, u);
        if (labelU < minLabelU) {
            minLabelU = labelU;
        }
    }
    if (labelVertex != minLabelU) {
        vector_AtomicSetUint32(ch->label, vertex, minLabelU);
        labelVertex = minLabelU;
    }

    // process outEdges
    for (uint32_t i = 0; i < outEdgesLen; i++) {
        uint32_t v = circularQueue_DeQueue(edgeQueue);
        uint32_t labelV = vector_GetUint32(ch->label, v);
        if (labelVertex < labelV) {
            vector_AtomicSetUint32(ch->label, v, labelVertex);
            *(ch->activity) = *(ch->activity) + 1;
            // convert v to offsetID
            int id = offsetVQueue_GetVertexIDInWhichOffsetID(ch->offsets, v);
            bitmap_Set(ch->activitiesWriter, id);
        }
    }
}

int main() {
    const char* input = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4/";
    // const char* input = "/home/inhpc/Documents/data/Twitter2010_cgraph_p48_3/";

    Graph* g = NewGraph(input, Compress_Simple8b2);

    Vector* inDegree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    char* inDegreeFn = util_JoinPath(input, "indegree.cgraph");
    vector_MMapFileToMemory(inDegree, inDegreeFn);
    free(inDegreeFn);

    Vector* outDegree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    char* outDegreeFn = util_JoinPath(input, "outdegree.cgraph");
    vector_MMapFileToMemory(outDegree, outDegreeFn);
    free(outDegreeFn);

    VertexStreamer* streamer = graph_NewVertexStreamer(g, inDegree, outDegree, 8);

    // label
    char* labelFn = util_JoinPath(input, "label.simple8b2.cgraph");
    Vector* label = NewVector(labelFn, true, g->Vertices, 4);
    for (int i = 0; i < g->Vertices; i++) {
        vector_SetUint32(label, i, i);
    }
    free(labelFn);

    volatile int activity = g->Vertices;
    int iteration = 0;
    WCCChannel channel = {
        .graph = g,
        .activity = &activity,
        .label = label,
        .offsets = streamer->offsets,
        .activitiesReader = NewBitmap(offsetVQueue_Len(streamer->offsets)),
        .activitiesWriter = NewBitmap(offsetVQueue_Len(streamer->offsets)),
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
    free(label);
    vector_Close(inDegree);
    free(inDegree);
    vector_Close(outDegree);
    free(outDegree);

    // LiveJournal  397380   / 388749   (after remap)
    // Twitter2010 6271207   / 6030533  (after remap)

    printf("bitmap counter wcc: %d took: %fs\n", bitmap_GetSetBits(counter), took);

    streamer_FreeVertexStreamer(streamer);
    free(streamer);

    bitmap_Free(channel.activitiesReader);
    bitmap_Free(channel.activitiesWriter);
    bitmap_Free(counter);
    free(channel.activitiesReader);
    free(channel.activitiesWriter);
    free(counter);
    graph_Free(g);
    free(g);

    return 0;
}

// LiveJournal(SSD threads=8) with very simple scheduling
// bitmap counter wcc: 388749 took: 3.019664s
// bitmap counter wcc: 388749 took: 3.075241s
// bitmap counter wcc: 388749 took: 3.019576s