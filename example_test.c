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

void fe(const Edge* e, const void* channel);
bool scheduler(const Offset* off, const void* channel);

void TestPropagationBasedWCC() {
    Graph* g = NewGraph(Twitter2010);
    char* graphDir = calloc(strlen(Twitter2010) + 32, sizeof(char));
    strcat(graphDir, "label.cgraph");

    // label
    Vector* label = NewVector(graphDir, true, g->Vertices, 4);
    vector_Open(label);
    for (int i = 0; i < g->Vertices; i++) {
        vector_AtomicSetUint32(label, i, i);
    }

    // initialize
    double start = timer.Now();
    graph_PreProcessForEachUnweightedEdge(g, DestinationOrient);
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
        graph_ForEachUnweightedEdge(g, DestinationOrient, &channel, scheduler, fe);
        
        // swap activitiesReader and activitiesWriter
        Bitmap* tmp = channel.activitiesReader;
        channel.activitiesReader = channel.activitiesWriter;
        channel.activitiesWriter = tmp;
        bitmap_ClearAll(channel.activitiesWriter);
    }

    bool* counterBool = calloc(g->Vertices, sizeof(bool));
    Bitmap* counter = NewBitmap(g->Vertices);
    for (int i = 0; i < g->Vertices; i++) {
        uint32 j = vector_GetUint32(label, i);
        bitmap_Set(counter, j);
        counterBool[j] = true;
    }

    int n = 0;
    for(int i =0; i < g->Vertices; i++){
        n += counterBool[i];
    }
    // LiveJournal  397380
    // Twitter2010 6271207
    printf("bitmap counter wcc: %d took: %fs\n", bitmap_GetSetBits(counter), timer.Since(start));
    printf("simple counter wcc: %d took: %fs\n", n, timer.Since(start));

    vector_Close(label);
}

int main() {
    TestPropagationBasedWCC();
}

inline void fe(const Edge* e, const void* channel) {
    WCCChannel* ch = (WCCChannel*)channel;
    uint32 u = vector_GetUint32(ch->label, e->U);
    uint32 v = vector_GetUint32(ch->label, e->V);
    if (u < v) {
        vector_AtomicSetUint32(ch->label, e->V, u);
        *(ch->activity) = *(ch->activity) + 1;
        bitmap_Set(ch->activitiesWriter, graph_GetPartitionID(ch->graph, e->V));
    }
}

inline bool scheduler(const Offset* off, const void* channel) {
    return bitmap_Get(((WCCChannel*)channel)->activitiesReader, off->crossAxis);
}