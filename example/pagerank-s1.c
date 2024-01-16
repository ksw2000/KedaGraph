#include <stdio.h>

#include "../core/graph.h"
#include "../core/time.h"
#include "../core/util.h"
#include "../core/vector.h"

const char* LiveJournal = "/home/inhpc/Documents/data/cgraph/LiveJournal_with_weight_p4/";
const char* LiveJournalCGraphP4 = "/home/inhpc/Documents/data/cgraph/LiveJournal_cgraph_p4/";
const char* LiveJournalCGraphP8 = "/home/inhpc/Documents/data/LiveJournal_cgraph_p8/";
const char* Twitter2010 = "/home/inhpc/Documents/data/Twitter2010/";
const char* Twitter2010CGraphP32 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p32/";
const char* Twitter2010CGraphP48 = "/home/inhpc/Documents/data/cgraph/Twitter2010_cgraph_p48/";
const char* Twitter2010CGraphP64 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p64/";
const char* LiveJournalHDD = "/mnt/7AE2D5D5E2D595AB/data/LiveJournal/";
const char* Twitter2010HDD = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010/";

typedef struct {
    vector_t pagerank;
    vector_t sum;
} PRChannel;

static inline void fe(const edge_t* eList, int eLen, void* channel) {
    PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        vector_atomic_add_float(&ch->sum, e.V, vector_get_float(&ch->pagerank, e.U));
    }
}

extern inline void fg(const offset_t* off, const void* rawEdgeList, int rawEdgeListLen, const void *edgeWeightList, void* channel) {
    simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
};

int main() {
    // config
    const int iterations = 10;
    const int threads = 8;
    const char* input = LiveJournal;
    printf("input = %s\n", input);

    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    PRChannel channel;

    char* pagerankVectorFn = util_join_path(input, "pagerank.cgraph");
    vector_init(&channel.pagerank, pagerankVectorFn, true, g.Vertices, sizeof(float));
    free(pagerankVectorFn);

    char* sumVectorFn = util_join_path(input, "sum.cgraph");
    vector_init(&channel.sum, sumVectorFn, true, g.Vertices, sizeof(float));
    free(sumVectorFn);

    // initialize
    double start = time_now();

    // load degree
    char* outDegreeFn = util_join_path(input, "out-degree.vector4");
    vector_t degree;
    vector_init(&degree, outDegreeFn, true, g.Vertices, sizeof(uint32_t));
    vector_mmap_file_to_mem(&degree, outDegreeFn);
    free(outDegreeFn);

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
                vector_set_float(&channel.pagerank, j, (0.15f + 0.85f * vector_get_float(&channel.sum, j)) / (float)vector_get_float(&degree, j));
                vector_set_float(&channel.sum, j, .0f);
            }
        }
        printf("iteration %d cost %.2lfs\n", i, time_since(eachIteration));
    }

    printf("%d iterations of pagerank took %.2f seconds\n", iterations, time_since(start));

    // print the previous 10 pagerank value
    for(int i = 0; i < 10; i++){
        printf("[%2d] %.4f\n", i, vector_get_float(&channel.pagerank, (uint32_t)i));
    }

    // free the allocated memory
    grid_streamer_destroy(&streamer);
    vector_destroy(&degree);
    vector_destroy(&channel.sum);
    vector_destroy(&channel.pagerank);
    graph_destroy(&g);

    return 0;
}
