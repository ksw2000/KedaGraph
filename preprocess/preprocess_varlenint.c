#include <assert.h>
#include <fcntl.h>  // open()
#include <getopt.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>  // read() write() pread()

#include "../config/config.h"

typedef struct {
    uint32_t u;
    uint32_t v;
} EdgeBuffer;

const uint64_t varLen[] = {
    1UL << 6,   // X N _ _ _ _ _ _
    1UL << 13,  // X N _ _ _ _ _ _ X _ _ _ _ _ _ _
    1UL << 20,  // X N _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _
    1UL << 27,  // X N _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _
    1UL << 34,  // X N _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _ X _ _ _ _ _ _ _
};

typedef struct {
    uint64_t compressed;
    int len;
} VarLenInt;

VarLenInt convertToVarLenInt(uint32_t n, int significantBit) {
    VarLenInt ret;
    uint64_t part;
    bool negative = (n >> 31) & 1;
    if (negative) {
        n = ~n;
    }

    if (significantBit) {
        ret.compressed = 0x8080808080808080UL;
    } else {
        ret.compressed = 0;
    }

    int len = 0;
    // uint32_t tmp = n;
    for (; n >= varLen[len]; len++)
        ;
    // when len = 0          0 <= n < varLen[0]
    // when len = 1  varlen[0] <= n < varlen[1]
    // when len = 2  varlen[1] <= n < varlen[2]
    // ...

    for (int i = 0; i < len; i++) {
        part = n & 0x7f;
        ret.compressed = ret.compressed | (part << (8 * i));
        n = n >> 7;
    }
    part = n & 0x3f;
    if (negative) {
        part = part | 0x40;
    }
    ret.compressed = ret.compressed | (part << (8 * len));
    ret.len = len + 1;

    return ret;
}

