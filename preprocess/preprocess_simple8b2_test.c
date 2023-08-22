#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../config/config.h"
#include "../simple8b/decoding32.h"

typedef struct {
    uint32_t U;
    uint32_t V;
} Edge;

void showHeadOfOriginalFile(FILE* groundTruth, FILE* decodeFile) {
    uint32_t u, v;
    uint32_t x, y;
    int n;
    int maxIncorrect = 10;
    for (int i = 0;; i++) {
        n = fread(&u, 4, 1, groundTruth);
        if (n == 0) break;
        n = fread(&v, 4, 1, groundTruth);
        if (n == 0) break;
        n = fread(&x, 4, 1, decodeFile);
        if (n == 0) break;
        n = fread(&y, 4, 1, decodeFile);
        if (n == 0) break;

        if (u != x || v != y) {
            printf("u: %u v: %u u':%d v':%d\n", u, v, x, y);
            maxIncorrect--;
        }
        if (maxIncorrect == 0) break;
    }
}

void TestIsDecodedFileEqualToOriginalFile(FILE* groundTruth, FILE* decodeFile) {
    Edge buffer;
    Edge buffer2;
    int incorrect = 0;
    int line = 0;
    for (int n = fread(&buffer, 8, 1, groundTruth); n > 0; n = fread(&buffer, 8, 1, groundTruth)) {
        int m = fread(&buffer2, 8, 1, decodeFile);
        assert(m != 0);
        if (buffer.U != buffer2.U || buffer.V != buffer2.V) {
            printf("(%x, %x) (%x, %x) line:%d\n", buffer.U, buffer.V, buffer2.U, buffer2.V, line);
            incorrect++;
        }
        if (incorrect > 30) {
            break;
        }
        line++;
    }
    if (incorrect) {
        printf("TestIsDecodedFileEqualToOriginalFile() Fail\n");
        showHeadOfOriginalFile(groundTruth, decodeFile);
        assert(false);
    } else {
        printf("✅ TestIsDecodedFileEqualToOriginalFile() Success\n");
    }
}

void TestCheckOffset(FILE* offsetFile) {
    struct line {
        uint32_t i;
        uint32_t j;
        uint64_t offset;
    } buffer;

    int k = 0;
    int len = 0;

    for (int n = fread(&buffer, sizeof(buffer), 1, offsetFile); n; n = fread(&buffer, sizeof(buffer), 1, offsetFile)) {
        if (k > 0) {
            len = buffer.offset - len;
        }
        printf("block-%u-%d offset:%10lu len: %d\n", buffer.i, buffer.j, buffer.offset, len);
        if (len > config.IOSIZE) {
            printf("offset length should <= [%d]\n", config.IOSIZE);
            assert(false);
        }
        len = buffer.offset;
        k++;
    }

    printf("✅ TestCheckOffset() Success\n");
    fseek(offsetFile, 0, SEEK_SET);
}

const char* readCompressedFilename = "/home/inhpc/Documents/data/LiveJournal/col-compressed-simple8b2";
const char* readOffsetFilename = "/home/inhpc/Documents/data/LiveJournal/col-offset-simple8b2";
const char* writeDecodedFilename = "/home/inhpc/Documents/data/LiveJournal/col-simple8b-decode";
const char* groundTruthFilename = "/home/inhpc/Documents/data/LiveJournal/column";

int main() {
    FILE* readRow = fopen(readCompressedFilename, "rb");
    assert(readRow);
    FILE* readRowOffset = fopen(readOffsetFilename, "rb");
    assert(readRowOffset);

    TestCheckOffset(readRowOffset);

    // initialize
    uint32_t decodedReceiver[240];
    uint64_t debugCounter = 0;
    uint64_t* readBuffer = calloc(config.IOSIZE / 8, sizeof(uint64_t));

    FILE* writeRow = fopen(writeDecodedFilename, "wb");
    assert(writeRow);

    uint32_t waitQueue[240];
    int waitQueueLen = 0;
    int waitQueueLeft = 0;

    uint32_t* uList;
    uint32_t* vList;

    struct line {
        uint32_t i;
        uint32_t j;
        uint64_t offset;
    } buffer;

    int n = fread(&buffer, sizeof(buffer), 1, readRowOffset);
    assert(n);

    uint64_t offset = buffer.offset;
    uint64_t nextOffset;
    while (fread(&buffer, sizeof(buffer), 1, readRowOffset)) {
        nextOffset = buffer.offset;

        int unpackedU = 0;
        int unpackedV = 0;
        uint32_t decodedU = 0;
        uint32_t decodedV = 0;
    
        // clear queue while reading the new offset before decoding each edge
        waitQueueLeft = 0;
        waitQueueLen = 0;

        uint64_t len = nextOffset - offset;  // unit: byes

        fseek(readRow, offset, SEEK_SET);
        
        int checkLen = fread(readBuffer, sizeof(uint64_t), len / 8, readRow);
        assert(checkLen == len / 8);

        for (int i = 0; i < len / 8; i++) {
            int unpacked = Simple8bDecode(decodedReceiver, readBuffer[i]);

            if (unpackedU == 0) {
                unpackedU = unpacked;
                uList = decodedReceiver;
                vList = waitQueue + waitQueueLeft;
            } else {
                unpackedV = unpacked;
                uList = waitQueue + waitQueueLeft;
                vList = decodedReceiver;
            }
            int minOfUnpackedUAndV = unpackedU < unpackedV ? unpackedU : unpackedV;

            for (int j = 0; j < minOfUnpackedUAndV; j++) {
                decodedU = uList[j] ^ decodedU;
                decodedV = vList[j] ^ decodedV;
                fwrite(&decodedU, sizeof(decodedU), 1, writeRow);
                fwrite(&decodedV, sizeof(decodedV), 1, writeRow);
                debugCounter += 8;
            }

            unpackedU -= minOfUnpackedUAndV;
            unpackedV -= minOfUnpackedUAndV;
            waitQueueLen -= minOfUnpackedUAndV;
            waitQueueLeft += minOfUnpackedUAndV;
            unpacked -= minOfUnpackedUAndV;

            // 如同前面所述
            // enqueue 後一定是發生在 dequeue 到 empty 才會觸發下一次 enqueue
            if (waitQueueLen == 0) {
                for (int j = 0; j < unpacked; j++) {
                    // wq[wqLeft + wqLen] = decodedReceiver[minOfUnpackedUAndV + j];
                    // 當能觸發該 for 迴圈時 wqLeft 必定為 0
                    waitQueue[j] = decodedReceiver[minOfUnpackedUAndV + j];
                }
                waitQueueLeft = 0;
                waitQueueLen += unpacked;
            }
        }
        offset = nextOffset;
    }

    printf("counter: %lu bytes\n", debugCounter);

    fclose(readRow);
    fclose(readRowOffset);
    fclose(writeRow);

    FILE* groundTruth = fopen(groundTruthFilename, "rb");
    assert(groundTruth);
    FILE* decodedRow = fopen(writeDecodedFilename, "rb");
    assert(decodedRow);

    TestIsDecodedFileEqualToOriginalFile(groundTruth, decodedRow);

    fclose(groundTruth);
    fclose(decodedRow);
    return 0;
}