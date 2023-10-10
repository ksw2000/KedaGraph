#pragma once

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
#include "../util/util.h"

struct offsetRecorder {
    uint32_t mainAxis;
    uint32_t crossAxis;
    uint64_t startOffset;
    uint64_t endOffset;
};

static inline int min(int a, int b) {
    return a < b ? a : b;
}

int sortingEdgeU(const void* a, const void* b) {
    uint32_t* s = (uint32_t*)a;
    uint32_t* t = (uint32_t*)b;
    return s[0] - t[0] != 0 ? s[0] - t[0] : s[1] - t[1];
}

extern inline void mergeBySimple8bV2(const char* folder /*end with slash*/, uint32_t partitions) {
    char* readFilename = calloc(strlen(folder) + 32, sizeof(char));

    const int writeBufferCap = config.IOSIZE / 8;
    uint64_t* writeBuffer = calloc(writeBufferCap, sizeof(uint64_t));
    assert(writeBuffer);

    // ----------- for row orientation -------------

    int rowFile = open(util_JoinPath(folder, "row-compressed-simple8b2"), O_RDWR | O_CREAT, 0666);
    assert(rowFile != -1);

    FILE* rowOffsetFile = fopen(util_JoinPath(folder, "row-offset-simple8b2"), "wb");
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
            // write offsetFile
            recorder.mainAxis = i;
            recorder.crossAxis = j;
            recorder.startOffset = recorder.endOffset;

            // load the block
            sprintf(readFilename, "%sblock-%u-%u", folder, i, j);
            int blockReader = open(readFilename, O_RDONLY);
            // assert(blockReader != -1);
            if (blockReader == -1) continue;

            uint64_t size = lseek(blockReader, 0, SEEK_END);
            printf("process block-%u-%d: %13lu = %5lu MB\n", i, j, size, size / 1024 / 1024);
            // seek to the start
            lseek(blockReader, 0, SEEK_SET);

            // const int readBufferCap = config.IOSIZE * 16;
            uint32_t* readBuffer = calloc(size / sizeof(uint32_t), sizeof(uint32_t));
            assert(readBuffer);

            uint64_t* encodingBufferU = calloc(size / sizeof(uint32_t), sizeof(uint64_t));
            assert(encodingBufferU);

            uint64_t* encodingBufferV = calloc(size / sizeof(uint32_t), sizeof(uint64_t));
            assert(encodingBufferV);

            // read block chunks by chunks
            uint32_t previousChunkU = 0;
            uint32_t previousChunkV = 0;
            packedU = 0;
            packedV = 0;

            int n = read(blockReader, readBuffer, size);
            if (n == size) {
                qsort(readBuffer, n / 8, 8, sortingEdgeU);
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
                        ssize_t writtenBytes = write(rowFile, writeBuffer, writeBufferLen * 8);
                        assert(writtenBytes == writeBufferLen * 8);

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
            free(readBuffer);
            free(encodingBufferU);
            free(encodingBufferV);

            // after reading blockReader, write back the rest of content to the file
            ssize_t writtenBytes = write(rowFile, writeBuffer, writeBufferLen * 8);
            assert(writtenBytes == writeBufferLen * 8);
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

    // return;

    // ----------- for col orientation -------------

    int colFile = open(util_JoinPath(folder, "col-compressed-simple8b2"), O_RDWR | O_CREAT, 0666);
    assert(colFile != -1);

    FILE* colOffsetFile = fopen(util_JoinPath(folder, "col-offset-simple8b2"), "wb");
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
            // assert(blockReader != -1);
            if (blockReader == -1) continue;
            uint64_t size = lseek(blockReader, 0, SEEK_END);
            // seek to the start
            lseek(blockReader, 0, SEEK_SET);

            // const int readBufferCap = config.IOSIZE * 16;
            uint32_t* readBuffer = calloc(size / sizeof(uint32_t), sizeof(uint32_t));
            assert(readBuffer);

            uint64_t* encodingBufferU = calloc(size / sizeof(uint32_t), sizeof(uint64_t));
            assert(encodingBufferU);

            uint64_t* encodingBufferV = calloc(size / sizeof(uint32_t), sizeof(uint64_t));
            assert(encodingBufferV);

            // read block chunks by chunks
            uint32_t previousChunkU = 0;
            uint32_t previousChunkV = 0;
            packedU = 0;
            packedV = 0;

            int n = read(blockReader, readBuffer, size);
            if (n == size) {
                qsort(readBuffer, n / 8, 8, sortingEdgeU);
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
                        ssize_t writtenBytes = write(colFile, writeBuffer, writeBufferLen * 8);
                        assert(writtenBytes == writeBufferLen * 8);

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
            free(readBuffer);
            free(encodingBufferU);
            free(encodingBufferV);

            // after reading blockReader, write back the rest of content to the file
            ssize_t writtenBytes = write(rowFile, writeBuffer, writeBufferLen * 8);
            assert(writtenBytes == writeBufferLen * 8);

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
}