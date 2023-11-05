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

void generateInEdgeList(const char* input, uint32_t vertices, uint32_t partitions, size_t edgeWeightUnit) {
    Vector* inDegree = NewVector("", true, vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(inDegree, util_JoinPath(input, "indegree.cgraph"));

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
        for(uint32_t v = end-begin; v >= 1; v--){
            degreeOffset[v] = degreeOffset[v-1];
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
    vector_Close(inDegree);
}

void generateOutEdgeList(const char* input, uint32_t vertices, uint32_t partitions, size_t edgeWeightUnit) {
    Vector* outDegree = NewVector("", true, vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(outDegree, util_JoinPath(input, "outdegree.cgraph"));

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
        for(uint32_t v = end-begin; v >= 1; v--){
            degreeOffset[v] = degreeOffset[v-1];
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
    vector_Close(outDegree);
}

int main() {
    const char* input = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4_with_v/";
    const uint32_t vertices = 4847571;
    const uint32_t partitions = 4;
    const size_t edgeWeightUnit = 0;

    // const char* input = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010_cgraph_p48_5/";
    // const char* input = "/home/inhpc/Documents/data/Twitter2010/";
    // const uint32_t vertices = 41652230;
    // const uint32_t partitions = 48;
    // const size_t edgeWeightUnit = 0;

    generateInEdgeList(input, vertices, partitions, edgeWeightUnit);
    generateOutEdgeList(input, vertices, partitions, edgeWeightUnit);
}