#include <assert.h>
#include <fcntl.h>  // open()
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>  // read() write() pread()

#include "../config/config.h"
#include "../type/type.h"

void mergeCompressedUsingXOR(const char* folder /*end with slash*/, uint32 partitions) {
    char* readFilename = calloc(strlen(folder) + 64, sizeof(char));
    char* rowFilename = calloc(strlen(folder) + 64, sizeof(char));
    char* colFilename = calloc(strlen(folder) + 64, sizeof(char));
    char* rowBaseFilename = calloc(strlen(folder) + 64, sizeof(char));
    char* rowOffsetOffsetFilename = calloc(strlen(folder) + 64, sizeof(char));
    char* colBaseFilename = calloc(strlen(folder) + 64, sizeof(char));
    char* colOffsetOffsetFilename = calloc(strlen(folder) + 64, sizeof(char));
    sprintf(rowFilename, "%srow-compressed", folder);
    sprintf(rowBaseFilename, "%srow-offset-compressed", folder);
    sprintf(rowOffsetOffsetFilename, "%srow-offset-offset-compressed", folder);
    sprintf(colFilename, "%scol-compressed", folder);
    sprintf(colBaseFilename, "%scol-offset-compressed", folder);
    sprintf(colOffsetOffsetFilename, "%scol-offset-offset-compressed", folder);

    // rowFile, colFile
    // [2bytes source vertices] [2bytes destination vertices]

    // rowBaseFile, colBaseFile
    // (first bit used to determine U or V) [6bytes offset] [2bytes baseU or baseV]

    // rowOffsetOffsetFile, colOffsetOffsetFile
    // [8bytes point to the block position in the rowFile/ColFile]
    // [8bytes point to the block position in the rowBaseFile/colBaseFile]

    FILE* rowFile = fopen(rowFilename, "wb");
    assert(rowFile);

    FILE* colFile = fopen(colFilename, "wb");
    assert(colFile);

    FILE* rowBaseFile = fopen(rowBaseFilename, "wb");
    assert(rowBaseFile);

    FILE* colBaseFile = fopen(colBaseFilename, "wb");
    assert(colBaseFile);

    FILE* rowOffsetOffsetFile = fopen(rowOffsetOffsetFilename, "wb");
    assert(rowOffsetOffsetFile);

    FILE* colOffsetOffsetFile = fopen(colOffsetOffsetFilename, "wb");
    assert(colOffsetOffsetFile);

    uint32 baseU = 0;
    uint32 baseV = 0;
    uint64 rowAcc = 0;
    uint64 rowBaseAcc = 0;

    uint32 readEdgeBuffer[2];
    uint64 baseBuffer;

    // for source orientation
    for (uint32 i = 0; i < partitions; i++) {
        for (uint32 j = 0; j < partitions; j++) {
            // before reading edges
            // (1) write rowAcc, rowBaseAcc to the offsetOffsetFile
            fwrite(&rowAcc, 8, 1, rowOffsetOffsetFile);
            fwrite(&rowBaseAcc, 8, 1, rowOffsetOffsetFile);
            // (2) write current baseU and BaseV to the file
            baseBuffer = (rowAcc << 16) | (uint64)(baseU >> 16);
            fwrite(&baseBuffer, 8, 1, rowBaseFile);
            baseBuffer = ((rowAcc << 16) | (uint64)(baseV >> 16)) | 0x8000000000000000ul;
            fwrite(&baseBuffer, 8, 1, rowBaseFile);
            rowBaseAcc += 16;

            // read block_i_j
            sprintf(readFilename, "%sblock-%u-%u", folder, i, j);
            FILE* blockReader = fopen(readFilename, "rb");
            assert(blockReader);

            // read edge by edge
            for (int n = fread(readEdgeBuffer, 8, 1, blockReader); n > 0; n = fread(readEdgeBuffer, 8, 1, blockReader)) {
                uint32 u = readEdgeBuffer[0];
                uint32 v = readEdgeBuffer[1];

                // offset [1bit (u or v) 47bits (6bytes)] baseV [2bytes] (8bytes)
                //         ^ 0 for u, 1 for v

                if ((u ^ baseU) & 0xFFFF0000) {
                    baseU = u & 0xFFFF0000;
                    // __ __ __ __ __ __ __ __
                    // ^^^^^^^^^^^^^^^^^             acc          (6bytes)
                    //                   ^^^^^       baseU, baseV (2bytes)
                    baseBuffer = (rowAcc << 16) | (uint64)(baseU >> 16);
                    fwrite(&baseBuffer, 8, 1, rowBaseFile);
                    rowBaseAcc += 8;
                }

                if ((v ^ baseV) & 0xFFFF0000) {
                    baseV = v & 0xFFFF0000;
                    baseBuffer = (rowAcc << 16) | (uint64)(baseV >> 16) | 0x8000000000000000ul;
                    fwrite(&baseBuffer, 8, 1, rowBaseFile);
                    rowBaseAcc += 8;
                }

                uint16 compressedU = (uint16)u;
                uint16 compressedV = (uint16)v;
                fwrite(&compressedU, 2, 1, rowFile);
                fwrite(&compressedV, 2, 1, rowFile);
                rowAcc += 4;
            }
            fclose(blockReader);
        }
    }
    // finish block
    fwrite(&rowAcc, 8, 1, rowOffsetOffsetFile);
    fwrite(&rowBaseAcc, 8, 1, rowOffsetOffsetFile);

    fclose(rowFile);
    fclose(rowBaseFile);
    fclose(rowOffsetOffsetFile);

    // for destination orientation
    baseU = 0;
    baseV = 0;
    uint64 colAcc = 0;
    uint64 colBaseAcc = 0;
    for (uint32 i = 0; i < partitions; i++) {
        for (uint32 j = 0; j < partitions; j++) {
            int splitAgain = config.IOSIZE;
            // before reading edges
            // (1) write rowAcc, rowBaseAcc to the offsetOffsetFile
            fwrite(&colAcc, 8, 1, colOffsetOffsetFile);
            fwrite(&colBaseAcc, 8, 1, colOffsetOffsetFile);
            // (2) write current baseU and BaseV to the file
            baseBuffer = (colAcc << 16) | (uint64)(baseU >> 16);
            fwrite(&baseBuffer, 8, 1, colBaseFile);
            baseBuffer = (colAcc << 16) | (uint64)(baseV >> 16) | 0x8000000000000000ul;
            fwrite(&baseBuffer, 8, 1, colBaseFile);
            colBaseAcc += 16;

            // column
            // read block_j_i
            sprintf(readFilename, "%sblock-%u-%u", folder, j, i);
            FILE* blockReader = fopen(readFilename, "rb");
            assert(blockReader);

            // read edge by edge
            for (int n = fread(readEdgeBuffer, 8, 1, blockReader); n > 0; n = fread(readEdgeBuffer, 8, 1, blockReader)) {
                uint32 u = readEdgeBuffer[0];
                uint32 v = readEdgeBuffer[1];

                // offset [1bit (u or v) 47bits (6bytes)] baseV [2bytes] (8bytes)
                //         ^ 0 for u, 1 for v

                if ((u ^ baseU) & 0xFFFF0000) {
                    baseU = u & 0xFFFF0000;
                    // __ __ __ __ __ __ __ __
                    // ^^^^^^^^^^^^^^^^^             acc          (6bytes)
                    //                   ^^^^^       baseU, baseV (2bytes)
                    baseBuffer = (colAcc << 16) | (baseU >> 16);
                    fwrite(&baseBuffer, 8, 1, colBaseFile);
                    colBaseAcc += 8;
                }

                if ((v ^ baseV) & 0xFFFF0000) {
                    baseV = v & 0xFFFF0000;
                    baseBuffer = (colAcc << 16) | (baseV >> 16) | 0x8000000000000000ul;
                    fwrite(&baseBuffer, 8, 1, colBaseFile);
                    colBaseAcc += 8;
                }

                splitAgain -= 4;
                if (splitAgain == 0) {
                    // printf("line182\n");
                    // write current baseU and BaseV to the file
                    baseBuffer = (colAcc << 16) | (uint64)(baseU >> 16);
                    fwrite(&baseBuffer, 8, 1, colBaseFile);
                    baseBuffer = (colAcc << 16) | (uint64)(baseV >> 16) | 0x8000000000000000ul;
                    fwrite(&baseBuffer, 8, 1, colBaseFile);
                    colBaseAcc += 16;
                    splitAgain = config.IOSIZE;
                }

                uint16 compressedU = (uint16)u;
                uint16 compressedV = (uint16)v;
                fwrite(&compressedU, 2, 1, colFile);
                fwrite(&compressedV, 2, 1, colFile);
                colAcc += 4;
            }
            fclose(blockReader);
        }
    }

    fwrite(&colAcc, 8, 1, colOffsetOffsetFile);
    fwrite(&colBaseAcc, 8, 1, colOffsetOffsetFile);

    fclose(colFile);
    fclose(colBaseFile);
    fclose(colOffsetOffsetFile);

    printf("rowAcc:       %13llu bytes\n", rowAcc);
    printf("rowBaseAcc:   %13llu bytes\n", rowBaseAcc);
    printf("total:        %13llu bytes\n", rowAcc + rowBaseAcc);
    // LiveJournal
    // rowAcc:           275975092 bytes
    // rowBaseAcc:     199107368 bytes
    // total:            475082460 bytes

    // LiveJournal    475,082,460 (compressed)
    //                551,950,184 (original)
    //                        86%
    // twitter      8,583,637,576 (compressed)
    //             11,746,921,456 (original)
    //                        73%
}

