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
    Graph* g = NewGraph(Twitter2010, Compress_VarLen);
    char* labelDir = calloc(strlen(Twitter2010) + 64, sizeof(char));
    strcat(labelDir, "label.compressed.varlen.cgraph");

    // label
    Vector* label = NewVector(labelDir, true, g->Vertices, 4);
    vector_Open(label);
    for (int i = 0; i < g->Vertices; i++) {
        vector_AtomicSetUint32(label, i, i);
    }

    // initialize
    double start = timer.Now();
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
    double took = timer.Since(start);

    Bitmap* counter = NewBitmap(g->Vertices);
    for (int i = 0; i < g->Vertices; i++) {
        uint32 j = vector_GetUint32(label, i);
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

inline int decodeX(const uint8* __restrict__ encoded, int maxEncodedLen, int32* __restrict__ decodedU, int32* __restrict__ decodedV) {
    int i = 0;
    // decode U
    uint32 tmp = 0;
    for (; ((encoded[i] >> 7) & 1) == 0; i++) {
        tmp = tmp | ((encoded[i] & 0x7F) << (7 * i));
    }
    // if tmp is negative
    if ((tmp >> (7 * i - 1)) & 1) {
        tmp = ~tmp | (1 << (7 * i - 1));
    }
    *decodedU = tmp;

    // decodeV
    tmp = 0;
    int j = 0;
    for (; i < maxEncodedLen && ((encoded[i] >> 7) & 1) == 1; i++) {
        tmp = tmp | ((encoded[i] & 0x7F) << (7 * j));
        j++;
    }
    // if tmp is negative
    // if (encoded[i-1] & 0x40) {
    if ((tmp >> (7 * j - 1)) & 1) {
        tmp = ~tmp | (1 << (7 * j - 1));
    }
    *decodedV = tmp;

    return i;
}

extern inline void fg(const Offset* off, const void* rawEdgeList, int edgeListLen, const void* channel) {
    WCCChannel* ch = (WCCChannel*)channel;
    uint32 startU = off->decodingBaseU;
    uint32 startV = off->decodingBaseV;
    uint32 u = 0;
    uint32 v = 0;
    int32 decodedDeltaU, decodedDeltaV;
    // uint64 bufferReaderIndex = 0;
    for (uint64 i = 0; i < edgeListLen;) {
        i += decodeX((uint8*)rawEdgeList + i, edgeListLen - i, &decodedDeltaU, &decodedDeltaV);

        u = startU + decodedDeltaU;
        v = startV + decodedDeltaV;

        uint32 labelU = vector_GetUint32(ch->label, u);
        uint32 labelV = vector_GetUint32(ch->label, v);
        if (labelU < labelV) {
            vector_AtomicSetUint32(ch->label, v, labelU);
            *(ch->activity) = *(ch->activity) + 1;
            bitmap_Set(ch->activitiesWriter, graph_GetPartitionID(ch->graph, v));
        }
    }
}

extern inline bool scheduler(const Offset* off, const void* channel) {
    return bitmap_Get(((WCCChannel*)channel)->activitiesReader, off->crossAxis) ? true : false;
}