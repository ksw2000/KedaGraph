#include <stdio.h>

#include "graph/graph.h"
#include "simple8b/decoding32.h"
#include "time/time.h"
#include "bitmap/bitmap.h"

const char* LiveJournal = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4/";
const char* Twitter2010 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p48_3/";
const char* LiveJournalHDD = "/mnt/7AE2D5D5E2D595AB/data/LiveJournal/";
const char* Twitter2010HDD = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010/Twitter2010/";

typedef struct {
    Graph* graph;
    volatile int* restrict activity;
    Vector* restrict label;
    Bitmap* restrict activitiesReader;
    Bitmap* restrict activitiesWriter;
} WCCChannel;

extern inline bool scheduler(const Offset* restrict off, const void* restrict channel) {
    return bitmap_Get(((WCCChannel*)channel)->activitiesReader, off->crossAxis) != 0;
}

static inline void fe(const Edge* restrict eList, int eLen, const void* channel) {
    const WCCChannel* restrict ch = channel;
    for (int i = 0; i < eLen; i++) {
        const Edge e = eList[i];
        const uint32_t labelU = vector_GetUint32(ch->label, e.U);
        const uint32_t labelV = vector_GetUint32(ch->label, e.V);
        if (labelU < labelV) {
            vector_AtomicSetUint32(ch->label, e.V, labelU);
            *(ch->activity) = *(ch->activity) + 1;
            bitmap_Set(ch->activitiesWriter, graph_GetPartitionID(ch->graph, e.V));
        }
    }
}

extern inline void fg(const Offset* off, const void* rawEdgeList, int rawEdgeListLen, const void* channel) {
    simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
};

int main() {
    const char* input = Twitter2010;
    Graph* g = NewGraph(input, Compress_Simple8b2);

    // label
    char* labelVectorFn = util_JoinPath(input, "label.simple8b2.cgraph");
    Vector* label = NewVector(labelVectorFn, true, g->Vertices, 4);
    for (int i = 0; i < g->Vertices; i++) {
        vector_SetUint32(label, i, i);
    }
    free(labelVectorFn);

    // initialize
    double start = time_Now();

    GridStreamer* streamer = streamer_NewGridStreamer(g, DestinationOrient, 8);

    volatile int activity = g->Vertices;
    int iteration = 0;
    WCCChannel channel = {
        .graph = g,
        .activity = &activity,
        .label = label,
        .activitiesReader = NewBitmap(g->Partitions),
        .activitiesWriter = NewBitmap(g->Partitions),
    };
    bitmap_SetAll(channel.activitiesReader);

    while (activity > 0) {
        iteration++;
        // printf("%7d: %d\n", iteration, activity);
        activity = 0;
        streamer_ForEachGrid(streamer, scheduler, fg, &channel);

        // swap activitiesReader and activitiesWriter
        Bitmap* tmp = channel.activitiesReader;
        channel.activitiesReader = channel.activitiesWriter;
        channel.activitiesWriter = tmp;
        bitmap_ClearAll(channel.activitiesWriter);
    }
    double took = time_Since(start);

    Bitmap* counter = NewBitmap(g->Vertices);
    for (int i = 0; i < g->Vertices; i++) {
        uint32_t j = vector_GetUint32(label, i);
        bitmap_Set(counter, j);
    }
    vector_Close(label);
    free(label);

    streamer_FreeGridStreamer(streamer);
    free(streamer);
    // graph_PostProcessForEachGrid(g);

    // LiveJournal  397380 (388749)
    // Twitter2010 6271207 (6030533)
    printf("bitmap counter wcc: %d took: %fs\n", bitmap_GetSetBits(counter), took);

    bitmap_Free(channel.activitiesReader);
    free(channel.activitiesReader);
    bitmap_Free(channel.activitiesWriter);
    free(channel.activitiesWriter);
    bitmap_Free(counter);
    free(counter);
    graph_Free(g);
    free(g);
}