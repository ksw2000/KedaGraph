#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#include "../simple8b/encoding.h"
#include "../time/time.h"
#include "../util/util.h"
#include "../vector/vector.h"

int sortInIncreasingOrder(const void* a, const void* b) {
    return *((uint64_t*)a) - *((uint64_t*)b);
}

void generateInEdgeList(const Vector* inDegree, const char* input, uint32_t vertices, uint32_t partitions, size_t edgeWeightUnit) {
    const int writeBufferCap = config.IOSIZE / 8;
    int writeBufferLen = 0;
    uint64_t* writeBuffer = calloc(writeBufferCap, sizeof(uint64_t));
    assert(writeBuffer);

    for (uint32_t p = 0; p < partitions; p++) {
        uint32_t begin, end;
        util_GetPartitionRange(vertices, partitions, p, &begin, &end);
        uint32_t* degreeOffset = calloc(end - begin + 1, sizeof(uint32_t));
        assert(degreeOffset);

        uint32_t inEdges = 0;
        for (uint32_t i = begin; i < end; i++) {
            inEdges += vector_GetUint32(inDegree, i);
            degreeOffset[i + 1 - begin] = inEdges;
        }

        char inEdgesOutputFn[64];
        sprintf(inEdgesOutputFn, "inEdges-%u", p);
        int inEdgesOutput = open(util_JoinPath(input, inEdgesOutputFn), O_RDWR | O_CREAT, 0666);
        assert(inEdgesOutput != -1);

        uint64_t* inEdgeList = calloc(inEdges, sizeof(uint64_t));
        assert(inEdgeList);

        size_t edgeSize = sizeof(uint32_t) * 2 + edgeWeightUnit;
        char* edge = malloc(edgeSize);
        assert(edge);

        // read files
        for (uint32_t i = 0; i < partitions; i++) {
            char* readBlock = calloc(strlen(input) + 64, sizeof(char));
            sprintf(readBlock, "%sblock-%u-%u", input, i, p);
            FILE* fd = fopen(readBlock, "rb");
            assert(fd);
            for (int n = fread(edge, edgeSize, 1, fd); n > 0; n = fread(edge, edgeSize, 1, fd)) {
                uint32_t u = *((uint32_t*)(edge));
                uint32_t v = *((uint32_t*)(edge + 4));
                inEdgeList[degreeOffset[v - begin]++] = (uint64_t)u;
            }
            fclose(fd);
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
            qsort(inEdgeList + start, len, sizeof(uint64_t), sortInIncreasingOrder);
        }

        uint64_t delta = 0;
        for (int i = 0; i < inEdges; i++) {
            delta = delta ^ inEdgeList[i] ^ inEdgeList[i];
            inEdgeList[i] = delta ^ inEdgeList[i];
            delta = delta ^ inEdgeList[i];
        }

        // compress by simple8b
        writeBufferLen = 0;
        for (uint32_t i = 0; i < inEdges;) {
            int encoded = Simple8bEncode(inEdgeList + i, inEdges - i, writeBuffer + writeBufferLen);
            i += encoded;
            writeBufferLen++;
            // if writeBufferLen is full
            if (writeBufferLen == writeBufferCap) {
                int n = write(inEdgesOutput, writeBuffer, writeBufferLen * sizeof(uint64_t));
                assert(n == writeBufferLen * sizeof(uint64_t));
                writeBufferLen = 0;
            }
        }

        // write the remain data
        int n = write(inEdgesOutput, writeBuffer, writeBufferLen * sizeof(uint64_t));
        assert(n == writeBufferLen * sizeof(uint64_t));
        writeBufferLen = 0;

        free(inEdgeList);
        free(degreeOffset);
        close(inEdgesOutput);
    }
    free(writeBuffer);
}

