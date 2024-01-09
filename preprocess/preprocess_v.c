#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../config/config.h"
#include "../graph/graph.h"
#include "../graph/offset.h"
#include "../time/time.h"
#include "../util/circularQueue.h"
#include "../util/util.h"
#include "../vector/vector.h"

int sortInIncreasingOrder(const void* a, const void* b) {
    return *((uint32_t*)a) - *((uint32_t*)b);
}

struct generateEdgeListForShardPChannel {
    uint32_t p;
    size_t sizeOfEdgeWeight;
    void* output;
    uint32_t begin;
    Vector* degreeOffset;
    const char* mode;  // "inEdges" / "outEdges"
};

bool schedulerForShardP(const Offset* off, void* channel) {
    struct generateEdgeListForShardPChannel* ch = channel;
    return off->mainAxis == ch->p;
}

static inline void fe(const WeightedEdge* restrict eList, int eLen, void* channel) {
    struct generateEdgeListForShardPChannel* ch = channel;
    if (!strcmp(ch->mode, "inEdges")) {
        for (int i = 0; i < eLen; i++) {
            const WeightedEdge e = eList[i];
            uint32_t index = vector_GetUint32(ch->degreeOffset, e.V - ch->begin);
            index = index * (sizeof(uint32_t) + ch->sizeOfEdgeWeight);
            // copy vertex
            memcpy(ch->output + index, &e.U, sizeof(uint32_t));
            // copy edge weight
            memcpy(ch->output + index + sizeof(uint32_t), e.W, ch->sizeOfEdgeWeight);
            vector_AtomicAddUint32(ch->degreeOffset, e.V - ch->begin, 1);
        }
    } else {
        for (int i = 0; i < eLen; i++) {
            const WeightedEdge e = eList[i];
            uint32_t index = vector_GetUint32(ch->degreeOffset, e.U - ch->begin);
            index = index * (sizeof(uint32_t) + ch->sizeOfEdgeWeight);
            // copy vertex
            memcpy(ch->output + index, &e.V, sizeof(uint32_t));
            // copy edge weight
            memcpy(ch->output + index + sizeof(uint32_t), e.W, ch->sizeOfEdgeWeight);
            vector_AtomicAddUint32(ch->degreeOffset, e.U - ch->begin, 1);
        }
    }
}

void generateEdgeListForShardP(const Offset* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel) {
    struct generateEdgeListForShardPChannel* ch = channel;
    simple8bDecodeWeightedEdgeStream((uint64_t*)compressedEdgeList, compressedEdgeLen >> 3, edgeWeightList, ch->sizeOfEdgeWeight, fe, channel);
}

// create inEdges-P consists of consecutive 4+sizeOfEdgeWeight bytes
// the first 4 bytes is vertexID and the remain bytes stores the corresponding weight
// there are 2 kinds of mode, "inEdges" and "outEdges"
void generateEdgeList(const Vector* degree, const char* input, int threads, size_t sizeOfEdgeWeight, const char* mode) {
    Graph* g = NewGraph(input, Compress_Simple8b2);
    GridStreamer* streamer = streamer_NewGridStreamer(g, !strcmp(mode, "inEdges") ? DestinationOrient : SourceOrient, threads);
    struct generateEdgeListForShardPChannel ch;
    for (uint32_t p = 0; p < g->Partitions; p++) {
        // get the begin vertexID & end vertexID of the partition `p`
        uint32_t begin, end;
        util_GetPartitionRange(g->Vertices, g->Partitions, p, &begin, &end);

        // create output file
        char outputFn[64];
        sprintf(outputFn, "%s-%u", mode, p);

        ch.p = p;
        ch.degreeOffset = NewVector("", true, end - begin + 1, sizeof(uint32_t));
        uint32_t edges = 0;
        for (uint32_t i = begin; i < end; i++) {
            edges += vector_GetUint32(degree, i);
            vector_SetUint32(ch.degreeOffset, i + 1 - begin, edges);
        }
        ch.output = calloc(edges, sizeof(uint32_t) + g->SizeOfEdgeWeight);
        ch.sizeOfEdgeWeight = g->SizeOfEdgeWeight;
        ch.begin = begin;
        ch.mode = mode;

        streamer_ForEachGrid(streamer, schedulerForShardP, generateEdgeListForShardP, &ch);

        // rollback
        for (uint32_t v = end - begin; v >= 1; v--) {
            vector_SetUint32(ch.degreeOffset, v, vector_GetUint32(ch.degreeOffset, v - 1));
        }
        vector_SetUint32(ch.degreeOffset, 0, 0);

        // sort by vertex
        for (uint32_t i = begin; i < end; i++) {
            uint32_t start = vector_GetUint32(ch.degreeOffset, i - begin);
            uint32_t len = vector_GetUint32(ch.degreeOffset, i - begin + 1) - start;
            qsort(ch.output + start * (g->SizeOfEdgeWeight + sizeof(uint32_t)), len, g->SizeOfEdgeWeight + sizeof(uint32_t), sortInIncreasingOrder);
        }

        char* outputFilename = util_JoinPath(input, outputFn);
        int outputFd = open(outputFilename, O_RDWR | O_CREAT, 0666);
        assert(outputFd != -1);
        free(outputFilename);
        uint64_t writingBytes = (uint64_t)(edges) * (sizeof(uint32_t) + g->SizeOfEdgeWeight);
        uint64_t written = write(outputFd, ch.output, writingBytes);
        assert(written == writingBytes);
        close(outputFd);
        free(ch.output);
        vector_Close(ch.degreeOffset);
        free(ch.degreeOffset);
    }

    streamer_FreeGridStreamer(streamer);
    free(streamer);
    graph_Free(g);
    free(g);
}

