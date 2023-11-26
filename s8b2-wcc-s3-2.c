#include <stdio.h>

#include "graph/graph.h"
#include "simple8b/decoding32.h"
#include "time/time.h"

struct bufferOffset {
    uint32_t startVertexID;
    uint32_t endVertexID;
    uint64_t start;
    uint64_t len;
    uint32_t numOfPacked;
} buf;

int main() {
    const char* input = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4_with_v/";
    Graph* g = NewGraph(input, Compress_Simple8b2, 8);

    // read offset
    FILE* f = fopen(util_JoinPath(input, "vertex-compressed-offset"), "rb");
    FILE* h = fopen(util_JoinPath(input, "vertex-compressed"), "rb");

    Vector* inDegree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(inDegree, util_JoinPath(input, "indegree.cgraph"));

    Vector* outDegree = NewVector("", true, g->Vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(outDegree, util_JoinPath(input, "outdegree.cgraph"));

    // label
    Vector* label = NewVector(util_JoinPath(input, "label.simple8b2.cgraph"), true, g->Vertices, 4);
    for (int i = 0; i < g->Vertices; i++) {
        vector_SetUint32(label, i, i);
    }

    double start = time_Now();
    int activity = g->Vertices;
    while (activity > 0) {
        fseek(f, 0, SEEK_SET);
        activity = 0;
        for (int n = fread(&buf, sizeof(struct bufferOffset), 1, f); n; n = fread(&buf, sizeof(struct bufferOffset), 1, f)) {
            fseek(h, buf.start, SEEK_SET);
            uint32_t tmp;
            uint64_t* readBuffer = malloc(buf.len);
            assert(readBuffer);
            fread(readBuffer, 8,buf.len/8, h);

            uint32_t* decodedBuffer = malloc(buf.numOfPacked * sizeof(uint32_t));
            for(int i = 0, j = 0; i < buf.numOfPacked; ){
                i += Simple8bDecode(decodedBuffer+i, readBuffer[j]);
                j++;
            }

            uint32_t delta = 0;
            int k = 0;
            for (int i = buf.startVertexID; i <= buf.endVertexID; i++) {
                // process inEdges
                uint32_t s = vector_GetUint32(inDegree, i);
                for (uint32_t j = 0; j < s; j++) {
                    tmp = delta ^ decodedBuffer[k++];
                    delta = tmp;
                    uint32_t labelU = vector_GetUint32(label, tmp);
                    uint32_t labelV = vector_GetUint32(label, i);
                    if (labelU < labelV) {
                        vector_AtomicSetUint32(label, i, labelU);
                        activity = activity + 1;
                    }
                }
                // process outEdges
                uint32_t t = vector_GetUint32(outDegree, i);
                for (uint32_t j = 0; j < t; j++) {
                    tmp = delta ^ decodedBuffer[k++];
                    delta = tmp;
                    uint32_t labelU = vector_GetUint32(label, i);
                    uint32_t labelV = vector_GetUint32(label, tmp);
                    if (labelU < labelV) {
                        vector_AtomicSetUint32(label, tmp, labelU);
                        activity = activity + 1;
                    }
                }
            }

            free(readBuffer);
        }
        printf("activities: %d\n", activity);
    }

    fclose(h);
    fclose(f);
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
}