void mergeByCompressedVarInt(const char* folder /*end with slash*/, uint32_t partitions) {
    char* readFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* rowFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* colFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* rowOffsetFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* colOffsetFilename = calloc(strlen(folder) + 32, sizeof(char));

    EdgeBuffer edgeBuffer;
    uint32_t previousU = 0;
    uint32_t previousV = 0;
    VarLenInt zeroU = {
        .compressed = 0x00,
        .len = 1,
    };
    VarLenInt zeroV = {
        .compressed = 0x80,
        .len = 1,
    };

    // ----------- for row orientation -------------
    sprintf(rowFilename, "%srow-compressed-varlen", folder);
    sprintf(rowOffsetFilename, "%srow-offset-varlen", folder);

    FILE* rowFile = fopen(rowFilename, "wb");
    assert(rowFile);

    FILE* rowOffsetFile = fopen(rowOffsetFilename, "wb");
    assert(rowOffsetFile);

    uint64_t rowOffset = 0;
    int64_t breakpointCounter = 0;

    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            breakpointCounter = config.IOSIZE;

            // load the block
            sprintf(readFilename, "%sblock-%u-%u", folder, i, j);
            FILE* blockReader = fopen(readFilename, "rb");
            assert(blockReader);

            // get the first edge
            int n = fread(&edgeBuffer, 8, 1, blockReader);
            if (n == 0) continue;
            previousU = edgeBuffer.u;
            previousV = edgeBuffer.v;

            // write the first offset
            // [4-byte rowID] [4-byte colID] [8-byte offset] [4-byte baseU] [4-byte baseV]
            fwrite(&i, 4, 1, rowOffsetFile);
            fwrite(&j, 4, 1, rowOffsetFile);
            fwrite(&rowOffset, 8, 1, rowOffsetFile);
            fwrite(&previousU, 4, 1, rowOffsetFile);
            fwrite(&previousV, 4, 1, rowOffsetFile);

            // write the first edge
            // (其實可以不用寫第一條邊，但有寫的話實作比較簡單)
            fwrite((uint8_t*)(&zeroU.compressed), 1, zeroU.len, rowFile);
            fwrite((uint8_t*)(&zeroV.compressed), 1, zeroV.len, rowFile);
            rowOffset += zeroU.len + zeroV.len;
            breakpointCounter = breakpointCounter - zeroU.len - zeroV.len;

            for (int n = fread(&edgeBuffer, 8, 1, blockReader); n > 0; n = fread(&edgeBuffer, 8, 1, blockReader)) {
                uint32_t deltaU = edgeBuffer.u - previousU;
                uint32_t deltaV = edgeBuffer.v - previousV;
                VarLenInt compressedU, compressedV;

                compressedU = convertToVarLenInt(deltaU, 0);
                compressedV = convertToVarLenInt(deltaV, 1);

                fwrite((uint8_t*)(&compressedU.compressed), 1, compressedU.len, rowFile);
                fwrite((uint8_t*)(&compressedV.compressed), 1, compressedV.len, rowFile);
                if (breakpointCounter - compressedU.len - compressedV.len <= 0) {
                    fwrite(&i, 4, 1, rowOffsetFile);
                    fwrite(&j, 4, 1, rowOffsetFile);
                    fwrite(&rowOffset, 8, 1, rowOffsetFile);
                    fwrite(&previousU, 4, 1, rowOffsetFile);
                    fwrite(&previousV, 4, 1, rowOffsetFile);
                    breakpointCounter = config.IOSIZE;
                }
                breakpointCounter = breakpointCounter - compressedU.len - compressedV.len;
                rowOffset += compressedU.len + compressedV.len;
            }
            fclose(blockReader);
        }
    }

    // finish block
    fwrite(&partitions, 4, 1, rowOffsetFile);  // unused
    fwrite(&partitions, 4, 1, rowOffsetFile);  // unused
    fwrite(&rowOffset, 8, 1, rowOffsetFile);
    fwrite(&previousU, 4, 1, rowOffsetFile);  // unused
    fwrite(&previousV, 4, 1, rowOffsetFile);  // unused

    fclose(rowFile);
    fclose(rowOffsetFile);

    free(rowFilename);
    free(rowOffsetFilename);

    // ----------- for col orientation -------------
    sprintf(colFilename, "%scol-compressed-varlen", folder);
    sprintf(colOffsetFilename, "%scol-offset-varlen", folder);

    FILE* colFile = fopen(colFilename, "wb");
    assert(colFile);

    FILE* colOffsetFile = fopen(colOffsetFilename, "wb");
    assert(colOffsetFile);

    uint64_t colOffset = 0;
    breakpointCounter = 0;

    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            breakpointCounter = config.IOSIZE;

            // load the block
            sprintf(readFilename, "%sblock-%u-%u", folder, j, i);
            FILE* blockReader = fopen(readFilename, "rb");
            assert(blockReader);

            // get the first edge
            int n = fread(&edgeBuffer, 8, 1, blockReader);
            if (n == 0) continue;
            previousU = edgeBuffer.u;
            previousV = edgeBuffer.v;

            // write the first offset
            // [4-byte rowID] [4-byte colID] [8-byte offset] [4-byte baseU] [4-byte baseV]
            fwrite(&i, 4, 1, colOffsetFile);
            fwrite(&j, 4, 1, colOffsetFile);
            fwrite(&colOffset, 8, 1, colOffsetFile);
            fwrite(&previousU, 4, 1, colOffsetFile);
            fwrite(&previousV, 4, 1, colOffsetFile);

            // write the first edge
            // (其實可以不用寫第一條邊，但有寫的話實作比較簡單)
            fwrite((uint8_t*)(&zeroU.compressed), 1, zeroU.len, colFile);
            fwrite((uint8_t*)(&zeroV.compressed), 1, zeroV.len, colFile);
            colOffset += zeroU.len + zeroV.len;
            breakpointCounter = breakpointCounter - zeroU.len - zeroV.len;

            for (int n = fread(&edgeBuffer, 8, 1, blockReader); n > 0; n = fread(&edgeBuffer, 8, 1, blockReader)) {
                uint32_t deltaU = edgeBuffer.u - previousU;
                uint32_t deltaV = edgeBuffer.v - previousV;
                VarLenInt compressedU, compressedV;

                compressedU = convertToVarLenInt(deltaU, 0);
                compressedV = convertToVarLenInt(deltaV, 1);

                fwrite((uint8_t*)(&compressedU.compressed), 1, compressedU.len, colFile);
                fwrite((uint8_t*)(&compressedV.compressed), 1, compressedV.len, colFile);
                if (breakpointCounter - compressedU.len - compressedV.len <= 0) {
                    fwrite(&i, 4, 1, colOffsetFile);
                    fwrite(&j, 4, 1, colOffsetFile);
                    fwrite(&colOffset, 8, 1, colOffsetFile);
                    fwrite(&previousU, 4, 1, colOffsetFile);
                    fwrite(&previousV, 4, 1, colOffsetFile);
                    breakpointCounter = config.IOSIZE;
                }
                breakpointCounter = breakpointCounter - compressedU.len - compressedV.len;
                colOffset += compressedU.len + compressedV.len;
            }
            fclose(blockReader);
        }
    }

    // finish block
    fwrite(&partitions, 4, 1, colOffsetFile);  // unused
    fwrite(&partitions, 4, 1, colOffsetFile);  // unused
    fwrite(&colOffset, 8, 1, colOffsetFile);
    fwrite(&previousU, 4, 1, colOffsetFile);  // unused
    fwrite(&previousV, 4, 1, colOffsetFile);  // unused

    fclose(colFile);
    fclose(colOffsetFile);

    free(colFilename);
    free(colOffsetFilename);
}

// int main(int argc, char** argv) {
//     int opt;
//     char* input = "";
//     uint32_t vertices = -1;
//     uint32_t partitions = -1;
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

// int main(int argc, char** argv) {
//     char* input = "/home/inhpc/Documents/data/LiveJournal/";
//     uint32_t vertices = 4847571;
//     uint32_t partitions = 4;
//     size_t edgeWeightUnit = 0;

//     printf("input:            %s\n", input);
//     printf("vertices:         %u\n", vertices);
//     printf("partitions:       %u\n", partitions);
//     printf("edge weight unit: %ld\n", edgeWeightUnit);

//     mergeByCompressedVarInt(input, partitions);
//     return 0;
// }

int main(int argc, char** argv) {
    char* input = "/home/inhpc/Documents/data/Twitter2010/";
    uint32_t vertices = 41652230;
    uint32_t partitions = 32;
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