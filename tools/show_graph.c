#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct __attribute__((__packed__)) weightedEdge {
    uint32_t u;
    uint32_t v;
    float w;
};

struct __attribute__((__packed__)) edge {
    uint32_t u;
    uint32_t v;
};

int main(int argc, char** argv) {
    if (argc == 4) {
        FILE* f = fopen(argv[1], "r");
        int lines = atoi(argv[2]);
        int weight = !strcmp(argv[3], "true");

        if (weight) {
            struct weightedEdge buffer;
            int printed = 0;
            for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
                printf("%d -> %d weight: %.5f\n", buffer.u, buffer.v, buffer.w);
                printed++;
                if (printed == lines) break;
            }
        } else {
            struct edge buffer;
            int printed = 0;
            for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
                printf("%d -> %d\n", buffer.u, buffer.v);
                printed++;
                if (printed == lines) break;
            }
        }

        fclose(f);
    } else {
        printf("[0]: input filename [1]: lines [2]: weight(true/false)\n");
    }

    return 0;
}