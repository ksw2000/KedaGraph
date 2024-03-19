#include <stdio.h>

#include "../core/graph.h"
#include "../core/time.h"
// #include "../core/util.h"
#include "../core/vector.h"

typedef struct {
    vector_t input;
    vector_t output;
} Channel;

static inline int fe(const weighted_edge_t* restrict eList, int eLen, void* channel) {
    Channel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        weighted_edge_t e = eList[i];
        float w = *((float*)e.W);
        vector_atomic_add_float(&ch->output, e.V, vector_get_float(&ch->input, e.U) * w);
    }
    return 0;
}

extern inline int fg(const offset_t* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel) {
    simple8bDecodeWeightedEdgeStream((uint64_t*)compressedEdgeList, compressedEdgeLen >> 3, edgeWeightList, 4, fe, channel);
    return 0;
};

int main(int argc, char** argv) {
    if (argc != 3) {
        printf("%s [graph] [threads]\n", argv[0]);
        return 0;
    }
    char* input = argv[1];
    int threads = atoi(argv[2]);

    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    Channel channel;

    vector_init(&channel.input, "input.vector4", true, g.Vertices, sizeof(float));
    vector_init(&channel.output, "output.vector4", true, g.Vertices, sizeof(float));

    for (uint32_t i = 0; i < g.Vertices; i++) {
        vector_set_float(&channel.input, i, i);
        vector_set_float(&channel.output, i, 0);
    }

    // initialize
    double start = time_now();
    grid_streamer_t streamer;
    grid_streamer_init(&streamer, &g, SourceOrient, threads);
    grid_streamer_foreach(&streamer, NULL, fg, &channel);

    double took = time_since(start);

    printf("spmv took %.2f seconds.\n", took);

    vector_in_mem_to_mmap(&channel.input);
    vector_in_mem_to_mmap(&channel.output);

    vector_destroy(&channel.input);
    vector_destroy(&channel.output);
    grid_streamer_destroy(&streamer);
    graph_destroy(&g);

    return 0;
}