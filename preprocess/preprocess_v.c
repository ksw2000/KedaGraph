#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#include "../time/time.h"
#include "../util/util.h"
#include "../vector/vector.h"

void generateInEdgeList(const Vector* restrict newToOldMapper, const char* input, uint32_t vertices, uint32_t partitions, size_t edgeWeightUnit) {
    Vector* inDegree = NewVector("", true, vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(inDegree, util_JoinPath(input, "indegree.cgraph"));

    for (uint32_t p = 0; p < partitions; p++) {
        uint32_t begin, end;
        util_GetPartitionRange(vertices, partitions, p, &begin, &end);
        uint32_t* inDegreeOffset = calloc(end - begin + 1 + 1, sizeof(uint32_t));
        assert(inDegreeOffset);
        // _ _ _ _ _ _ _ _ _
        // ^     ^       ^
        // [0] 0
        // [1] 3
        // [2] 7
        // [3] 9
        uint32_t acc = 0;
        for (uint32_t i = begin; i <= end; i++) {
            uint32_t j = vector_GetUint32(newToOldMapper, i);
            acc += vector_GetUint32(inDegree, j);
            inDegreeOffset[i + 1 - begin] = acc;
        }

        char vectorOutputFn[32];
        sprintf(vectorOutputFn, "inEdges-%u", p);
        Vector* inEdges = NewVector(util_JoinPath(input, vectorOutputFn), true, acc, sizeof(uint32_t));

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
                vector_SetUint32(inEdges, inDegreeOffset[v - begin], u);
                // assert(util_GetPartitionID(vertices, partitions, u) == i);
                // assert(util_GetPartitionID(vertices, partitions, v) == p);
                // assert(v-begin >= 0 && v-begin < end - begin + 1 + 1);
                // assert(inDegreeOffset[v-begin] >= 0 && inDegreeOffset[v-begin] <= acc);
                inDegreeOffset[v - begin]++;
            }
            fclose(fd);
        }
        vector_InMemoryToMMapFile(inEdges);
        vector_Close(inEdges);
        free(inDegreeOffset);
    }
    vector_Close(inDegree);
}

void generateOutEdgeList(const Vector* restrict newToOldMapper, const char* input, uint32_t vertices, uint32_t partitions, size_t edgeWeightUnit) {
    Vector* outDegree = NewVector("", true, vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(outDegree, util_JoinPath(input, "outdegree.cgraph"));

    for (uint32_t p = 0; p < partitions; p++) {
        uint32_t begin, end;
        util_GetPartitionRange(vertices, partitions, p, &begin, &end);
        uint32_t* outDegreeOffset = calloc(end - begin + 1 + 1, sizeof(uint32_t));
        assert(outDegreeOffset);
        // _ _ _ _ _ _ _ _ _
        // ^     ^       ^
        // [0] 0
        // [1] 3
        // [2] 7
        // [3] 9
        uint32_t acc = 0;
        for (uint32_t i = begin; i <= end; i++) {
            uint32_t j = vector_GetUint32(newToOldMapper, i);
            acc += vector_GetUint32(outDegree, j);
            outDegreeOffset[i + 1 - begin] = acc;
        }

        char vectorOutputFn[32];
        sprintf(vectorOutputFn, "outEdges-%u", p);
        Vector* outEdges = NewVector(util_JoinPath(input, vectorOutputFn), true, acc, sizeof(uint32_t));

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
                vector_SetUint32(outEdges, outDegreeOffset[u - begin], v);
                outDegreeOffset[u - begin]++;
            }
            fclose(fd);
        }
        vector_InMemoryToMMapFile(outEdges);
        vector_Close(outEdges);
        free(outDegreeOffset);
    }
    vector_Close(outDegree);
}

int main() {
    const char* input = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4_2/";
    const uint32_t vertices = 4847571;
    const uint32_t partitions = 4;
    const size_t edgeWeightUnit = 0;

    Vector* newToOldMapper = NewVector("", true, vertices, sizeof(uint32_t));
    vector_MMapFileToMemory(newToOldMapper, util_JoinPath(input, "nto"));

    generateInEdgeList(newToOldMapper, input, vertices, partitions, edgeWeightUnit);
    generateOutEdgeList(newToOldMapper, input, vertices, partitions, edgeWeightUnit);

    vector_Close(newToOldMapper);
}