#include <stdint.h>
#include <stdio.h>

#include "graph/graph.h"
#include "time/time.h"

const char* LiveJournal = "/home/inhpc/Documents/data/LiveJournal/";
const char* Twitter2010 = "/home/inhpc/Documents/data/Twitter2010/";
const char* LiveJournalHDD = "/mnt/7AE2D5D5E2D595AB/data/LiveJournal/";
const char* Twitter2010HDD = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010/";

typedef struct {
    Graph* graph;
    int* activity;
    Vector* label;
    Bitmap* activitiesReader;
    Bitmap* activitiesWriter;
} WCCChannel;

inline bool scheduler(const Offset* off, const void* channel);
inline void fg(const Offset* off, const void* rawEdgeList, int edgeListLen, const void* channel);

void TestPropagationBasedWCC() {
    Graph* g = NewGraph(LiveJournal, Compress_None);
    char* labelDir = calloc(strlen(LiveJournal) + 32, sizeof(char));
    strcat(labelDir, "label.cgraph");

    // label
    Vector* label = NewVector(labelDir, true, g->Vertices, 4);
    vector_Open(label);
    for (int i = 0; i < g->Vertices; i++) {
        vector_AtomicSetUint32(label, i, i);
    }

    // initialize
    double start = time_Now();
    graph_PreProcessForEachGrid(g, DestinationOrient, 8);
    int activity = g->Vertices;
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
        printf("%7d: %d\n", iteration, activity);
        activity = 0;
        graph_ForEachGrid(g, DestinationOrient, &channel, scheduler, fg);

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
    graph_PostProcessForEachGrid(g);

    // LiveJournal  397380
    // Twitter2010 6271207
    printf("bitmap counter wcc: %d took: %fs\n", bitmap_GetSetBits(counter), took);
}

int main() {
    TestPropagationBasedWCC();
}

extern inline void fg(const Offset* off, const void* rawEdgeList, int edgeListLen, const void* channel) {
    const Edge* edgeList = (Edge*)rawEdgeList;
    WCCChannel* ch = (WCCChannel*)channel;
    uint32_t u, v;
    bool repeat = false;
    for (int i = 0; i < edgeListLen; i++) {
        u = vector_GetUint32(ch->label, edgeList[i].U);
        v = vector_GetUint32(ch->label, edgeList[i].V);
        if (u < v) {
            vector_AtomicSetUint32(ch->label, edgeList[i].V, u);
            *(ch->activity) = *(ch->activity) + 1;
            repeat = true;
            bitmap_Set(ch->activitiesWriter, graph_GetPartitionID(ch->graph, edgeList[i].V));
        }
    }

    if (off->crossAxis == off->mainAxis) {
        int j = 0;
        while (repeat && j < 5) {
            repeat = false;
            for (int i = 0; i < edgeListLen; i++) {
                u = vector_GetUint32(ch->label, edgeList[i].U);
                v = vector_GetUint32(ch->label, edgeList[i].V);
                if (u < v) {
                    vector_AtomicSetUint32(ch->label, edgeList[i].V, u);
                    repeat = true;
                }
            }
            // printf("%d-%d 尚有 %d 條邊未收斂\n", off->crossAxis, off->mainAxis, r);
            j++;
        }
    }
}

extern inline bool scheduler(const Offset* off, const void* channel) {
    return bitmap_Get(((WCCChannel*)channel)->activitiesReader, off->crossAxis) ? true : false;
}