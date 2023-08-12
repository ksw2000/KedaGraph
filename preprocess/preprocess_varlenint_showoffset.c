#include <assert.h>
#include <fcntl.h>  // open()
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>  // read() write() pread()

#include "../config/config.h"
#include "../type/type.h"

struct line {
    uint32 i;
    uint32 j;
    uint64 offset;
    uint32 u;
    uint32 v;
};

int main() {
    FILE* f = fopen("../data/LiveJournal/col-offset-varlen", "rb");
    assert(f);

    struct line buffer;

    int k = 0;
    int len = 0;
    for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
        if (k > 0) {
            len = buffer.offset - len;
        }
        printf("block-%u-%d offset:%10llu len: %d u:%u v:%u\n", buffer.i, buffer.j, buffer.offset, len, buffer.u, buffer.v);
        if (len > config.IOSIZE) {
            printf("Error\n");
        }
        len = buffer.offset;
        k++;
    }

    fclose(f);
    return 0;
}