#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../config/config.h"
#include "../simple8b/encoding.h"
#include "../time/time.h"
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
        int output = open(util_JoinPath(input, outputFn), O_RDWR | O_CREAT, 0666);
        assert(output != -1);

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
        free(degreeOffset);
        close(output);
    }
    free(writeBuffer);
}

struct circularWaitingQueue {
    uint32_t* list;
    int cap;
    int head;
    int len;
};

struct circularWaitingQueue* newCircularWaitingQueue(int initialCap) {
    struct circularWaitingQueue* q = calloc(1, sizeof(struct circularWaitingQueue));
    assert(q);
    q->list = calloc(initialCap, sizeof(uint32_t));
    assert(q->list);
    q->cap = initialCap;
    q->head = 0;
    q->len = 0;
    return q;
}

void enQueue(struct circularWaitingQueue* q, uint32_t el) {
    if (q->len == q->cap) {
        uint32_t* newList = calloc(q->cap << 1, sizeof(uint32_t));
        assert(newList);
        for (int i = 0; i < q->len; i++) {
            newList[i] = q->list[(q->head + i) & (q->cap - 1)];
        }
        free(q->list);
        q->list = newList;
        q->head = 0;
        q->cap = q->cap << 1;
    }
    q->list[(q->head + q->len) & (q->cap - 1)] = el;
    q->len++;
}

uint32_t deQueue(struct circularWaitingQueue* q) {
    assert(q->len > 0);
    assert(q->list);
    assert(q->head >= 0 && q->head < q->cap);
    uint32_t ret = q->list[q->head];
    q->head = (q->head + 1) & (q->cap - 1);
    q->len--;
    return ret;
}

struct stack {
    uint64_t* list;
    int cap;
    int len;
};

static inline struct stack* newStack(int cap) {
    struct stack* s = malloc(sizeof(struct stack));
    assert(s);
    s->list = calloc(cap, sizeof(uint64_t));
    assert(s->list);
    s->cap = cap;
    s->len = 0;
    return s;
}

