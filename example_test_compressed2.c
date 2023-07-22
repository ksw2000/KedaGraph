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
    Graph* g = NewGraph(Twitter2010);
    char* labelDir = calloc(strlen(Twitter2010) + 32, sizeof(char));
    strcat(labelDir, "label.compressed.cgraph");

    // label
    Vector* label = NewVector(labelDir, true, g->Vertices, 4);
    vector_Open(label);
    for (int i = 0; i < g->Vertices; i++) {
        vector_AtomicSetUint32(label, i, i);
    }

    // initialize
    double start = timer.Now();
    graph_PreProcessForEachGrid(g, CompressedDestinationOrient, 8);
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
        graph_ForEachGrid(g, CompressedDestinationOrient, &channel, scheduler, fg);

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

// extern inline void fg(const Offset* off, const void* rawEdgeList, int edgeListLen, const void* channel) {
//     CompressedEdge* edgeList = (CompressedEdge*)rawEdgeList;
//     WCCChannel* ch = (WCCChannel*)channel;
//     uint64 readAt = off->offset;
//     uint64 next = off->decodingNext;
//     uint32 baseU = off->decodingBaseU;
//     uint32 baseV = off->decodingBaseV;
//     uint64 offsetBuffer;

//     // 先嘗試對齊 offsetFile 使得讀取 offsetFile 的指標指向 row/col 的指標為 readAt
//     FILE* offsetFile = fopen(ch->graph->offsetFilename, "rb");
//     fseek(offsetFile, off->decodingOffset, SEEK_SET);

//     // check
//     // fread(&offsetBuffer, 8, 1, offsetFile);
//     // if (offsetBuffer & 0x8000000000000000UL) {
//     //     uint32 baseV2 = (offsetBuffer & 0x000000000000FFFFUL) << 16;
//     //     if (baseV2 != baseV) {
//     //         printf("decodingOffset: %llx\nblock%d-%d ID: %d\nbaseV2:%8x baseV:%8x\n",
//     //                off->decodingOffset, off->crossAxis, off->mainAxis, off->offsetID, baseV2, baseV);
//     //     }
//     //     assert(baseV2 == baseV);
//     // } else {
//     //     uint32 baseU2 = (offsetBuffer & 0x000000000000FFFFUL) << 16;
//     //     if (baseU2 != baseU) {
//     //         printf("decodingOffset: %llx\nblock%d-%d ID: %d\nbaseU2:%8x baseU:%8x\n",
//     //                off->decodingOffset, off->crossAxis, off->mainAxis, off->offsetID, baseU2, baseU);
//     //     }
//     //     assert(baseU2 == baseU);
//     // }
//     // checkEnd
//     // fseek(offsetFile, -8, SEEK_CUR);

//     edgeListLen = edgeListLen / sizeof(CompressedEdge);

//     for (int i = 0; i < edgeListLen; i++) {
//         uint32 u = 0;
//         uint32 v = 0;
//         // 當 readAt 移動到 next 時，表示必需取得新的 baseU 或 baseV
//         if (readAt < next) {
//             u = (uint32)(edgeList[i].U) | baseU;
//             v = (uint32)(edgeList[i].V) | baseV;
//             readAt += 4;
//         } else if (readAt == next) {
//             // update baseU or baseV
//             // 因為不一定只更新 baseU 可能會更新 baseV
//             // 所以最少讀一次，最多讀兩次
//             while (1) {
//                 int n = fread(&offsetBuffer, 8, 1, offsetFile);
//                 if (n == 0) {
//                     next = 0xFFFFFFFFFFFFFFFFUL;
//                     fseek(offsetFile, -8, SEEK_CUR);
//                     break;
//                 }
//                 next = (offsetBuffer << 1) >> 17;
//                 if (next > readAt) {
//                     // 當 next > readAt 時，內容做廢僅保留 next 值
//                     fseek(offsetFile, -8, SEEK_CUR);
//                     break;
//                 }
//                 if (offsetBuffer & 0x8000000000000000UL) {
//                     baseV = (offsetBuffer & 0x000000000000FFFFUL) << 16;
//                 } else {
//                     baseU = (offsetBuffer & 0x000000000000FFFFUL) << 16;
//                 }
//             }
//             u = (uint32)(edgeList[i].U) | baseU;
//             v = (uint32)(edgeList[i].V) | baseV;
//             readAt += 4;
//         } else {
//             assert(false);
//         }