void generateOutEdgeList(const Vector* outDegree, const char* input, uint32_t vertices, uint32_t partitions, size_t edgeWeightUnit) {
    const int writeBufferCap = config.IOSIZE / 8;
    int writeBufferLen = 0;
    uint64_t* writeBuffer = calloc(writeBufferCap, sizeof(uint64_t));
    assert(writeBuffer);

    for (uint32_t p = 0; p < partitions; p++) {
        uint32_t begin, end;
        // range is in [begin, end)
        util_GetPartitionRange(vertices, partitions, p, &begin, &end);
        uint32_t* degreeOffset = calloc(end - begin + 1, sizeof(uint32_t));
        assert(degreeOffset);

        uint32_t outEdges = 0;
        for (uint32_t i = begin; i < end; i++) {
            outEdges += vector_GetUint32(outDegree, i);
            degreeOffset[i + 1 - begin] = outEdges;
        }

        char outEdgesOutputFn[64];
        sprintf(outEdgesOutputFn, "outEdges-%u", p);
        int outEdgesOutput = open(util_JoinPath(input, outEdgesOutputFn), O_RDWR | O_CREAT, 0666);
        assert(outEdgesOutput != -1);

        uint64_t* outEdgeList = calloc(outEdges, sizeof(uint64_t));
        assert(outEdgeList);

        size_t edgeSize = sizeof(uint32_t) * 2 + edgeWeightUnit;
        char* edge = malloc(edgeSize);
        assert(edge);

        // read files
        for (uint32_t i = 0; i < partitions; i++) {
            char* readBlock = calloc(strlen(input) + 64, sizeof(char));
            sprintf(readBlock, "%sblock-%u-%u", input, p, i);
            FILE* fd = fopen(readBlock, "rb");
            assert(fd);
            for (int n = fread(edge, edgeSize, 1, fd); n > 0; n = fread(edge, edgeSize, 1, fd)) {
                uint32_t u = *((uint32_t*)(edge));
                uint32_t v = *((uint32_t*)(edge + 4));
                outEdgeList[degreeOffset[u - begin]++] = (uint64_t)v;
            }
            fclose(fd);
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
            qsort(outEdgeList + start, len, sizeof(uint64_t), sortInIncreasingOrder);
        }

        uint64_t delta = 0;
        for (int i = 0; i < outEdges; i++) {
            delta = delta ^ outEdgeList[i] ^ outEdgeList[i];
            outEdgeList[i] = delta ^ outEdgeList[i];
            delta = delta ^ outEdgeList[i];
        }

        // compress by simple8b
        writeBufferLen = 0;
        for (uint32_t i = 0; i < outEdges;) {
            int encoded = Simple8bEncode(outEdgeList + i, outEdges - i, writeBuffer + writeBufferLen);
            i += encoded;
            writeBufferLen++;
            // if writeBufferLen is full
            if (writeBufferLen == writeBufferCap) {
                int n = write(outEdgesOutput, writeBuffer, writeBufferLen * sizeof(uint64_t));
                assert(n == writeBufferLen * sizeof(uint64_t));
                writeBufferLen = 0;
            }
        }

        // write the remain data
        int n = write(outEdgesOutput, writeBuffer, writeBufferLen * sizeof(uint64_t));
        assert(n == writeBufferLen * sizeof(uint64_t));
        writeBufferLen = 0;

        free(outEdgeList);
        free(degreeOffset);
        close(outEdgesOutput);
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
    if (q->len > q->cap) {
        uint32_t* newList = calloc(q->cap << 1, sizeof(uint32_t));
        assert(newList);
        for (int i = q->head; i < q->len; i++) {
            newList[i] = q->list[(q->head + q->len) & (q->cap - 1)];
        }
        free(q->list);
        q->list = newList;
        q->head = 0;
        q->cap = q->cap << 1;
    }
    q->list[(q->head + q->len) & (q->len - 1)] = el;
    q->len++;
}

uint32_t deQueue(struct circularWaitingQueue* q) {
    assert(q->len > 0);
    uint32_t ret = q->list[q->head];
    q->head = (q->head + 1) & (q->cap - 1);
    q->len--;
    return ret;
}

struct bufferOffset {
    uint32_t startVertexID;
    uint32_t endVertexID;
    uint64_t start;
    uint64_t len;
    uint64_t decodedLength;
};

void mergeEdgeList(const Vector* inDegree, const Vector* outDegree, const char* input, uint32_t vertices, uint32_t partitions) {
    int out = open(util_JoinPath(input, "vertex"), O_RDWR | O_CREAT, 0666);
    if (out == -1) {
        perror("open");
        assert(false);
    }
    int outOffsetFd = open(util_JoinPath(input, "vertex-offset"), O_RDWR | O_CREAT, 0666);
    if (outOffsetFd == -1) {
        perror("open");
        assert(false);
    }

    struct bufferOffset offset = {
        .startVertexID = 0,
        .endVertexID = 0,
        .start = 0,
        .len = 0,
        .decodedLength = 0};

    struct circularWaitingQueue* inWQ = newCircularWaitingQueue(1024);
    struct circularWaitingQueue* outWQ = newCircularWaitingQueue(1024);

    char outEdgeFn[64];
    char inEdgeFn[64];
    uint64_t decodedIn[240];
    uint64_t decodedOut[240];

    void* readBuffer = malloc(config.IOSIZE);
    assert(readBuffer);

    uint32_t* writeBuffer = malloc(config.IOSIZE);
    assert(writeBuffer);

    for (uint32_t p = 0; p < partitions; p++) {
        uint32_t decodedDeltaIn = 0;
        uint32_t decodedDeltaOut = 0;
        uint32_t writeBufferLen = 0;

        sprintf(outEdgeFn, "outEdges-%u", p);
        sprintf(inEdgeFn, "inEdges-%u", p);
        int outEdgeFd = open(util_JoinPath(input, outEdgeFn), O_RDONLY);
        assert(outEdgeFd != -1);
        int inEdgeFd = open(util_JoinPath(input, inEdgeFn), O_RDONLY);
        assert(inEdgeFd != -1);

        uint32_t begin, end;
        util_GetPartitionRange(vertices, partitions, p, &begin, &end);
        uint32_t inEdges = 0;
        uint32_t outEdges = 0;
        uint32_t nowProcessing = begin;
        for (uint32_t v = begin; v < end; v++) {
            inEdges += vector_GetUint32(inDegree, v);
            outEdges += vector_GetUint32(outDegree, v);
        }

        while (nowProcessing < end) {
            int n = read(inEdgeFd, readBuffer, config.IOSIZE);
            // assert(write(out, readBuffer, n) == n);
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

            // @TODO 先實作無壓縮版本
            while (vector_GetUint32(inDegree, nowProcessing) <= inWQ->len && vector_GetUint32(outDegree, nowProcessing) <= outWQ->len) {
                if ((writeBufferLen + vector_GetUint32(inDegree, nowProcessing) + vector_GetUint32(outDegree, nowProcessing)) * 4 > config.IOSIZE) {
                    offset.len = writeBufferLen * 4;
                    offset.endVertexID = nowProcessing - 1;
                    write(out, writeBuffer, writeBufferLen * 4);
                    write(outOffsetFd, &offset, sizeof(struct bufferOffset));
                    offset.start = offset.start + offset.len;
                    offset.startVertexID = nowProcessing;
                    writeBufferLen = 0;
                }

                for (int i = 0; i < vector_GetUint32(inDegree, nowProcessing); i++) {
                    writeBuffer[writeBufferLen++] = deQueue(inWQ);
                }

                for (int i = 0; i < vector_GetUint32(outDegree, nowProcessing); i++) {
                    writeBuffer[writeBufferLen++] = deQueue(outWQ);
                }
                nowProcessing++;
            }
        }

        offset.len = writeBufferLen;
        offset.endVertexID = end - 1;
        write(out, writeBuffer, writeBufferLen * 4);
        write(outOffsetFd, &offset, sizeof(struct bufferOffset));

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

    mergeEdgeList(inDegree, outDegree, input, vertices, partitions);

    vector_Close(inDegree);
    vector_Close(outDegree);
}