static inline void push(struct stack* restrict s, uint64_t el) {
    if (s->len == s->cap) {
        s->list = realloc(s->list, (s->cap << 1) * sizeof(uint64_t));
        assert(s->list);
        s->cap = s->cap << 1;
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

struct bufferOffset {
    uint32_t startVertexID;
    uint32_t endVertexID;
    uint64_t start;
    uint64_t len;
    uint64_t decodedLength;
};

void mergeEdgeList(const Vector* inDegree, const Vector* outDegree, const char* input, uint32_t vertices, uint32_t partitions) {
    int out = open(util_JoinPath(input, "vertex-compressed"), O_RDWR | O_CREAT, 0666);
    if (out == -1) {
        perror("open");
        assert(false);
    }
    int outOffsetFd = open(util_JoinPath(input, "vertex-offset-compressed"), O_RDWR | O_CREAT, 0666);
    if (outOffsetFd == -1) {
        perror("open");
        assert(false);
    }

    struct bufferOffset offset = {
        .startVertexID = 0,
        .endVertexID = 0,
        .start = 0,
        .len = 0,
        .decodedLength = 0,
    };

    char outEdgeFn[64];
    char inEdgeFn[64];
    uint64_t decodedIn[240];
    uint64_t decodedOut[240];

    void* readBuffer = malloc(config.IOSIZE);
    assert(readBuffer);

    uint64_t* writeBuffer = malloc(config.IOSIZE);
    assert(writeBuffer);
    int writeBufferCap = config.IOSIZE / 8;

    struct stack* waitingCompression = newStack(256);
    const int compressionThreshold = 240;

    struct circularWaitingQueue* inWQ = newCircularWaitingQueue(2048);
    struct circularWaitingQueue* outWQ = newCircularWaitingQueue(2048);

    for (uint32_t p = 0; p < partitions; p++) {
        uint32_t decodedDeltaIn = 0;
        uint32_t decodedDeltaOut = 0;
        uint32_t writeBufferLen = 0;
        int processed = 0;
        uint64_t delta = 0;
        // assert(inWQ->len == 0);
        // assert(outWQ->len == 0);

        sprintf(outEdgeFn, "outEdges-%u", p);
        int outEdgeFd = open(util_JoinPath(input, outEdgeFn), O_RDONLY);
        assert(outEdgeFd != -1);

        sprintf(inEdgeFn, "inEdges-%u", p);
        int inEdgeFd = open(util_JoinPath(input, inEdgeFn), O_RDONLY);
        assert(inEdgeFd != -1);

        uint32_t begin, end;
        util_GetPartitionRange(vertices, partitions, p, &begin, &end);

        for (uint32_t nowProcessing = begin; nowProcessing < end;) {
            int n = read(inEdgeFd, readBuffer, config.IOSIZE);
            for (int i = 0; i < n; i += 8) {
                int unCompressed = Simple8bDecode(decodedIn, *(uint64_t*)(readBuffer + i));
                for (int j = 0; j < unCompressed; j++) {
                    decodedDeltaIn = decodedDeltaIn ^ decodedIn[j];
                    enQueue(inWQ, decodedDeltaIn);
                }
            }

            n = read(outEdgeFd, readBuffer, config.IOSIZE);
            for (int i = 0; i < n; i += 8) {
                int unCompressed = Simple8bDecode(decodedOut, *(uint64_t*)(readBuffer + i));
                for (int j = 0; j < unCompressed; j++) {
                    decodedDeltaOut = decodedDeltaOut ^ decodedOut[j];
                    enQueue(outWQ, decodedDeltaOut);
                }
            }

            // @TODO 實作有壓縮但沒有取delta的版本
            while (vector_GetUint32(inDegree, nowProcessing) <= inWQ->len && vector_GetUint32(outDegree, nowProcessing) <= outWQ->len) {
                int compressed = 0;
                while (waitingCompression->len - compressed > compressionThreshold) {
                    compressed += Simple8bEncode(waitingCompression->list + compressed, waitingCompression->len - compressed, writeBuffer + writeBufferLen);
                    writeBufferLen++;
                }
                if (compressed > 0) {
                    removeBottom(waitingCompression, compressed);
                }

                // writeBuffer 快爆掉時準備寫入檔案
                if (writeBufferLen + compressionThreshold >= writeBufferCap) {
                    // 必需先將 waitingCompression 裡的值全部寫進 writeBufferLen
                    for (int i = 0; i < waitingCompression->len;) {
                        i += Simple8bEncode(waitingCompression->list + i, waitingCompression->len - i, writeBuffer + writeBufferLen);
                        writeBufferLen++;
                    }
                    // reset waitingCompression
                    waitingCompression->len = 0;

                    offset.len = writeBufferLen << 3;
                    offset.endVertexID = nowProcessing - 1;
                    offset.decodedLength = processed << 2;
                    write(out, writeBuffer, offset.len);
                    write(outOffsetFd, &offset, sizeof(struct bufferOffset));
                    offset.start = offset.start + offset.len;
                    offset.startVertexID = nowProcessing;
                    writeBufferLen = 0;
                    processed = 0;
                    delta = 0;
                }

                uint64_t tmp;
                for (int i = 0; i < vector_GetUint32(inDegree, nowProcessing); i++) {
                    tmp = (uint64_t)deQueue(inWQ);
                    push(waitingCompression, delta ^ tmp);
                    delta = tmp;
                    processed++;
                }

                for (int i = 0; i < vector_GetUint32(outDegree, nowProcessing); i++) {
                    tmp = (uint64_t)deQueue(outWQ);
                    push(waitingCompression, delta ^ tmp);
                    delta = tmp;
                    processed++;
                }

                nowProcessing++;
            }
        }

        // 必需先將 waitingCompression 裡的值全部寫進 writeBufferLen
        for (int i = 0; i < waitingCompression->len;) {
            i += Simple8bEncode(waitingCompression->list + i, waitingCompression->len - i, writeBuffer + writeBufferLen);
            writeBufferLen++;
        }
        // reset waitingCompression
        waitingCompression->len = 0;

        offset.len = writeBufferLen << 3;
        offset.endVertexID = end - 1;
        offset.decodedLength = processed << 2;
        write(out, writeBuffer, offset.len);
        write(outOffsetFd, &offset, sizeof(struct bufferOffset));
        offset.start = offset.start + offset.len;
        offset.startVertexID = end;
        writeBufferLen = 0;
        processed = 0;
        delta = 0;

        close(inEdgeFd);
        close(outEdgeFd);
    }
    free(readBuffer);
    free(writeBuffer);
    close(out);
    close(outOffsetFd);
}

int main() {
    const char* input = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4_with_v/";
    const uint32_t vertices = 4847571;
    const uint32_t partitions = 4;
    const size_t edgeWeightUnit = 0;

    Vector* inDegree = NewVector("", true, vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(inDegree, util_JoinPath(input, "indegree.cgraph"));

    Vector* outDegree = NewVector("", true, vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(outDegree, util_JoinPath(input, "outdegree.cgraph"));

    // generateEdgeList(inDegree, input, vertices, partitions, edgeWeightUnit, "inEdges");
    // generateEdgeList(outDegree, input, vertices, partitions, edgeWeightUnit, "outEdges");
    mergeEdgeList(inDegree, outDegree, input, vertices, partitions);

    vector_Close(inDegree);
    vector_Close(outDegree);
}