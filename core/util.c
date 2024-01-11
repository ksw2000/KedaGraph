#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "util.h"

// return range by pointer *begin, *end [begin, end)
extern inline void util_get_partition_range(uint32_t vertices, uint32_t partitions, uint32_t partitionID, uint32_t* restrict begin, uint32_t* restrict end) {
    uint32_t splitPartition = vertices % partitions;
    uint32_t partitionSize = vertices / partitions + 1;
    if (partitionID < splitPartition) {
        *begin = partitionID * partitionSize;
        *end = (partitionID + 1) * partitionSize;
        return;
    }
    uint32_t splitPoint = splitPartition * partitionSize;
    *begin = splitPoint + (partitionID - splitPartition) * (partitionSize - 1);
    *end = splitPoint + (partitionID - splitPartition + 1) * (partitionSize - 1);
}

extern inline uint32_t util_get_partition_id(uint32_t vertices, uint32_t partitions, uint32_t vertexID) {
    uint32_t partitionSize = vertices / partitions;
    if (vertices % partitions == 0) {
        return vertexID / partitionSize;
    }
    partitionSize = vertices / partitions + 1;
    uint32_t splitPoint = vertices % partitions * partitionSize;
    if (vertexID < splitPoint) {
        return vertexID / partitionSize;
    }
    return (vertexID - splitPoint) / (partitionSize - 1) + (vertices % partitions);
}

// join the path `dir` and `file`
// `dir` can end in slash or without slash, `file` must NOT start in slash
// **the returned string should be freed**
extern inline char* util_join_path(const char* dir, const char* file){
    char* ret = calloc(strlen(dir)+strlen(file)+2, sizeof(char));
    size_t dirLen = strlen(dir);
    if(!(dir[dirLen-1] == '/' || dir[dirLen-1] == '\\')){
        sprintf(ret, "%s/%s", dir, file);
    }else{
        sprintf(ret, "%s%s", dir, file);
    }
    return ret;
}