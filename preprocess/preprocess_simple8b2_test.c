#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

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

struct line {
    uint32_t i;
    uint32_t j;
    uint64_t startOffset;
    // uint64_t endOffset;
    // uint32_t atLeastCompressedEdge;
} buffer, buffer2;

struct queue {
    int head;
    int len;
    int cap;
    uint32_t* list;
};

static inline struct queue* NewQueue(int lnCap) {
    struct queue* q = malloc(sizeof(struct queue));
    q->head = 0;
    q->len = 0;
    q->cap = 1 << lnCap;
    q->list = calloc(1 << lnCap, sizeof(uint32_t));
    return q;
}

static inline void ResetQueue(struct queue* restrict q){
    q->head = 0;
    q->len = 0;
}

static inline void Enqueue(struct queue* restrict q, uint32_t el) {
    if (q->len == q->cap) {
        // enlarge
        uint32_t* newList = calloc(q->cap << 1, sizeof(uint32_t));
        for (int i = 0; i < q->len; q++) {
            newList[i] = q->list[(q->head + i) & (q->cap - 1)];
        }
        free(q->list);
        q->list = newList;
        q->cap = q->cap << 1;
        q->head = 0;
    }
    q->list[(q->head + q->len) & (q->cap - 1)] = el;
    q->len++;
}

static inline uint32_t Dequeue(struct queue* restrict q) {
    uint32_t ret = q->list[q->head];
    q->len--;
    q->head = (q->head + 1) & (q->cap - 1);
    return ret;
}

static inline int LenOfQueue(const struct queue* restrict q) {
    return q->len;
}

static inline int min(int a, int b) {
    return a < b ? a : b;
}

// void TestCheckOffset(FILE* offsetFile) {
//     uint64_t edges = 0;
//     for (int n = fread(&buffer, sizeof(buffer), 1, offsetFile); n; n = fread(&buffer, sizeof(buffer), 1, offsetFile)) {
//         printf("block-%u-%u startOffset:%10lu endOffset:%10lu edge:%8u\n", buffer.i, buffer.j, buffer.startOffset, buffer.endOffset, buffer.atLeastCompressedEdge);
//         assert(buffer.endOffset - buffer.startOffset <= config.IOSIZE);
//         edges += buffer.atLeastCompressedEdge;
//     }
//     printf("edges: %lu (%ld)", edges, edges - 68993773);

//     printf("✅ TestCheckOffset() Success\n");
//     fseek(offsetFile, 0, SEEK_SET);
// }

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
    uint64_t decodedReceiver[240];
    uint64_t debugCounter = 0;
    uint64_t* readBuffer = calloc(config.IOSIZE / 8, sizeof(uint64_t));

    FILE* writeRow = fopen(writeDecodedFilename, "wb");
    assert(writeRow);

    struct queue* queueU = NewQueue(10);
    struct queue* queueV = NewQueue(10);
    
    int n = fread(&buffer, sizeof(buffer), 1, readRowOffset);
    assert(n);

    uint64_t offset = buffer.startOffset;
    uint64_t nextOffset; 
    while(fread(&buffer, sizeof(buffer), 1, readRowOffset)) {
        nextOffset = buffer.startOffset;

        int unpackedU = 0;
        int unpackedV = 0;
        uint32_t decodedU = 0;
        uint32_t decodedV = 0;
        ResetQueue(queueU);
        ResetQueue(queueV);
        // uint64_t i = buffer.startOffset;
        uint64_t len = nextOffset - offset;  // unit: byes
        // uint32_t k = buffer.atLeastCompressedEdge;
        fseek(readRow, offset, SEEK_SET);
        int check = fread(readBuffer, sizeof(uint64_t), len / 8, readRow);
        assert(check == len / 8);
        for (int i = 0; i < len/8; i++) {
            // when unpackedU <= unpackedV, unpackedU
            int unpacked = Simple8bDecode(decodedReceiver, readBuffer[i]);
            if (unpackedU <= unpackedV) {
                unpackedU += unpacked;
                for (int j = 0; j < unpacked; j++) {
                    Enqueue(queueU, decodedReceiver[j]);
                }
            } else {
                unpackedV += unpacked;
                for (int j = 0; j < unpacked; j++) {
                    Enqueue(queueV, decodedReceiver[j]);
                }
            }
            int available = min(LenOfQueue(queueU), LenOfQueue(queueV));
            for (int j = 0; j < available; j++) {
                decodedU = Dequeue(queueU) ^ decodedU;
                decodedV = Dequeue(queueV) ^ decodedV;
                fwrite(&decodedU, sizeof(decodedU), 1, writeRow);
                fwrite(&decodedV, sizeof(decodedV), 1, writeRow);
                debugCounter += 8;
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