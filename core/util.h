#pragma once
#include <stdint.h>

// return range by pointer *begin, *end [begin, end)
void util_get_partition_range(uint32_t vertices, uint32_t partitions, uint32_t partitionID, uint32_t* restrict begin, uint32_t* restrict end);
uint32_t util_get_partition_id(uint32_t vertices, uint32_t partitions, uint32_t vertexID);
char* util_join_path(const char* dir, const char* file);