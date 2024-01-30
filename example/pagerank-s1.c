#include <stdio.h>

#include "../core/graph.h"
#include "../core/time.h"
#include "../core/util.h"
#include "../core/vector.h"

typedef struct {
    vector_t pagerank;
    vector_t sum;
} PRChannel;

static inline int fe(const edge_t* eList, int eLen, void* channel) {
    PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        vector_atomic_add_float(&ch->sum, e.V, vector_get_float(&ch->pagerank, e.U));
    }
    return 0;
}

extern inline void fg(const offset_t* off, const void* rawEdgeList, int rawEdgeListLen, const void* edgeWeightList, void* channel) {
    simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
};

int main(int argc, char** argv) {
    if (argc != 4) {
        printf("%s [graph] [iterations] [threads]\n", argv[0]);
        return 0;
    }
    char* input = argv[1];
    int iterations = atoi(argv[2]);
    int threads = atoi(argv[3]);

    // config
    printf("input = %s\n", input);
    printf("iterations = %d\n", iterations);
    printf("threads = %d\n", threads);

    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    PRChannel channel;

    char* pagerankVectorFn = util_join_path(input, "pagerank.vector4");
    vector_init(&channel.pagerank, pagerankVectorFn, true, g.Vertices, sizeof(float));
    free(pagerankVectorFn);

    char* sumVectorFn = util_join_path(input, "sum.vector4");
    vector_init(&channel.sum, sumVectorFn, true, g.Vertices, sizeof(float));
    free(sumVectorFn);

    // initialize
    double start = time_now();

    // load degree
    vector_t degree;
    graph_get_outdegree(&g, &degree);

    // initialize pagerank
    for (int i = 0; i < g.Vertices; i++) {
        vector_set_float(&channel.pagerank, i, 1.f / (float)vector_get_uint32(&degree, i));
    }

    printf("loading degree took %.2f seconds\n", time_since(start));

    start = time_now();

    grid_streamer_t streamer;
    grid_streamer_init(&streamer, &g, DestinationOrient, threads);
    for (int i = 0; i < iterations; i++) {
        double eachIteration = time_now();
        grid_streamer_foreach(&streamer, NULL, fg, &channel);
        if (i == iterations - 1) {
            for (int j = 0; j < g.Vertices; j++) {
                vector_set_float(&channel.pagerank, j, (0.15f + 0.85f * vector_get_float(&channel.sum, j)));
            }
        } else {
            for (int j = 0; j < g.Vertices; j++) {
                vector_set_float(&channel.pagerank, j, (0.15f + 0.85f * vector_get_float(&channel.sum, j)) / (float)vector_get_uint32(&degree, j));
                vector_set_float(&channel.sum, j, .0f);
            }
        }
        printf("iteration %d cost %.2lfs\n", i, time_since(eachIteration));
    }

    printf("%d iterations of pagerank took %.2f seconds\n", iterations, time_since(start));

    // print the previous 10 pagerank value
    for (int i = 0; i < 10; i++) {
        printf("[%2d] %.4f\n", i, vector_get_float(&channel.pagerank, (uint32_t)i));
    }

    vector_in_mem_to_mmap(&channel.pagerank);

    // free the allocated memory
    grid_streamer_destroy(&streamer);
    vector_destroy(&degree);
    vector_destroy(&channel.sum);
    vector_destroy(&channel.pagerank);
    graph_destroy(&g);

    return 0;
}