struct stack {
    uint64_t* list;
    int cap;
    int len;
};

static inline struct stack* newStack(int cap) {
    struct stack* s = malloc(sizeof(struct stack));
    assert(s);
    s->list = malloc(cap * sizeof(uint64_t));
    assert(s->list);
    s->cap = cap;
    s->len = 0;
    return s;
}

static inline void push(struct stack* restrict s, uint64_t el) {
    if (s->len == s->cap) {
        s->cap = s->cap << 1;
        uint64_t* newList = realloc(s->list, s->cap * sizeof(uint64_t));
        assert(newList);
        s->list = newList;
    }
    s->list[s->len] = el;
    s->len++;
}

static inline void removeBottom(struct stack* restrict s, int len) {
    for (int i = len; i < s->len; i++) {
        s->list[i - len] = s->list[i];
    }
    s->len = s->len - len;
}

static inline void freeStack(struct stack* s) {
    free(s->list);
}

struct __attribute__((__packed__)) bufferOffset {
    uint32_t startVertexID;
    uint32_t numOfPacked;
    uint64_t start;
    uint64_t len;
};

void mergeEdgeList(const Vector* restrict inDegree, const Vector* restrict outDegree, const char* input, uint32_t vertices, uint32_t partitions, size_t sizeOfEdgeWeight, bool align) {
    char* outFn = util_JoinPath(input, "vertex-compressed");
    int out = open(outFn, O_RDWR | O_CREAT, 0666);
    if (out == -1) {
        perror("open");
        assert(false);
    }
    free(outFn);

    char* outOffsetFn = util_JoinPath(input, "vertex-compressed-offset");
    int outOffsetFd = open(outOffsetFn, O_RDWR | O_CREAT, 0666);
    if (outOffsetFd == -1) {
        perror("open");
        assert(false);
    }
    free(outOffsetFn);

    struct bufferOffset offset = {
        .startVertexID = 0,
        .numOfPacked = 0,
        .start = 0,
        .len = 0,
    };

    char outEdgeFn[64];
    char inEdgeFn[64];

    const int writeBufferCap = config.IOSIZE >> 3;
    uint64_t* writeBuffer = calloc(writeBufferCap, sizeof(uint64_t));
    assert(writeBuffer);

    struct stack* waitingCompression = newStack(256);
    uint64_t writtenBytes;  // used for check if write() is successful

    CircularQueue* inWQ = NewCircularQueue(config.IOSIZE);
    CircularQueue* outWQ = NewCircularQueue(config.IOSIZE);

    int writeBufferLen = 0;
    int processed = 0;
    uint64_t delta = 0;

    FILE* outputWeight = NULL;
    if (sizeOfEdgeWeight > 0) {
        char* outputWeightFn = util_JoinPath(input, "vertex-centric-edge-weight");
        outputWeight = fopen(outputWeightFn, "wb");
        assert(outputWeight);
        free(outputWeightFn);
    }

    for (uint32_t p = 0; p < partitions; p++) {
        // STEP1: Read outEdges and inEdges from disk
        sprintf(outEdgeFn, "outEdges-%u", p);
        char* outEdgeFilename = util_JoinPath(input, outEdgeFn);
        int outEdgeFd = open(outEdgeFilename, O_RDONLY);
        assert(outEdgeFd != -1);
        free(outEdgeFilename);
        uint64_t outEdgeFileSize = lseek(outEdgeFd, 0, SEEK_END);
        lseek(outEdgeFd, 0, SEEK_SET);

        sprintf(inEdgeFn, "inEdges-%u", p);
        char* inEdgeFilename = util_JoinPath(input, inEdgeFn);
        int inEdgeFd = open(inEdgeFilename, O_RDONLY);
        assert(inEdgeFd != -1);
        free(inEdgeFilename);
        uint64_t inEdgeFileSize = lseek(inEdgeFd, 0, SEEK_END);
        lseek(inEdgeFd, 0, SEEK_SET);

        void* outEdgesAddress = mmap(NULL, outEdgeFileSize, PROT_READ, MAP_PRIVATE, outEdgeFd, 0);
        int outEdgesAddressIndex = 0;
        void* inEdgesAddress = mmap(NULL, inEdgeFileSize, PROT_READ, MAP_PRIVATE, inEdgeFd, 0);
        int inEdgesAddressIndex = 0;

        uint32_t begin, end;
        util_GetPartitionRange(vertices, partitions, p, &begin, &end);

        for (uint32_t nowProcessing = begin; nowProcessing < end;) {
            int inEdges = vector_GetUint32(inDegree, nowProcessing);
            int outEdges = vector_GetUint32(outDegree, nowProcessing);
            for (int i = 0; i < inEdges; i++) {
                circularQueue_EnQueue(inWQ, *(uint32_t*)(inEdgesAddress + inEdgesAddressIndex));
                inEdgesAddressIndex += sizeof(uint32_t);
                if (sizeOfEdgeWeight) {
                    fwrite(inEdgesAddress + inEdgesAddressIndex, sizeOfEdgeWeight, 1, outputWeight);
                }
                inEdgesAddressIndex += sizeOfEdgeWeight;
            }
            for (int i = 0; i < outEdges; i++) {
                circularQueue_EnQueue(outWQ, *(uint32_t*)(outEdgesAddress + outEdgesAddressIndex));
                outEdgesAddressIndex += sizeof(uint32_t);
                if (sizeOfEdgeWeight) {
                    fwrite(outEdgesAddress + outEdgesAddressIndex, sizeOfEdgeWeight, 1, outputWeight);
                }
                outEdgesAddressIndex += sizeOfEdgeWeight;
            }
            // If the waitingQueue is largeEnough for next step encoding and writing
            while (inEdges <= inWQ->len && outEdges <= outWQ->len) {
                // when waitingCompression is larger than 240, try to compress
                int compressed = 0;
                while (waitingCompression->len - compressed > 240) {
                    compressed += Simple8bEncode(waitingCompression->list + compressed, waitingCompression->len - compressed, writeBuffer + writeBufferLen);
                    writeBufferLen++;
                    assert(writeBufferLen <= writeBufferCap);
                }
                if (compressed > 0) {
                    removeBottom(waitingCompression, compressed);
                }

                // Flush `writeBuffer` to the file when the `writeBuffer` before it overflows.
                int threshold = nowProcessing + 1 < end ? vector_GetUint32(inDegree, nowProcessing + 1) + vector_GetUint32(outDegree, nowProcessing + 1) : 0;
                if (writeBufferLen + waitingCompression->len + threshold >= writeBufferCap) {
                    // The values in `waitingCompression` must be written to `writeBufferLen` first.
                    for (int i = 0; i < waitingCompression->len;) {
                        i += Simple8bEncode(waitingCompression->list + i, waitingCompression->len - i, writeBuffer + writeBufferLen);
                        writeBufferLen++;
                        assert(writeBufferLen <= writeBufferCap);
                    }
                    // reset `waitingCompression`
                    waitingCompression->len = 0;

                    offset.len = align ? writeBufferCap << 3 : writeBufferLen << 3;
                    offset.numOfPacked = processed;

                    writtenBytes = write(out, writeBuffer, offset.len);
                    assert(writtenBytes == offset.len);
                    writtenBytes = write(outOffsetFd, &offset, sizeof(struct bufferOffset));
                    assert(writtenBytes == sizeof(struct bufferOffset));

                    offset.start = offset.start + offset.len;
                    offset.startVertexID = nowProcessing;
                    writeBufferLen = 0;
                    processed = 0;
                    delta = 0;
                }

                uint64_t tmp;
                for (uint32_t i = 0; i < vector_GetUint32(inDegree, nowProcessing); i++) {
                    tmp = (uint64_t)circularQueue_DeQueue(inWQ);
                    push(waitingCompression, delta ^ tmp);
                    delta = tmp;
                    processed++;
                }

                for (uint32_t i = 0; i < vector_GetUint32(outDegree, nowProcessing); i++) {
                    tmp = (uint64_t)circularQueue_DeQueue(outWQ);
                    push(waitingCompression, delta ^ tmp);
                    delta = tmp;
                    processed++;
                }

                nowProcessing++;
                if (nowProcessing >= end) {
                    break;
                }
                inEdges = vector_GetUint32(inDegree, nowProcessing);
                outEdges = vector_GetUint32(outDegree, nowProcessing);
            }
        }

        munmap(inEdgesAddress, inEdgeFileSize);
        munmap(outEdgesAddress, outEdgeFileSize);
        close(inEdgeFd);
        close(outEdgeFd);
        printf("complete partition: %u\n", p);
    }

    // The values in `waitingCompression` must be written to `writeBufferLen` first.
    for (int i = 0; i < waitingCompression->len;) {
        i += Simple8bEncode(waitingCompression->list + i, waitingCompression->len - i, writeBuffer + writeBufferLen);
        writeBufferLen++;
    }

    offset.len = writeBufferLen << 3;
    offset.numOfPacked = processed;

    writtenBytes = write(out, writeBuffer, offset.len);
    assert(writtenBytes == offset.len);
    writtenBytes = write(outOffsetFd, &offset, sizeof(struct bufferOffset));
    assert(writtenBytes == sizeof(struct bufferOffset));

    circularQueue_Free(inWQ);
    free(inWQ);
    circularQueue_Free(outWQ);
    free(outWQ);
    freeStack(waitingCompression);
    free(waitingCompression);
    free(writeBuffer);
    close(out);
    close(outOffsetFd);

    if (outputWeight) {
        fclose(outputWeight);
    }
}

