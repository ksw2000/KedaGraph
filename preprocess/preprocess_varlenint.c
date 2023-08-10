#include <assert.h>
#include <fcntl.h>  // open()
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>  // read() write() pread()

#include "../config/config.h"
#include "../type/type.h"

typedef struct {
    uint32 u;
    uint32 v;
} EdgeBuffer;

const uint64 varLen[] = {
    1UL << 6,   // X N _ _ _ _ _ _
    1UL << 13,  // X N _ _ _ _ _ _ X _ _ _ _ _ _ _
    1UL << 20,  // X N _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _
    1UL << 27,  // X N _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _
    1UL << 34,  // X N _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _
};

typedef struct {
    uint64 compressed;
    uint len;
} VarLenInt;

VarLenInt convertToVarLenInt(uint32 n, int significantBit) {
    VarLenInt ret;
    uint64 part;
    bool negative = (n >> 31) & 1;
    if(negative){
        n = ~n;
    }

    if (significantBit) {
        ret.compressed = 0x8080808080808080UL;
    }else{
        ret.compressed = 0;
    }

    int len = 0;
    // uint32 tmp = n;
    for(; n >= varLen[len]; len++);
    // when len = 0          0 <= n < varLen[0]
    // when len = 1  varlen[0] <= n < varlen[1]
    // when len = 2  varlen[1] <= n < varlen[2]
    // ...
    
    for(int i = 0; i < len; i++){
        part = n & 0x7f;
        ret.compressed = ret.compressed | (part << (8*i));
        n = n >> 7;
    }
    part = n & 0x3f;
    if(negative){
        part = part | 0x40;
    }
    ret.compressed = ret.compressed | (part << (8*len));
    ret.len = len+1;
    
    return ret;
}

void mergeByCompressedVarInt(const char* folder /*end with slash*/, uint32 partitions) {
    char* __restrict__ readFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* __restrict__ rowUVFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* __restrict__ rowOffsetUVFilename = calloc(strlen(folder) + 32, sizeof(char));

    // for source orientation
    EdgeBuffer edgeBuffer;
    uint32 previousU = 0;
    uint32 previousV = 0;

    sprintf(rowUVFilename, "%srow-compressed-uv", folder);
    sprintf(rowOffsetUVFilename, "%srow-offset-uv", folder);

    FILE* rowUVFile = fopen(rowUVFilename, "wb");
    assert(rowUVFile);

    FILE* rowOffsetUVFile = fopen(rowOffsetUVFilename, "wb");
    assert(rowOffsetUVFile);

    uint64 rowOffset = 0;

    for (uint32 i = 0; i < partitions; i++) {
        for (uint32 j = 0; j < partitions; j++) {
            // load the block
            sprintf(readFilename, "%sblock-%u-%u", folder, i, j);
            FILE* blockReader = fopen(readFilename, "rb");
            assert(blockReader);

            // get the first edge
            int n = fread(&edgeBuffer, 8, 1, blockReader);
            if (n == 0) continue;

            previousU = edgeBuffer.u;
            previousV = edgeBuffer.v;

            // write to the offset file
            // [8-byte offset] [4-byte baseU] [4-byte baseV]
            fwrite(&rowOffset, 8, 1, rowOffsetUVFile);
            fwrite(&previousU, 4, 1, rowOffsetUVFile);
            fwrite(&previousV, 4, 1, rowOffsetUVFile);

            for (int n = fread(&edgeBuffer, 8, 1, blockReader); n > 0; n = fread(&edgeBuffer, 8, 1, blockReader)) {
                uint32 deltaU = edgeBuffer.u - previousU;
                uint32 deltaV = edgeBuffer.v - previousV;
                VarLenInt compressedU, compressedV;

                compressedU = convertToVarLenInt(deltaU, 0);
                compressedV = convertToVarLenInt(deltaV, 1);

                fwrite((uint8*)(&compressedU.compressed), 1, compressedU.len, rowUVFile);
                fwrite((uint8*)(&compressedV.compressed), 1, compressedV.len, rowUVFile);
                rowOffset += compressedU.len + compressedV.len;
            }
            fclose(blockReader);
        }
    }

    // finish block
    fwrite(&rowOffset, 8, 1, rowOffsetUVFile);
    fwrite(&previousU, 4, 1, rowOffsetUVFile);  // unused
    fwrite(&previousV, 4, 1, rowOffsetUVFile);  // unused

    fclose(rowUVFile);
    fclose(rowOffsetUVFile);

    free(readFilename);
    free(rowUVFilename);
    free(rowOffsetUVFilename);
}

// int main(int argc, char** argv) {
//     int opt;
//     char* input = "";
//     uint32 vertices = -1;
//     uint32 partitions = -1;
//     size_t edgeWeightUnit = 0;
//     // i: input folder
//     // v: number of vertices
//     // p: partitions of one of axes
//     // t: the sizeof of the weighted edge (0 for unweighted edge)
//     while ((opt = getopt(argc, argv, "i:v:p:t:")) != -1) {
//         switch (opt) {
//             case 'i':
//                 input = calloc(strlen(optarg) + 1, sizeof(char));
//                 strcpy(input, optarg);
//                 break;
//             case 'v':
//                 vertices = atoi(optarg);
//                 break;
//             case 'p':
//                 partitions = atoi(optarg);
//                 break;
//             case 't':
//                 edgeWeightUnit = atoi(optarg);
//                 break;
//         }
//     }

//     printf("input:            %s\n", input);
//     printf("vertices:         %u\n", vertices);
//     printf("partitions:       %u\n", partitions);
//     printf("edge weight unit: %ld\n", edgeWeightUnit);

//     mergeByCompressedVarInt(input, partitions);
//     return 0;
// }

// int main(){
//     VarLenInt a = convertToVarLenInt(0x11882f, 1);
//     printf("%llx, %d", a.compressed, a.len);
// }

int main(int argc, char** argv) {
    char* input = "/home/inhpc/Documents/data/LiveJournal/";
    uint32 vertices = 4847571;
    uint32 partitions = 4;
    size_t edgeWeightUnit = 0;

    printf("input:            %s\n", input);
    printf("vertices:         %u\n", vertices);
    printf("partitions:       %u\n", partitions);
    printf("edge weight unit: %ld\n", edgeWeightUnit);

    mergeByCompressedVarInt(input, partitions);
    return 0;
}

// sudo ./preprocess_varlenint -i /home/inhpc/Documents/data/LiveJournal/ -v 4847571 -p 4
// sudo ./preprocess_varlenint -i /home/inhpc/Documents/data/Twitter2010/ -v 41652230 -p 32