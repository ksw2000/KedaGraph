#include "../core/simple8b.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "../core/time.h"
// #include <rand.h>

int main() {
    uint64_t src[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    uint64_t encoded;
    int n = simple8b_encode(src, sizeof(src) / sizeof(src[0]), &encoded);
    // 1110 010100 010010 010000 001110 001100 001010 001000 000110 000100 00001
    //         10    9      8      7       6      5     4      3      2      1
    uint32_t decoded[240];

    int m = simple8b_decode32(decoded, encoded);
    for (int i = 0; i < m; i++) {
        assert(src[i] == decoded[i]);
    }

    // generate random integers
    srand(2024);
    const int testLength = 500000000;
    double encodingTook = 0;
    double decodingTook = 0;
    uint64_t* src2 = malloc(sizeof(uint64_t) * testLength);
    for (int i = 0; i < testLength; i++) {
        int r = rand() % UINT32_MAX;
        src2[i] = r;
    }

    for (int finish = 0; finish < testLength;) {
        // pack
        double since = time_now();
        int n = simple8b_encode(src2 + finish, testLength - finish, &encoded);
        encodingTook += time_since(since);

        // unpacked
        since = time_now();
        int m = simple8b_decode32(decoded, encoded);
        decodingTook += time_since(since);

        for (int i = 0; i < m; i++) {
            assert((uint32_t)(src2[finish + i]) == decoded[i]);
        }
        finish += n;
    }

    printf("✅ Test simple8b_encode() success\n");
    printf("✅ Test simple8b_decode32() success\n");
    printf("Encoding: %.3lf s\n", encodingTook);
    printf("Decoding: %.3lf s\n", decodingTook);

    return 0;
}