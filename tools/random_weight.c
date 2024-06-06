#include <stdio.h>
#include <stdlib.h>

struct edge {
    int u;
    int v;
};

struct __attribute__((__packed__)) weightedEdge {
    int u;
    int v;
    float weight;
};

int main(int argc, char** argv) {
    if (argc == 4) {
        char* input = argv[1];
        char* output = argv[2];
        int seed = atoi(argv[3]);
        srand(seed);

        printf("loading %s\n", input);
        printf("random seed %d\n", seed);
        FILE* f = fopen(input, "r");
        FILE* g = fopen(output, "w");
        struct edge buffer;
        struct weightedEdge writeBuffer;
        for (int n = fread(&buffer, sizeof(buffer), 1, f); n; n = fread(&buffer, sizeof(buffer), 1, f)) {
            writeBuffer.u = buffer.u;
            writeBuffer.v = buffer.v;
            writeBuffer.weight = (float)rand() / (float)RAND_MAX;
            fwrite(&writeBuffer, sizeof(writeBuffer), 1, g);
        }
        fclose(f);
        fclose(g);
    } else {
        printf("[0]: input filename [2]: output filename [1]: random seed\n");
    }
}