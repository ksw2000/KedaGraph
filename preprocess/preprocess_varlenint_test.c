#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "../config/config.h"

int decodeX(uint8_t* encoded, int32_t* decodedU, int32_t* decodedV) {
    int i = 0;
    // decode U
    uint32_t tmp = 0;
    for (; i < 16 && ((encoded[i] >> 7) & 1) == 0; i++) {
        tmp = tmp | ((encoded[i] & 0x7F) << (7 * i));
    }
    // if tmp is negative
    if ((tmp >> (7 * i - 1)) & 1) {
        tmp = ~tmp | (1 << (7 * i - 1));
    }
    *decodedU = tmp;

    // decodeV
    tmp = 0;
    int j = 0;
    for (; i < 16 && ((encoded[i] >> 7) & 1) == 1; i++) {
        tmp = tmp | ((encoded[i] & 0x7F) << (7 * j));
        j++;
    }
    // if tmp is negative
    // if (encoded[i-1] & 0x40) {
    if ((tmp >> (7 * j - 1)) & 1) {
        tmp = ~tmp | (1 << (7 * j - 1));
    }
    *decodedV = tmp;

    return i;
}

void showHeadOfOriginalFile(FILE* groundTruth, FILE* decodeFile) {
    uint32_t u, v;
    uint32_t x, y;
    int n;
    int maxIncorrect = 10;
    for (int i = 0; ; i++) {
        n = fread(&u, 4, 1, groundTruth);
        if(n == 0) break;
        n = fread(&v, 4, 1, groundTruth);
        if(n == 0) break;
        n = fread(&x, 4, 1, decodeFile);
        if(n == 0) break;
        n = fread(&y, 4, 1, decodeFile);
        if(n == 0) break;

        if(u != x || v != y){
            printf("u: %u v: %u u':%d v':%d\n", u, v, x, y);
            maxIncorrect--;
        }
        if(maxIncorrect == 0) break;
    }
}

typedef struct {
    uint32_t U;
    uint32_t V;
} Edge;

void TestIsDecodedFileEqualToOriginalFile(FILE* groundTruth, FILE* decodeFile) {
    Edge buffer;
    Edge buffer2;
    int incorrect = 0;
    int line = 0;
    for (int n = fread(&buffer, 8, 1, groundTruth); n > 0; n = fread(&buffer, 8, 1, groundTruth)) {
        fread(&buffer2, 8, 1, decodeFile);
        if (buffer.U != buffer2.U || buffer.V != buffer2.V) {
            printf("buffer: (%x, %x) buffer2: (%x, %x) line:%d\n", buffer.U, buffer.V, buffer2.U, buffer2.V, line);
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
        uint32_t u;
        uint32_t v;
    } buffer;

    int k = 0;
    int len = 0;
    for (int n = fread(&buffer, sizeof(buffer), 1, offsetFile); n; n = fread(&buffer, sizeof(buffer), 1, offsetFile)) {
        if (k > 0) {
            len = buffer.offset - len;
        }
        printf("block-%u-%d offset:%10lu len: %d u:%u v:%u\n", buffer.i, buffer.j, buffer.offset, len, buffer.u, buffer.v);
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

int main() {
    FILE* readRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-compressed-varlen", "rb");
    assert(readRow);
    FILE* readRowOffset = fopen("/home/inhpc/Documents/data/LiveJournal/col-offset-varlen", "rb");
    assert(readRowOffset);

    TestCheckOffset(readRowOffset);

    // initialize
    uint64_t offset;
    uint64_t unusedInfo;
    uint32_t startU, startV;

    // [4-byte row] [4-byte col] [8-byte offset] [4-byte startU] [4-byte startV]
    int n = fread(&unusedInfo, 8, 1, readRowOffset);
    assert(n);
    n = fread(&offset, 8, 1, readRowOffset);
    assert(n);
    n = fread(&startU, 4, 1, readRowOffset);
    assert(n);
    n = fread(&startV, 4, 1, readRowOffset);
    assert(n);

    // read
    uint64_t nextOffset;
    uint32_t nextU, nextV;
    int32_t decodedDeltaU, decodedDeltaV;
    uint32_t decodedU, decodedV;

    uint64_t debugCounter = 0;
    uint8_t buffer[16];

    FILE* writeRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-varlenint-decode", "wb");
    assert(writeRow);

    while (fread(&unusedInfo, 8, 1, readRowOffset) > 0) {
        fread(&nextOffset, 8, 1, readRowOffset);
        fread(&nextU, 4, 1, readRowOffset);
        fread(&nextV, 4, 1, readRowOffset);

        // fwrite(&startU, 4, 1, writeRow);
        // fwrite(&startV, 4, 1, writeRow);
        // debugCounter += 8;

        printf("offset: %lu nextoffset: %lu\n", offset, nextOffset);
        for (uint64_t i = offset; i < nextOffset;) {
            int n = fread(buffer, 1, 16, readRow);
            int m = decodeX(buffer, &decodedDeltaU, &decodedDeltaV);

            decodedU = startU + decodedDeltaU;
            decodedV = startV + decodedDeltaV;
            i += m;
            fseek(readRow, -n + m, SEEK_CUR);
            fwrite(&decodedU, 4, 1, writeRow);
            fwrite(&decodedV, 4, 1, writeRow);
            debugCounter += 8;
        }

        offset = nextOffset;
        startU = nextU;
        startV = nextV;
    }

    printf("counter: %lu bytes\n", debugCounter);

    // LiveJournal: 551950184

    fclose(readRow);
    fclose(readRowOffset);
    fclose(writeRow);

    FILE* groundTruth = fopen("/home/inhpc/Documents/data/LiveJournal/column", "rb");
    assert(groundTruth);
    FILE* decodedRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-varlenint-decode", "rb");
    assert(decodedRow);

    TestIsDecodedFileEqualToOriginalFile(groundTruth, decodedRow);

    fclose(groundTruth);
    fclose(decodedRow);
    return 0;
}