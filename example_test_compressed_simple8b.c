#include <stdio.h>

#include "graph/graph.h"
#include "simple8b/encoding.h"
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

inline bool scheduler(const Offset* restrict off, const void* restrict channel);
inline void fg(const Offset* off, const void* rawEdgeList, int edgeListLen, const void* channel);
void TestPropagationBasedWCC();

int main() {
    TestPropagationBasedWCC();
}

void TestPropagationBasedWCC() {
    Graph* g = NewGraph(Twitter2010, Compress_Simple8b);
    char* labelDir = calloc(strlen(Twitter2010) + 64, sizeof(char));
    strcat(labelDir, "label.simple8b.cgraph");

    // label
    Vector* label = NewVector(labelDir, true, g->Vertices, 4);
    vector_Open(label);
    for (int i = 0; i < g->Vertices; i++) {
        vector_AtomicSetUint32(label, i, i);
    }

    // initialize
    double start = time_Now();
    graph_PreProcessForEachGrid(g, DestinationOrient, 8);
    // return;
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

extern inline void fg(const Offset* off, const void* rawEdgeList, int edgeListLen, const void* channel) {
    WCCChannel* ch = (WCCChannel*)channel;
    uint32_t u = 0;
    uint32_t v = 0;
    uint64_t decoded[241];
    int bias = 0;
    const uint64_t* compressedEdgeList = rawEdgeList;
    edgeListLen = edgeListLen >> 3;
    for (uint64_t i = 0; i < edgeListLen; i++) {
        int decodedLen = Simple8bDecode(decoded + bias, compressedEdgeList[i]) + bias;
        bias = decodedLen & 1;
        decodedLen -= bias;

        for (int j = 0; j < decodedLen; j += 2) {
            u = u ^ decoded[j];
            v = v ^ decoded[j + 1];

            uint32_t labelU = vector_GetUint32(ch->label, u);
            uint32_t labelV = vector_GetUint32(ch->label, v);
            if (labelU < labelV) {
                vector_AtomicSetUint32(ch->label, v, labelU);
                *(ch->activity) = *(ch->activity) + 1;
                bitmap_Set(ch->activitiesWriter, graph_GetPartitionID(ch->graph, v));
            }
        }

        // if(bias){
        decoded[0] = decoded[decodedLen];
        //}
    }
}

extern inline bool scheduler(const Offset* restrict off, const void* restrict channel) {
    return bitmap_Get(((WCCChannel*)channel)->activitiesReader, off->crossAxis) ? true : false;
}