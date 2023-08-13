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
        assert(false);
    } else {
        printf("✅ TestIsDecodedFileEqualToOriginalFile() Success\n");
    }
}

void showHeadOfOriginalFile() {
    FILE* original = fopen("/home/inhpc/Documents/data/LiveJournal/row", "rb");
    assert(original);
    FILE* decoded = fopen("/home/inhpc/Documents/data/LiveJournal/row-varlen2-decode", "rb");
    assert(decoded);
    uint32_t u, v = 52891;
    uint32_t x, y;
    for (int i = 0; v >= 52890; i++) {
        fread(&u, 4, 1, original);
        fread(&v, 4, 1, original);
        fread(&x, 4, 1, decoded);
        fread(&y, 4, 1, decoded);
        printf("u: %u v: %u u':%d v':%d\n", u, v, x, y);
    }
    fclose(original);
    fclose(decoded);
}

int main() {
    // showHeadOfOriginalFile();
    // return 0;

    FILE* readRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-compressed-varlen2", "rb");
    assert(readRow);
    FILE* readRowOffset = fopen("/home/inhpc/Documents/data/LiveJournal/col-offset-varlen2", "rb");
    assert(readRowOffset);
    FILE* writeRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-varlen2-decode", "wb");
    assert(writeRow);

    // initialize
    uint64_t offset;
    uint64_t unusedInfo;

    // [4-byte row] [4-byte col] [8-byte offset]
    int n = fread(&unusedInfo, 8, 1, readRowOffset);
    assert(n);
    n = fread(&offset, 8, 1, readRowOffset);
    assert(n);

    // read
    uint64_t nextOffset;
    uint32_t nextU, nextV;
    int32_t decodedDeltaU, decodedDeltaV;

    uint64_t debugCounter = 0;
    uint8_t buffer[16];
    uint32_t decodedU = 0, decodedV = 0;
    while (fread(&unusedInfo, 8, 1, readRowOffset) > 0) {
        fread(&nextOffset, 8, 1, readRowOffset);
        decodedU = 0;
        decodedV = 0;
        printf("offset: %lu nextoffset: %lu\n", offset, nextOffset);
        for (uint64_t i = offset; i < nextOffset;) {
            int n = fread(buffer, 1, 16, readRow);
            int m = decodeX(buffer, &decodedDeltaU, &decodedDeltaV);

            decodedU = decodedU + decodedDeltaU;
            decodedV = decodedV + decodedDeltaV;

            i += m;
            fseek(readRow, -n + m, SEEK_CUR);
            fwrite(&decodedU, 4, 1, writeRow);
            fwrite(&decodedV, 4, 1, writeRow);
            debugCounter += 8;
        }

        offset = nextOffset;
    }

    printf("counter: %lu bytes", debugCounter);

    // LiveJournal: 551950184

    fclose(readRow);
    fclose(readRowOffset);
    fclose(writeRow);

test:
    FILE* groundTruth = fopen("/home/inhpc/Documents/data/LiveJournal/column", "rb");
    assert(groundTruth);
    FILE* decodedRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-varlen2-decode", "rb");
    assert(decodedRow);

    TestIsDecodedFileEqualToOriginalFile(groundTruth, decodedRow);

    fclose(groundTruth);
    fclose(decodedRow);
    return 0;
}