#include <assert.h>
#include <stdio.h>

#include "../config/config.h"
#include "../type/type.h"

int decodeX(uint8* encoded, int32* decodedU, int32* decodedV) {
    int i = 0;
    // decode U
    uint32 tmp = 0;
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

void showHeadOfOriginalFile() {
    FILE* original = fopen("/home/inhpc/Documents/data/LiveJournal/row", "rb");
    assert(original);
    uint32 u, v = 52891;
    for (int i = 0; v >= 52890; i++) {
        fread(&u, 4, 1, original);
        fread(&v, 4, 1, original);
        printf("u: %u v: %u\n", u, v);
    }
}

typedef struct {
    uint32 U;
    uint32 V;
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

int main() {
    FILE* readRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-compressed-varlen", "rb");
    assert(readRow);
    FILE* readRowOffset = fopen("/home/inhpc/Documents/data/LiveJournal/col-offset-varlen", "rb");
    assert(readRowOffset);
    FILE* writeRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-varlenint-decode", "wb");
    assert(writeRow);

    // initialize
    uint64 offset;
    uint64 unusedInfo;
    uint32 startU, startV;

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
    uint64 nextOffset;
    uint32 nextU, nextV;
    int32 decodedDeltaU, decodedDeltaV;
    uint32 decodedU, decodedV;

    uint64 debugCounter = 0;
    uint8 buffer[16];
    while (fread(&unusedInfo, 8, 1, readRowOffset) > 0) {
        fread(&nextOffset, 8, 1, readRowOffset);
        fread(&nextU, 4, 1, readRowOffset);
        fread(&nextV, 4, 1, readRowOffset);

        // fwrite(&startU, 4, 1, writeRow);
        // fwrite(&startV, 4, 1, writeRow);
        // debugCounter += 8;

        printf("offset: %llu nextoffset: %llu\n", offset, nextOffset);
        for (uint64 i = offset; i < nextOffset;) {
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

    printf("counter: %llu bytes", debugCounter);

    // LiveJournal: 551950184

    fclose(readRow);
    fclose(readRowOffset);
    fclose(writeRow);

test:
    FILE* groundTruth = fopen("/home/inhpc/Documents/data/LiveJournal/column", "rb");
    assert(groundTruth);
    FILE* decodedRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-varlenint-decode", "rb");
    assert(decodedRow);

    TestIsDecodedFileEqualToOriginalFile(groundTruth, decodedRow);

    fclose(groundTruth);
    fclose(decodedRow);
    return 0;
}