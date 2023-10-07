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
#include "../simple8b/encoding.h"

struct offsetRecorder {
    uint32_t mainAxis;
    uint32_t crossAxis;
    uint64_t startOffset;
    uint64_t endOffset;
};

inline int min(int a, int b) {
    return a < b ? a : b;
}

void mergeByCompressedVarInt(const char* folder /*end with slash*/, uint32_t partitions) {
    char* readFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* rowFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* colFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* rowOffsetFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* colOffsetFilename = calloc(strlen(folder) + 32, sizeof(char));

    const int readBufferCap = config.IOSIZE / 4;
    uint32_t* readBuffer = calloc(4, readBufferCap);
    assert(readBuffer);

    uint64_t* encodingBufferU = calloc(8, readBufferCap);
    assert(encodingBufferU);

    uint64_t* encodingBufferV = calloc(8, readBufferCap);
    assert(encodingBufferV);

    const int writeBufferCap = config.IOSIZE / 8;
    uint64_t* writeBuffer = calloc(8, writeBufferCap);
    assert(writeBuffer);

    // ----------- for row orientation -------------
    sprintf(rowFilename, "%srow-compressed-simple8b2", folder);
    sprintf(rowOffsetFilename, "%srow-offset-simple8b2", folder);

    int rowFile = open(rowFilename, O_RDWR | O_CREAT, 0666);
    assert(rowFile != -1);

    FILE* rowOffsetFile = fopen(rowOffsetFilename, "wb");
    assert(rowOffsetFile);

    int writeBufferLen = 0;
    struct offsetRecorder recorder;
    recorder.startOffset = 0;
    recorder.endOffset = 0;

    // 每個 offset 開頭第一個edge(前2個vertices)都是原始值
    // 後面的都是與前一個 edge 的 xor 差值
    int packedU = 0;
    int packedV = 0;
    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            printf("process %u-%u\n", i, j);
            // write offsetFile
            recorder.mainAxis = i;
            recorder.crossAxis = j;
            recorder.startOffset = recorder.endOffset;

            // load the block
            sprintf(readFilename, "%sblock-%u-%u", folder, i, j);
            int blockReader = open(readFilename, O_RDONLY);
            assert(blockReader != -1);

            // read block chunks by chunks
            uint32_t previousChunkU = 0;
            uint32_t previousChunkV = 0;
            packedU = 0;
            packedV = 0;
            for (int n = read(blockReader, readBuffer, config.IOSIZE); n > 0; n = read(blockReader, readBuffer, config.IOSIZE)) {
                // n is the number of vertices
                n = n >> 2;

                // n must be even number
                // assert((n & 1) == 0);

                // u, v 分開處理
                // 先 pack u
                // 對於每個 chunk
                // 每當已 pack 的 u 數量 >= 已 pack 的 v 數量時
                // 就 pack v
                // 反之 pack u

                // compute delta
                for (int x = 1; x < n / 2; x++) {
                    encodingBufferU[x] = readBuffer[x * 2] ^ readBuffer[x * 2 - 2];
                    encodingBufferV[x] = readBuffer[x * 2 + 1] ^ readBuffer[x * 2 - 1];
                }

                if (n >= 1) {
                    encodingBufferU[0] = readBuffer[0] ^ previousChunkU;
                    encodingBufferV[0] = readBuffer[1] ^ previousChunkV;
                }

                int encodingBufferULen = 0;
                int encodingBufferVLen = 0;
                while (encodingBufferVLen + encodingBufferULen < n) {
                    if (packedU <= packedV) {
                        // encode for u
                        int l = Simple8bEncode(encodingBufferU + encodingBufferULen, n / 2 - encodingBufferULen, writeBuffer + writeBufferLen);
                        encodingBufferULen += l;
                        packedU += l;
                    } else {
                        // encode for v
                        int l = Simple8bEncode(encodingBufferV + encodingBufferVLen, n / 2 - encodingBufferVLen, writeBuffer + writeBufferLen);
                        encodingBufferVLen += l;
                        packedV += l;
                    }
                    writeBufferLen++;
                    recorder.endOffset += 8;

                    // when the writeBuffer is full, write back to file
                    if (writeBufferLen == config.IOSIZE / 8) {
                        write(rowFile, writeBuffer, writeBufferLen * 8);
                        writeBufferLen = 0;

                        if (packedU < packedV) {
                            encodingBufferVLen = encodingBufferVLen - (packedV - packedU);
                        } else {
                            encodingBufferULen = encodingBufferULen - (packedU - packedV);
                        }

                        // write offset file
                        // after writing, set the startOffset to be endOffset
                        fwrite(&recorder.mainAxis, sizeof(recorder.mainAxis), 1, rowOffsetFile);
                        fwrite(&recorder.crossAxis, sizeof(recorder.crossAxis), 1, rowOffsetFile);
                        fwrite(&recorder.startOffset, sizeof(recorder.startOffset), 1, rowOffsetFile);
                        recorder.startOffset = recorder.endOffset;

                        packedU = 0;
                        packedV = 0;

                        // reset the start edge of next offset block
                        encodingBufferU[encodingBufferULen] = encodingBufferU[encodingBufferULen] ^ readBuffer[encodingBufferULen * 2 - 2];
                        encodingBufferV[encodingBufferVLen] = encodingBufferV[encodingBufferVLen] ^ readBuffer[encodingBufferVLen * 2 - 1];
                    }
                }

                // prepare read the next chunk
                previousChunkU = readBuffer[n - 2];
                previousChunkV = readBuffer[n - 1];
            }

            close(blockReader);

            // after reading blockReader, write back the rest of content to the file
            write(rowFile, writeBuffer, writeBufferLen * 8);
            writeBufferLen = 0;

            // write offset file
            // after writing, set the startOffset to be endOffset
            fwrite(&recorder.mainAxis, sizeof(recorder.mainAxis), 1, rowOffsetFile);
            fwrite(&recorder.crossAxis, sizeof(recorder.crossAxis), 1, rowOffsetFile);
            fwrite(&recorder.startOffset, sizeof(recorder.startOffset), 1, rowOffsetFile);
            recorder.startOffset = recorder.endOffset;

            packedU = 0;
            packedV = 0;
        }
    }

    // write the end of offset
    recorder.mainAxis++;
    recorder.crossAxis++;
    fwrite(&recorder.mainAxis, sizeof(recorder.mainAxis), 1, rowOffsetFile);
    fwrite(&recorder.crossAxis, sizeof(recorder.crossAxis), 1, rowOffsetFile);
    fwrite(&recorder.endOffset, sizeof(recorder.endOffset), 1, rowOffsetFile);

    close(rowFile);
    fclose(rowOffsetFile);

    free(rowFilename);
    free(rowOffsetFilename);

    // ----------- for col orientation -------------
    sprintf(colFilename, "%scol-compressed-simple8b2", folder);
    sprintf(colOffsetFilename, "%scol-offset-simple8b2", folder);

    int colFile = open(colFilename, O_RDWR | O_CREAT, 0666);
    assert(colFile != -1);

    FILE* colOffsetFile = fopen(colOffsetFilename, "wb");
    assert(colOffsetFile);

    // initialize
    writeBufferLen = 0;
    recorder.startOffset = 0;
    recorder.endOffset = 0;
    packedU = 0;
    packedV = 0;
    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            recorder.mainAxis = i;
            recorder.crossAxis = j;
            recorder.startOffset = recorder.endOffset;

            // load the block
            sprintf(readFilename, "%sblock-%u-%u", folder, j, i);
            int blockReader = open(readFilename, O_RDONLY);
            assert(blockReader != -1);

            // read block chunks by chunks
            uint32_t previousChunkU = 0;
            uint32_t previousChunkV = 0;
            packedU = 0;
            packedV = 0;
            for (int n = read(blockReader, readBuffer, config.IOSIZE); n > 0; n = read(blockReader, readBuffer, config.IOSIZE)) {
                // n is the number of vertices
                n = n >> 2;

                // compute delta
                for (int x = 1; x < n / 2; x++) {
                    encodingBufferU[x] = readBuffer[x * 2] ^ readBuffer[x * 2 - 2];
                    encodingBufferV[x] = readBuffer[x * 2 + 1] ^ readBuffer[x * 2 - 1];
                }

                if (n >= 1) {
                    encodingBufferU[0] = readBuffer[0] ^ previousChunkU;
                    encodingBufferV[0] = readBuffer[1] ^ previousChunkV;
                }

                int encodingBufferULen = 0;
                int encodingBufferVLen = 0;
                while (encodingBufferVLen + encodingBufferULen < n) {
                    if (packedU <= packedV) {
                        // encode for u
                        int l = Simple8bEncode(encodingBufferU + encodingBufferULen, n / 2 - encodingBufferULen, writeBuffer + writeBufferLen);
                        encodingBufferULen += l;
                        packedU += l;
                    } else {
                        // encode for v
                        int l = Simple8bEncode(encodingBufferV + encodingBufferVLen, n / 2 - encodingBufferVLen, writeBuffer + writeBufferLen);
                        encodingBufferVLen += l;
                        packedV += l;
                    }
                    writeBufferLen++;
                    recorder.endOffset += 8;

                    // when the writeBuffer is full, write back to file
                    if (writeBufferLen == config.IOSIZE / 8) {
                        write(colFile, writeBuffer, writeBufferLen * 8);
                        writeBufferLen = 0;

                        if (packedU < packedV) {
                            encodingBufferVLen = encodingBufferVLen - (packedV - packedU);
                        } else {
                            encodingBufferULen = encodingBufferULen - (packedU - packedV);
                        }

                        // write offset file
                        // after writing, set the startOffset to be endOffset
                        fwrite(&recorder.mainAxis, sizeof(recorder.mainAxis), 1, colOffsetFile);
                        fwrite(&recorder.crossAxis, sizeof(recorder.crossAxis), 1, colOffsetFile);
                        fwrite(&recorder.startOffset, sizeof(recorder.startOffset), 1, colOffsetFile);
                        recorder.startOffset = recorder.endOffset;

                        packedU = 0;
                        packedV = 0;

                        // reset the start edge of next offset block
                        encodingBufferU[encodingBufferULen] = encodingBufferU[encodingBufferULen] ^ readBuffer[encodingBufferULen * 2 - 2];
                        encodingBufferV[encodingBufferVLen] = encodingBufferV[encodingBufferVLen] ^ readBuffer[encodingBufferVLen * 2 - 1];
                    }
                }

                // prepare read the next chunk
                previousChunkU = readBuffer[n - 2];
                previousChunkV = readBuffer[n - 1];
            }

            close(blockReader);

            // after reading blockReader, write back the rest of content to the file
            write(rowFile, writeBuffer, writeBufferLen * 8);
            writeBufferLen = 0;

            // write offset file
            // after writing, set the startOffset to be endOffset
            fwrite(&recorder.mainAxis, sizeof(recorder.mainAxis), 1, colOffsetFile);
            fwrite(&recorder.crossAxis, sizeof(recorder.crossAxis), 1, colOffsetFile);
            fwrite(&recorder.startOffset, sizeof(recorder.startOffset), 1, colOffsetFile);
            recorder.startOffset = recorder.endOffset;

            packedU = 0;
            packedV = 0;
        }
    }

    // write the end of offset
    recorder.mainAxis++;
    recorder.crossAxis++;
    fwrite(&recorder.mainAxis, sizeof(recorder.mainAxis), 1, colOffsetFile);
    fwrite(&recorder.crossAxis, sizeof(recorder.crossAxis), 1, colOffsetFile);
    fwrite(&recorder.endOffset, sizeof(recorder.endOffset), 1, colOffsetFile);

    close(colFile);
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

// sudo ./preprocess_simple8b2 -i /home/inhpc/Documents/data/LiveJournal/ -v 4847571 -p 4
// sudo ./preprocess_simple8b2 -i /home/inhpc/Documents/data/Twitter2010/ -v 41652230 -p 32