int main(int argc, char** argv) {
    int opt;
    char* input = "";
    uint32 vertices = -1;
    uint32 partitions = -1;
    size_t edgeWeightUnit = 0;
    // i: input folder
    // v: number of vertices
    // p: partitions of one of axes
    // t: the sizeof of the weighted edge (0 for unweighted edge)
    while ((opt = getopt(argc, argv, "i:v:p:t:")) != -1) {
        switch (opt) {
            case 'i':
                input = calloc(strlen(optarg) + 1, sizeof(char));
                strcpy(input, optarg);
                break;
            case 'v':
                vertices = atoi(optarg);
                break;
            case 'p':
                partitions = atoi(optarg);
                break;
            case 't':
                edgeWeightUnit = atoi(optarg);
                break;
        }
    }

    printf("input:            %s\n", input);
    printf("vertices:         %u\n", vertices);
    printf("partitions:       %u\n", partitions);
    printf("edge weight unit: %ld\n", edgeWeightUnit);

    mergeCompressedUsingXOR(input, partitions);
    return 0;
}

// sudo ./preprocess2 -i /home/inhpc/Documents/data/LiveJournal/ -v 4847571 -p 4
// sudo ./preprocess2 -i /home/inhpc/Documents/data/Twitter2010/ -v 41652230 -p 32

/*
    input:            /home/inhpc/Documents/data/LiveJournal/
    vertices:         4847571
    partitions:       4
    edge weight unit: 0
    rowAcc:           275975092 bytes
    rowBaseAcc:       199107384 bytes
    total:            475082476 bytes
*/