#include "encoding.h"

#include <stdio.h>

int main() {
    uint64_t src[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    uint64_t encoded;
    int n = Simple8bEncode(src, sizeof(src) / sizeof(src[0]), &encoded);
    printf("%d %lx\n", n, encoded);
    printf("%d %lb\n", n, encoded);
    // 1110 010100 010010 010000 001110 001100 001010 001000 000110 000100 00001
    //         10    9      8      7       6      5     4      3      2      1
    uint64_t decoded[240];

    int m = Simple8bDecode(decoded, encoded);
    for (int i = 0; i < m; i++) {
        printf("[%d] = %lu\n", i, decoded[i]);
    }

    return 0;
}