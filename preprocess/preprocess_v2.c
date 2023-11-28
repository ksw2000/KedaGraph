#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../config/config.h"
#include "../simple8b/encoding.h"
#include "../time/time.h"
#include "../util/circularQueue.h"
#include "../util/util.h"
#include "../vector/vector.h"

int sortInIncreasingOrder(const void* a, const void* b) {
    return *((uint64_t*)a) - *((uint64_t*)b);
}

void generateEdgeList(const Vector* degree, const char* input, uint32_t vertices, uint32_t partitions, size_t edgeWeightUnit, const char* mode) {
    const int writeBufferCap = config.IOSIZE / 8;
    int writeBufferLen = 0;
    uint64_t* writeBuffer = calloc(writeBufferCap, sizeof(uint64_t));
    assert(writeBuffer);

    for (uint32_t p = 0; p < partitions; p++) {
        uint32_t begin, end;
        util_GetPartitionRange(vertices, partitions, p, &begin, &end);
        uint32_t* degreeOffset = calloc(end - begin + 1, sizeof(uint32_t));
        assert(degreeOffset);

        uint32_t edges = 0;
        for (uint32_t i = begin; i < end; i++) {
            edges += vector_GetUint32(degree, i);
            degreeOffset[i + 1 - begin] = edges;
        }

        char outputFn[64];
        sprintf(outputFn, "%s-%u", mode, p);
        char* outputFilename = util_JoinPath(input, outputFn);
        int output = open(outputFilename, O_RDWR | O_CREAT, 0666);
        assert(output != -1);
        free(outputFilename);

        uint64_t* edgeList = calloc(edges, sizeof(uint64_t));
        assert(edgeList);

        size_t edgeSize = sizeof(uint32_t) * 2 + edgeWeightUnit;
        void* edge = malloc(edgeSize);
        assert(edge);

        // read files
        if (!strcmp(mode, "inEdges")) {
            for (uint32_t i = 0; i < partitions; i++) {
                char* readBlock = calloc(strlen(input) + 64, sizeof(char));
                sprintf(readBlock, "%sblock-%u-%u", input, i, p);
                FILE* fd = fopen(readBlock, "rb");
                assert(fd);
                free(readBlock);
                for (int n = fread(edge, edgeSize, 1, fd); n > 0; n = fread(edge, edgeSize, 1, fd)) {
                    uint32_t u = *((uint32_t*)(edge));
                    uint32_t v = *((uint32_t*)(edge + 4));
                    edgeList[degreeOffset[v - begin]++] = (uint64_t)u;
                }
                fclose(fd);
            }
        } else {
            for (uint32_t i = 0; i < partitions; i++) {
                char* readBlock = calloc(strlen(input) + 64, sizeof(char));
                sprintf(readBlock, "%sblock-%u-%u", input, p, i);
                FILE* fd = fopen(readBlock, "rb");
                assert(fd);
                free(readBlock);
                for (int n = fread(edge, edgeSize, 1, fd); n > 0; n = fread(edge, edgeSize, 1, fd)) {
                    uint32_t u = *((uint32_t*)(edge));
                    uint32_t v = *((uint32_t*)(edge + 4));
                    edgeList[degreeOffset[u - begin]++] = (uint64_t)v;
                }
                fclose(fd);
            }
        }

        // rollback
        for (uint32_t v = end - begin; v >= 1; v--) {
            degreeOffset[v] = degreeOffset[v - 1];
        }
        degreeOffset[0] = 0;

        // sorting
        for (uint32_t v = begin; v < end; v++) {
            uint32_t start = degreeOffset[v - begin];
            uint32_t len = degreeOffset[v - begin + 1] - start;
            qsort(edgeList + start, len, sizeof(uint64_t), sortInIncreasingOrder);
        }

        // compute delta
        uint64_t delta = 0;
        for (int i = 0; i < edges; i++) {
            edgeList[i] = delta ^ edgeList[i];
            delta = delta ^ edgeList[i];
        }

        // compress by simple8b
        writeBufferLen = 0;
        for (uint32_t i = 0; i < edges;) {
            int encoded = Simple8bEncode(edgeList + i, edges - i, writeBuffer + writeBufferLen);
            i += encoded;
            writeBufferLen++;
            // if writeBufferLen is full
            if (writeBufferLen == writeBufferCap) {
                int n = write(output, writeBuffer, writeBufferLen * sizeof(uint64_t));
                assert(n == writeBufferLen * sizeof(uint64_t));
                writeBufferLen = 0;
            }
        }

        // write the remain data
        int n = write(output, writeBuffer, writeBufferLen * sizeof(uint64_t));
        assert(n == writeBufferLen * sizeof(uint64_t));
        writeBufferLen = 0;

        free(edgeList);
        free(edge);
        free(degreeOffset);
        close(output);
    }
    free(writeBuffer);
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

struct bufferOffset {
    uint32_t startVertexID;
    uint32_t numOfPacked;
    uint64_t start;
    uint64_t len;
};

void mergeEdgeList(const Vector* restrict inDegree, const Vector* restrict outDegree, const char* input, uint32_t vertices, uint32_t partitions, bool align) {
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
    uint64_t decodedIn[240];
    uint64_t decodedOut[240];

    void* readBuffer = malloc(config.IOSIZE);
    assert(readBuffer);

    const int writeBufferCap = config.IOSIZE >> 3;
    uint64_t* writeBuffer = calloc(writeBufferCap, sizeof(uint64_t));
    assert(writeBuffer);

    struct stack* waitingCompression = newStack(256);
    const int compressionThreshold = 256;
    uint64_t writtenBytes;  // used for check if write() is successful

    CircularQueue* inWQ = NewCircularQueue(2048);
    CircularQueue* outWQ = NewCircularQueue(2048);

    int writeBufferLen = 0;
    int processed = 0;
    uint64_t delta = 0;

    for (uint32_t p = 0; p < partitions; p++) {
        uint32_t decodedDeltaIn = 0;
        uint32_t decodedDeltaOut = 0;

        sprintf(outEdgeFn, "outEdges-%u", p);
        char* outEdgeFilename = util_JoinPath(input, outEdgeFn);
        int outEdgeFd = open(outEdgeFilename, O_RDONLY);
        assert(outEdgeFd != -1);
        free(outEdgeFilename);

        sprintf(inEdgeFn, "inEdges-%u", p);
        char* inEdgeFilename = util_JoinPath(input, inEdgeFn);
        int inEdgeFd = open(inEdgeFilename, O_RDONLY);
        assert(inEdgeFd != -1);
        free(inEdgeFilename);

        uint32_t begin, end;
        util_GetPartitionRange(vertices, partitions, p, &begin, &end);

        for (uint32_t nowProcessing = begin; nowProcessing < end;) {
            int n = read(inEdgeFd, readBuffer, config.IOSIZE);
            for (int i = 0; i < n; i += 8) {
                int unCompressed = Simple8bDecode(decodedIn, *(uint64_t*)(readBuffer + i));
                for (int j = 0; j < unCompressed; j++) {
                    decodedDeltaIn = decodedDeltaIn ^ decodedIn[j];
                    circularQueue_EnQueue(inWQ, decodedDeltaIn);
                }
            }

            n = read(outEdgeFd, readBuffer, config.IOSIZE);
            for (int i = 0; i < n; i += 8) {
                int unCompressed = Simple8bDecode(decodedOut, *(uint64_t*)(readBuffer + i));
                for (int j = 0; j < unCompressed; j++) {
                    decodedDeltaOut = decodedDeltaOut ^ decodedOut[j];
                    circularQueue_EnQueue(outWQ, decodedDeltaOut);
                }
            }

            int inEdges = vector_GetUint32(inDegree, nowProcessing);
            int outEdges = vector_GetUint32(outDegree, nowProcessing);
            while (inEdges <= inWQ->len && outEdges <= outWQ->len) {
                // 將 waitingCompression 寫入 writeBuffer
                int compressed = 0;
                // while (writeBufferLen + compressionThreshold <= writeBufferCap && waitingCompression->len - compressed > 0) {
                while (waitingCompression->len - compressed > compressionThreshold) {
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
                for (int i = 0; i < vector_GetUint32(inDegree, nowProcessing); i++) {
                    tmp = (uint64_t)circularQueue_DeQueue(inWQ);
                    push(waitingCompression, delta ^ tmp);
                    delta = tmp;
                    processed++;
                }

                for (int i = 0; i < vector_GetUint32(outDegree, nowProcessing); i++) {
                    tmp = (uint64_t)circularQueue_DeQueue(outWQ);
                    push(waitingCompression, delta ^ tmp);
                    delta = tmp;
                    processed++;
                }

                nowProcessing++;
                if (nowProcessing < end) {
                    inEdges = vector_GetUint32(inDegree, nowProcessing);
                    outEdges = vector_GetUint32(outDegree, nowProcessing);
                } else {
                    break;
                }
            }
        }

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
    free(readBuffer);
    free(writeBuffer);
    close(out);
    close(outOffsetFd);
}

int main() {
    // const char* input = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4/";
    // const uint32_t vertices = 4847571;
    // const uint32_t partitions = 4;
    // const size_t edgeWeightUnit = 0;

    const char* input = "/home/inhpc/Documents/data/Twitter2010_cgraph_p48_3/";
    const uint32_t vertices = 41652230;
    const uint32_t partitions = 48;
    const size_t edgeWeightUnit = 0;

    Vector* inDegree = NewVector("", true, vertices, sizeof(uint32_t));
    char* inDegreeMappingFn = util_JoinPath(input, "indegree.cgraph");
    vector_MMapFileToMemory(inDegree, inDegreeMappingFn);
    free(inDegreeMappingFn);

    Vector* outDegree = NewVector("", true, vertices, sizeof(uint32_t));
    char* outDegreeMappingFn = util_JoinPath(input, "outdegree.cgraph");
    vector_MMapFileToMemory(outDegree, outDegreeMappingFn);
    free(outDegreeMappingFn);

    generateEdgeList(inDegree, input, vertices, partitions, edgeWeightUnit, "inEdges");
    printf("generateEdgeList inEdges: done\n");
    generateEdgeList(outDegree, input, vertices, partitions, edgeWeightUnit, "outEdges");
    printf("generateEdgeList outEdges: done\n");
    mergeEdgeList(inDegree, outDegree, input, vertices, partitions, true);

    vector_Close(inDegree);
    free(inDegree);
    vector_Close(outDegree);
    free(outDegree);
}