//         uint32 labelU = vector_GetUint32(ch->label, u);
//         uint32 labelV = vector_GetUint32(ch->label, v);
//         if (labelU < labelV) {
//             vector_AtomicSetUint32(ch->label, v, labelU);
//             *(ch->activity) = *(ch->activity) + 1;
//             bitmap_Set(ch->activitiesWriter, graph_GetPartitionID(ch->graph, v));
//         }
//     }
// }

extern inline void fg(const Offset* off, const void* rawEdgeList, int edgeListLen, const void* channel) {
    CompressedEdge* edgeList = (CompressedEdge*)rawEdgeList;
    WCCChannel* ch = (WCCChannel*)channel;
    uint64 readAt = off->offset;
    uint64 next = off->decodingNext;
    uint32 baseU = off->decodingBaseU;
    uint32 baseV = off->decodingBaseV;
    uint64 offsetBuffer[512];
    uint64 offsetBufferPoint = 0;
    uint64 offsetBufferLen = 0;
    uint64 offsetBufferCap = 512;

    // 先嘗試對齊 offsetFile 使得讀取 offsetFile 的指標指向 row/col 的指標為 readAt
    int offsetFile = open(ch->graph->offsetFilename, O_RDONLY);
    lseek(offsetFile, off->decodingOffset, SEEK_SET);
    offsetBufferLen = read(offsetFile, offsetBuffer, offsetBufferCap << 3) >> 3;

    edgeListLen = edgeListLen / sizeof(CompressedEdge);
    // for debugging
    // int readNext = 0;

    for (int i = 0; i < edgeListLen; i++) {
        uint32 u = 0;
        uint32 v = 0;

        if (readAt == next) {
            // update baseU or baseV
            // 因為不一定只更新 baseU 可能會更新 baseV
            // 所以最少讀一次，最多讀兩次
        again:
            while (offsetBufferPoint < offsetBufferLen) {
                next = (offsetBuffer[offsetBufferPoint] << 1) >> 17;
                if (next > readAt) {
                    // 當 next > readAt 時，內容做廢僅保留 next 值
                    // 讀入下一個區塊
                    // int j = 0;
                    // for(int k = offsetBufferPoint; k < offsetBufferLen; k++){
                    //     offsetBuffer[j] = offsetBuffer[k];
                    //     j++;
                    // }
                    // // [ 0........ j-1 j ....]
                    // //   ^__________^
                    // //   original data
                    // offsetBufferPoint = 0;
                    // int n = read(offsetFile, offsetBuffer + j, (offsetBufferCap - j + 1)*8);
                    // offsetBufferLen = j-1 + (n >> 3);
                    break;
                }
                if (offsetBuffer[offsetBufferPoint] & 0x8000000000000000UL) {
                    baseV = (offsetBuffer[offsetBufferPoint] & 0x000000000000FFFFUL) << 16;
                } else {
                    baseU = (offsetBuffer[offsetBufferPoint] & 0x000000000000FFFFUL) << 16;
                }
                offsetBufferPoint++;
            }
            if (next <= readAt) {
                assert(offsetBufferPoint == offsetBufferLen);
                // readNext++;
                offsetBuffer[0] = offsetBuffer[offsetBufferLen-1];
                offsetBufferLen = 1 + (read(offsetFile, offsetBuffer+1, (offsetBufferCap-1) << 3) >> 3);
                offsetBufferPoint = 0;
                if (offsetBufferLen == 1) {
                    next = 0xFFFFFFFFFFFFFFFFUL;
                } else {
                    goto again;
                }
            }
        }
        u = (uint32)(edgeList[i].U) | baseU;
        v = (uint32)(edgeList[i].V) | baseV;
        readAt += 4;

        uint32 labelU = vector_GetUint32(ch->label, u);
        uint32 labelV = vector_GetUint32(ch->label, v);
        if (labelU < labelV) {
            vector_AtomicSetUint32(ch->label, v, labelU);
            *(ch->activity) = *(ch->activity) + 1;
            bitmap_Set(ch->activitiesWriter, graph_GetPartitionID(ch->graph, v));
        }
    }
    // if(readNext){
    //     printf("readNext: %d\n", readNext);
    // }
}

extern inline bool scheduler(const Offset* off, const void* channel) {
    return bitmap_Get(((WCCChannel*)channel)->activitiesReader, off->crossAxis) ? true : false;
}