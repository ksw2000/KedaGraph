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

inline bool scheduler(const Offset* restrict off, const void* restrict channel);
inline void fg(const Offset* restrict off, const void* rawEdgeList, int edgeListLen, const void* channel);

void TestPropagationBasedWCC() {
    Graph* g = NewGraph(Twitter2010, Compress_Xor);
    char* labelDir = calloc(strlen(Twitter2010) + 32, sizeof(char));
    strcat(labelDir, "label.compressed.cgraph");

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

int main() {
    TestPropagationBasedWCC();
}

typedef struct {
    uint16_t U;
    uint16_t V;
} CompressedEdge;

extern inline void fg(const Offset* restrict off, const void* rawEdgeList, int edgeListLen, const void* channel) {
    CompressedEdge* edgeList = (CompressedEdge*)rawEdgeList;
    WCCChannel* ch = (WCCChannel*)channel;
    // the pointer points to row-compressed/col-compressed
    uint64_t readCompressedEdgeAt = off->offset;
    // baseU and baseV is valid only in [readCompressedEdgeAt, baseValidUntil)
    uint64_t baseValidUntil = off->decodingBaseValidUntil;
    uint32_t baseU = off->decodingBaseU;
    uint32_t baseV = off->decodingBaseV;
    uint64_t offsetBuffer[config.PAGESIZE >> 3];
    uint64_t offsetBufferCap = config.PAGESIZE >> 3;
    uint64_t offsetBufferLen = 0;
    uint64_t offsetBufferPoint = 0;

    int baseFile = open(ch->graph->baseFilename, O_RDONLY);
    lseek(baseFile, off->decodingBaseStartAt, SEEK_SET);
    offsetBufferLen = read(baseFile, offsetBuffer, offsetBufferCap << 3) >> 3;

    edgeListLen = edgeListLen / sizeof(CompressedEdge);

    for (int i = 0; i < edgeListLen; i++) {
        uint32_t u = 0;
        uint32_t v = 0;

        // update baseU or baseV
        if (readCompressedEdgeAt == baseValidUntil) {
            // 因為不一定只更新 baseU 可能會更新 baseV
            // 所以最少讀一次，最多讀兩次
            while (baseValidUntil <= readCompressedEdgeAt) {
                while (offsetBufferPoint < offsetBufferLen) {
                    // baseValidUntil = (offsetBuffer[offsetBufferPoint] << 1) >> 17 << 2;
                    baseValidUntil = (offsetBuffer[offsetBufferPoint] & 0x7FFFFFFFFFFF0000UL) >> 14;
                    if (baseValidUntil > readCompressedEdgeAt) {
                        break;
                    }
                    if (offsetBuffer[offsetBufferPoint] & 0x8000000000000000UL) {
                        baseV = (offsetBuffer[offsetBufferPoint] & 0xFFFFUL) << 16;
                    } else {
                        baseU = (offsetBuffer[offsetBufferPoint] & 0xFFFFUL) << 16;
                    }
                    offsetBufferPoint++;
                }
                // if reading at the end of offsetBuffer but baseValidUntil still <= readCompressedEdgeAt
                if (baseValidUntil <= readCompressedEdgeAt) {
                    // assert(offsetBufferPoint == offsetBufferLen);
                    // keep the last element
                    offsetBuffer[0] = offsetBuffer[offsetBufferLen - 1];
                    offsetBufferLen = 1 + (read(baseFile, offsetBuffer + 1, (offsetBufferCap - 1) << 3) >> 3);
                    offsetBufferPoint = 0;
                    if (offsetBufferLen == 1) {
                        baseValidUntil = 0xFFFFFFFFFFFFFFFFUL;
                        break;
                    }
                }
            }
        }

        // decode u and v from compressed u, v;
        u = (uint32_t)(edgeList[i].U) | baseU;
        v = (uint32_t)(edgeList[i].V) | baseV;
        readCompressedEdgeAt += 4;

        uint32_t labelU = vector_GetUint32(ch->label, u);
        uint32_t labelV = vector_GetUint32(ch->label, v);
        if (labelU < labelV) {
            vector_AtomicSetUint32(ch->label, v, labelU);
            *(ch->activity) = *(ch->activity) + 1;
            bitmap_Set(ch->activitiesWriter, graph_GetPartitionID(ch->graph, v));
        }
    }

    close(baseFile);
}

extern inline bool scheduler(const Offset* restrict off, const void* restrict channel) {
    return bitmap_Get(((WCCChannel*)channel)->activitiesReader, off->crossAxis) ? true : false;
}