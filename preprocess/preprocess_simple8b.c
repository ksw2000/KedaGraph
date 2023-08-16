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

typedef struct {
    uint32_t u;
    uint32_t v;
} EdgeBuffer;

const uint64_t varLen[] = {
    1UL << 7,
    1UL << 14,
    1UL << 21,
    1UL << 28,
    1UL << 35,
    1UL << 42,
};

void mergeByCompressedVarInt(const char* folder /*end with slash*/, uint32_t partitions) {
    char* readFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* rowFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* colFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* rowOffsetFilename = calloc(strlen(folder) + 32, sizeof(char));
    char* colOffsetFilename = calloc(strlen(folder) + 32, sizeof(char));

    const int readBufferCap = config.IOSIZE / 4;
    uint32_t* readBuffer = calloc(4, readBufferCap);
    assert(readBuffer);

    uint64_t* encodingBuffer = calloc(8, readBufferCap);
    assert(encodingBuffer);

    const int writeBufferCap = config.IOSIZE / 8;
    uint64_t* writeBuffer = calloc(8, writeBufferCap);
    assert(writeBuffer);

    // ----------- for row orientation -------------
    sprintf(rowFilename, "%srow-compressed-simple8b", folder);
    sprintf(rowOffsetFilename, "%srow-offset-simple8b", folder);

    int rowFile = open(rowFilename, O_RDWR | O_CREAT, 0666);
    assert(rowFile != -1);

    FILE* rowOffsetFile = fopen(rowOffsetFilename, "wb");
    assert(rowOffsetFile);

    int writeBufferLen = 0;

    // 每個 offset 開頭第一個edge(前2個vertices)都是原始值
    // 後面的都是與前一個 edge 的 xor 差值
    // 每個 offset 間隔中若解壓縮的點為奇數個，視為多餘點
    uint64_t rowOffset = 0;
    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            // printf("process %d %d writeBufferLen: %d\n", i, j, writeBufferLen);
            write(rowFile, writeBuffer, writeBufferLen * 8);
            writeBufferLen = 0;

            fwrite(&i, 4, 1, rowOffsetFile);
            fwrite(&j, 4, 1, rowOffsetFile);
            fwrite(&rowOffset, 8, 1, rowOffsetFile);

            // load the block
            sprintf(readFilename, "%sblock-%u-%u", folder, i, j);
            int blockReader = open(readFilename, O_RDONLY);
            assert(blockReader != -1);

            // read block chunks by chunks
            uint32_t previousChunk[2] = {0, 0};
            for (int n = read(blockReader, readBuffer, config.IOSIZE); n > 0; n = read(blockReader, readBuffer, config.IOSIZE)) {
                // n = n / 4
                n = n >> 2;

                // n must be even number
                assert((n & 1) == 0);

                // compute delta
                for (int x = 2; x < n; x++) {
                    encodingBuffer[x] = readBuffer[x - 2] ^ readBuffer[x];
                }

                // keep the first 2 element when reading first chunk
                // else compute delta by previousChunk
                for (int x = 0; x < 2; x++) {
                    encodingBuffer[x] = previousChunk[x] ^ readBuffer[x];
                }

                // encoding the whole readBuffer
                for (int k = 0; k < n;) {
                    k += Simple8bEncode(encodingBuffer + k, n - k, writeBuffer + writeBufferLen);
                    writeBufferLen++;
                    rowOffset += 8;

                    // when the writeBuffer is full
                    // write back to file
                    if (writeBufferLen == config.IOSIZE / 8) {
                        write(rowFile, writeBuffer, writeBufferLen * 8);
                        writeBufferLen = 0;

                        fwrite(&i, 4, 1, rowOffsetFile);
                        fwrite(&j, 4, 1, rowOffsetFile);
                        fwrite(&rowOffset, 8, 1, rowOffsetFile);

                        // the last encoded is u or v?
                        if (k & 1) {
                            k--;
                        }

                        // reset the start edge of next offset block
                        encodingBuffer[k] = readBuffer[k - 2] ^ encodingBuffer[k];
                        encodingBuffer[k + 1] = readBuffer[k - 1] ^ encodingBuffer[k + 1];
                    }
                }

                // prepare read the next chunk
                previousChunk[0] = readBuffer[n - 2];
                previousChunk[1] = readBuffer[n - 1];
            }

            close(blockReader);
        }
    }
    write(rowFile, writeBuffer, writeBufferLen * 8);
    writeBufferLen = 0;

    // finish block
    fwrite(&partitions, 4, 1, rowOffsetFile);  // unused
    fwrite(&partitions, 4, 1, rowOffsetFile);  // unused
    fwrite(&rowOffset, 8, 1, rowOffsetFile);

    close(rowFile);
    fclose(rowOffsetFile);

    free(rowFilename);
    free(rowOffsetFilename);

    // ----------- for col orientation -------------
    sprintf(colFilename, "%scol-compressed-simple8b", folder);
    sprintf(colOffsetFilename, "%scol-offset-simple8b", folder);

    int colFile = open(colFilename, O_RDWR | O_CREAT, 0666);
    assert(colFile != -1);

    FILE* colOffsetFile = fopen(colOffsetFilename, "wb");
    assert(colOffsetFile);

    writeBufferLen = 0;
    uint64_t colOffset = 0;
    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            write(colFile, writeBuffer, writeBufferLen * 8);
            writeBufferLen = 0;

            fwrite(&i, 4, 1, colOffsetFile);
            fwrite(&j, 4, 1, colOffsetFile);
            fwrite(&colOffset, 8, 1, colOffsetFile);

            // load the block
            sprintf(readFilename, "%sblock-%u-%u", folder, j, i);
            int blockReader = open(readFilename, O_RDONLY);
            assert(blockReader != -1);

            // read block chunks by chunks
            uint32_t previousChunk[2] = {0, 0};
            for (int n = read(blockReader, readBuffer, config.IOSIZE); n > 0; n = read(blockReader, readBuffer, config.IOSIZE)) {
                // n = n / 4
                n = n >> 2;

                // n must be even number
                assert((n & 1) == 0);

                // compute delta
                for (int x = 2; x < n; x++) {
                    encodingBuffer[x] = readBuffer[x - 2] ^ readBuffer[x];
                }

                // keep the first 2 element when reading first chunk
                // else compute delta by previousChunk
                for (int x = 0; x < 2; x++) {
                    encodingBuffer[x] = previousChunk[x] ^ readBuffer[x];
                }

                // encoding the whole readBuffer
                for (int k = 0; k < n;) {
                    k += Simple8bEncode(encodingBuffer + k, n - k, writeBuffer + writeBufferLen);
                    writeBufferLen++;
                    colOffset += 8;

                    // when the writeBuffer is full
                    // write back to file
                    if (writeBufferLen == config.IOSIZE / 8) {
                        write(colFile, writeBuffer, writeBufferLen * 8);
                        writeBufferLen = 0;

                        fwrite(&i, 4, 1, colOffsetFile);
                        fwrite(&j, 4, 1, colOffsetFile);
                        fwrite(&colOffset, 8, 1, colOffsetFile);

                        // the last encoded is u or v?
                        if (k & 1) {
                            k--;
                        }

                        // reset the start edge of next offset block
                        encodingBuffer[k] = readBuffer[k - 2] ^ encodingBuffer[k];
                        encodingBuffer[k + 1] = readBuffer[k - 1] ^ encodingBuffer[k + 1];
                    }
                }

                // prepare read the next chunk
                previousChunk[0] = readBuffer[n - 2];
                previousChunk[1] = readBuffer[n - 1];
            }

            close(blockReader);
        }
    }
    write(colFile, writeBuffer, writeBufferLen * 8);
    writeBufferLen = 0;

    // finish block
    fwrite(&partitions, 4, 1, colOffsetFile);  // unused
    fwrite(&partitions, 4, 1, colOffsetFile);  // unused
    fwrite(&colOffset, 8, 1, colOffsetFile);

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