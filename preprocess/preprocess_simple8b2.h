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

#include "../core/config.h"
#include "../core/simple8b.h"
#include "../core/util.h"

struct offsetRecorder {
    uint32_t mainAxis;
    uint32_t crossAxis;
    uint64_t length;  // the length of sub-grid
    uint64_t edges;   // the edges that the sub-grid contains
};

struct uint64buffer {
    int cap;
    int len;
    uint64_t* buffer;
};

static inline int min(int a, int b) {
    return a < b ? a : b;
}

int sortingEdgeU(const void* a, const void* b) {
    uint32_t* s = (uint32_t*)a;
    uint32_t* t = (uint32_t*)b;
    return s[0] - t[0] != 0 ? s[0] - t[0] : s[1] - t[1];
}

extern inline void mergeBySimple8b(const char* folder /*end with slash*/, uint32_t partitions, size_t sizeOfEdgeWeight, const char* mode) {
    struct uint64buffer writeBuffer = {
        .cap = config.IOSIZE / sizeof(uint64_t),
        .len = 0,
        .buffer = calloc(config.IOSIZE / sizeof(uint64_t), sizeof(uint64_t)),
    };

    char* outputFn = util_join_path(folder, !strcmp(mode, "row") ? "row-simple8b" : "col-simple8b");
    int output = open(outputFn, O_RDWR | O_CREAT, 0666);
    assert(output != -1);
    free(outputFn);

    FILE* outputWeight = NULL;
    if (sizeOfEdgeWeight > 0) {
        char* outputWeightFn = util_join_path(folder, !strcmp(mode, "row") ? "row-weight" : "col-weight");
        outputWeight = fopen(outputWeightFn, "wb");
        assert(outputWeight);
        free(outputWeightFn);
    }

    char* offsetFilename = util_join_path(folder, !strcmp(mode, "row") ? "row-offset-simple8b" : "col-offset-simple8b");
    FILE* offsetFile = fopen(offsetFilename, "wb");
    assert(offsetFile);
    free(offsetFilename);

    struct offsetRecorder recorder;
    recorder.length = 0;
    recorder.edges = 0;

    // 每個 offset 開頭第一個 edge (前2個vertices)都是原始值
    // 後面的都是與前一個 edge 的 xor 差值
    int packedU = 0;
    int packedV = 0;
    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            // write offsetFile
            recorder.mainAxis = i;
            recorder.crossAxis = j;
            recorder.length = 0;

            // load the block
            char readBlock[64];
            if (!strcmp(mode, "row")) {
                sprintf(readBlock, "block-%u-%u", i, j);
            } else {
                sprintf(readBlock, "block-%u-%u", j, i);
            }

            char* blockReaderFn = util_join_path(folder, readBlock);
            int blockReader = open(blockReaderFn, O_RDONLY);
            assert(blockReader != -1);
            free(blockReaderFn);

            uint64_t size = lseek(blockReader, 0, SEEK_END);
            printf("process block-%u-%u: %13lu = %5lu MB\n", i, j, size, size / 1024 / 1024);
            // seek to the start
            lseek(blockReader, 0, SEEK_SET);

            void* readBuffer = malloc(size);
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
            size_t edgeSize = sizeOfEdgeWeight + 8;

            uint64_t n = read(blockReader, readBuffer, size);
            if (n == size) {
                qsort(readBuffer, n / edgeSize, edgeSize, sortingEdgeU);
                // n is the number of vertices
                int edges = n / edgeSize;

                // u, v 分開處理
                // 先 pack u
                // 對於每個 chunk
                // 每當已 pack 的 u 數量 >= 已 pack 的 v 數量時
                // 就 pack v
                // 反之 pack u

                // compute delta
                for (int x = 1; x < edges; x++) {
                    // 4-byte u, 4-byte v, sizeOfEdgeWeight-byte weight
                    uint32_t* cur = (uint32_t*)(readBuffer + x * edgeSize);
                    uint32_t* pre = (uint32_t*)(readBuffer + (x - 1) * edgeSize);

                    encodingBufferU[x] = cur[0] ^ pre[0];
                    encodingBufferV[x] = cur[1] ^ pre[1];
                }

                if (n > 1) {
                    uint32_t* firstEdge = (uint32_t*)(readBuffer);
                    encodingBufferU[0] = firstEdge[0] ^ previousChunkU;
                    encodingBufferV[0] = firstEdge[1] ^ previousChunkV;
                }

                // write edgeWeight to the file
                if (sizeOfEdgeWeight) {
                    // void* edgeWeightBuffer = malloc(sizeOfEdgeWeight);
                    for (int x = 0; x < edges; x++) {
                        // memcpy(edgeWeightBuffer, readBuffer + x * edgeSize + 8, sizeOfEdgeWeight);
                        fwrite(readBuffer + x * edgeSize + 8, sizeOfEdgeWeight, 1, outputWeight);
                    }
                }

                int encodingBufferULen = 0;
                int encodingBufferVLen = 0;
                while (encodingBufferVLen + encodingBufferULen < edges * 2) {
                    if (packedU <= packedV) {
                        // encode for u
                        int l = simple8b_encode(encodingBufferU + encodingBufferULen, edges - encodingBufferULen, writeBuffer.buffer + writeBuffer.len);
                        encodingBufferULen += l;
                        packedU += l;
                        recorder.edges = packedU;
                    } else {
                        // encode for v
                        int l = simple8b_encode(encodingBufferV + encodingBufferVLen, edges - encodingBufferVLen, writeBuffer.buffer + writeBuffer.len);
                        encodingBufferVLen += l;
                        packedV += l;
                    }
                    writeBuffer.len++;
                    recorder.length += 8;

                    // when the writeBuffer is full, write back to file
                    if (writeBuffer.len == writeBuffer.cap) {
                        ssize_t writtenBytes = write(output, writeBuffer.buffer, writeBuffer.len * 8);
                        assert(writtenBytes == writeBuffer.len * 8);

                        writeBuffer.len = 0;

                        if (packedU < packedV) {
                            encodingBufferVLen = encodingBufferVLen - (packedV - packedU);
                            recorder.edges = packedU;
                        } else {
                            encodingBufferULen = encodingBufferULen - (packedU - packedV);
                            recorder.edges = packedV;
                        }

                        // write offset file
                        // after writing, set the startOffset to be endOffset
                        fwrite(&recorder.mainAxis, sizeof(recorder.mainAxis), 1, offsetFile);
                        fwrite(&recorder.crossAxis, sizeof(recorder.crossAxis), 1, offsetFile);
                        fwrite(&recorder.length, sizeof(recorder.length), 1, offsetFile);
                        fwrite(&recorder.edges, sizeof(recorder.edges), 1, offsetFile);

                        recorder.length = 0;

                        packedU = 0;
                        packedV = 0;

                        // reset the start edge of next offset block
                        uint32_t* lastBufferUEdge = readBuffer + (encodingBufferULen - 1) * edgeSize;
                        uint32_t* lastBufferVEdge = readBuffer + (encodingBufferVLen - 1) * edgeSize;

                        encodingBufferU[encodingBufferULen] = encodingBufferU[encodingBufferULen] ^ lastBufferUEdge[0];
                        encodingBufferV[encodingBufferVLen] = encodingBufferV[encodingBufferVLen] ^ lastBufferVEdge[1];
                    }
                }

                // prepare read the next chunk
                uint32_t* lastEdge = readBuffer + edges - 1;
                previousChunkU = lastEdge[0];
                previousChunkV = lastEdge[1];
            }

            close(blockReader);
            free(readBuffer);
            free(encodingBufferU);
            free(encodingBufferV);

            // after reading blockReader, write back the rest of content to the file
            ssize_t writtenBytes = write(output, writeBuffer.buffer, writeBuffer.len * sizeof(uint64_t));
            assert(writtenBytes == writeBuffer.len * sizeof(uint64_t));
            writeBuffer.len = 0;

            // write offset file
            // after writing, set the startOffset to be endOffset
            fwrite(&recorder.mainAxis, sizeof(recorder.mainAxis), 1, offsetFile);
            fwrite(&recorder.crossAxis, sizeof(recorder.crossAxis), 1, offsetFile);
            fwrite(&recorder.length, sizeof(recorder.length), 1, offsetFile);
            fwrite(&recorder.edges, sizeof(recorder.edges), 1, offsetFile);
            recorder.length = 0;

            packedU = 0;
            packedV = 0;
        }
    }

    close(output);
    if (outputWeight) fclose(outputWeight);
    fclose(offsetFile);
    free(writeBuffer.buffer);
}