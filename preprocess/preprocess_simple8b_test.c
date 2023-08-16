#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "../config/config.h"
#include "../simple8b/encoding.h"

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
        fread(&buffer2, 8, 1, decodeFile);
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

int main() {
    FILE* readRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-compressed-simple8b", "rb");
    assert(readRow);
    FILE* readRowOffset = fopen("/home/inhpc/Documents/data/LiveJournal/col-offset-simple8b", "rb");
    assert(readRowOffset);

    TestCheckOffset(readRowOffset);
    // return 0;

    // initialize
    uint64_t offset;
    uint64_t unusedInfo;
    uint64_t decoded[240];

    // [4-byte row] [4-byte col] [8-byte offset]
    int n = fread(&unusedInfo, 8, 1, readRowOffset);
    assert(n);
    n = fread(&offset, 8, 1, readRowOffset);
    assert(n);

    // read
    uint64_t nextOffset;

    uint64_t debugCounter = 0;
    uint64_t buffer;
    uint32_t decodedU = 0, decodedV = 0;

    FILE* writeRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-simple8b-decode", "wb");
    assert(writeRow);

    while (fread(&unusedInfo, 8, 1, readRowOffset) > 0) {
        fread(&nextOffset, 8, 1, readRowOffset);
        decodedU = 0;
        decodedV = 0;
        printf("offset: %lu nextoffset: %lu\n", offset, nextOffset);
        int uvFlag = 0;
        for (uint64_t i = offset; i < nextOffset;) {
            int n = fread(&buffer, 8, 1, readRow);
            if (n == 0) break;
            i += 8 * n;
            int m = Simple8bDecode(decoded, buffer);
            for (int j = 0; j < m; j++) {
                if ((uvFlag & 1) == 0) {
                    decodedU = (uint32_t)(decoded[j]) ^ decodedU;
                    fwrite(&decodedU, 4, 1, writeRow);
                } else {
                    decodedV = (uint32_t)(decoded[j]) ^ decodedV;
                    fwrite(&decodedV, 4, 1, writeRow);
                }
                debugCounter += 4;
                uvFlag++;
            }
        }
        if (uvFlag & 1) {
            fseek(writeRow, -4, SEEK_CUR);
            debugCounter -= 4;
        }
        offset = nextOffset;
    }

    printf("counter: %lu bytes\n", debugCounter);

    fclose(readRow);
    fclose(readRowOffset);
    fclose(writeRow);

    FILE* groundTruth = fopen("/home/inhpc/Documents/data/LiveJournal/column", "rb");
    assert(groundTruth);
    FILE* decodedRow = fopen("/home/inhpc/Documents/data/LiveJournal/col-simple8b-decode", "rb");
    assert(decodedRow);

    TestIsDecodedFileEqualToOriginalFile(groundTruth, decodedRow);

    fclose(groundTruth);
    fclose(decodedRow);
    return 0;
}