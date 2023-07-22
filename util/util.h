#pragma once
#include <stdio.h>

// return range by pointer *begin, *end
extern inline void util_GetPartitionRange(uint32 vertices, uint32 partitions, uint32 partitionID, uint32* begin, uint32* end) {
    uint32 splitPartition = vertices % partitions;
    uint32 partitionSize = vertices / partitions + 1;
    if (partitionID < splitPartition) {
        *begin = partitionID * partitionSize;
        *end = (partitionID + 1) * partitionSize;
        return;
    }
    uint32 splitPoint = splitPartition * partitionSize;
    *begin = splitPoint + (partitionID - splitPartition) * (partitionSize - 1);
    *end = splitPoint + (partitionID - splitPartition + 1) * (partitionSize - 1);
}

extern inline uint32 util_GetPartitionID(uint32 vertices, uint32 partitions, uint32 vertexID) {
    uint32 partitionSize = vertices / partitions;
    if (vertices % partitions == 0) {
        return vertexID / partitionSize;
    }
    partitionSize = vertices / partitions + 1;
    uint32 splitPoint = vertices % partitions * partitionSize;
    if (vertexID < splitPoint) {
        return vertexID / partitionSize;
    }
    return (vertexID - splitPoint) / (partitionSize - 1) + (vertices % partitions);
}