int main() {
    const char* input = "/home/inhpc/Documents/data/cgraph/LiveJournal_with_weight_p4";
    const uint32_t vertices = 4847571;
    const uint32_t partitions = 4;
    const size_t sizeOfEdgeWeight = 4;

    // const char* input = "/home/inhpc/Documents/data/Twitter2010_cgraph_p48/";
    // const uint32_t vertices = 41652230;
    // const uint32_t partitions = 48;
    // const size_t sizeOfEdgeWeight = 0;

    Vector* inDegree = NewVector("", true, vertices, sizeof(uint32_t));
    char* inDegreeMappingFn = util_JoinPath(input, "in-degree.vector4");
    vector_MMapFileToMemory(inDegree, inDegreeMappingFn);
    free(inDegreeMappingFn);

    Vector* outDegree = NewVector("", true, vertices, sizeof(uint32_t));
    char* outDegreeMappingFn = util_JoinPath(input, "out-degree.vector4");
    vector_MMapFileToMemory(outDegree, outDegreeMappingFn);
    free(outDegreeMappingFn);

    generateEdgeList(inDegree, input, 8, sizeOfEdgeWeight, "inEdges");
    printf("generateEdgeList inEdges: done\n");
    generateEdgeList(outDegree, input, 8, sizeOfEdgeWeight, "outEdges");
    printf("generateEdgeList outEdges: done\n");
    mergeEdgeList(inDegree, outDegree, input, vertices, partitions, sizeOfEdgeWeight, true);

    vector_Close(inDegree);
    free(inDegree);
    vector_Close(outDegree);
    free(outDegree);
}