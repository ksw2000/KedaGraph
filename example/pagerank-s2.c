#include <stdio.h>
#include <string.h>

#include "../core/config.h"
#include "../core/graph.h"
#include "../core/time.h"
#include "../core/vector.h"
#include "../core/util.h"

const char* LiveJournal = "/home/inhpc/Documents/data/cgraph/LiveJournal_with_weight_p4/";
const char* LiveJournalCGraphP4 = "/home/inhpc/Documents/data/LiveJournal_cgraph_p4/";
const char* LiveJournalCGraphP8 = "/home/inhpc/Documents/data/LiveJournal_cgraph_p8/";
const char* Twitter2010 = "/home/inhpc/Documents/data/Twitter2010/";
const char* Twitter2010CGraphP32 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p32/";
const char* Twitter2010CGraphP48 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p48/";
const char* Twitter2010CGraphP48HDD = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010_cgraph_p48/";
const char* Twitter2010CGraphP64 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p64/";
const char* LiveJournalHDD = "/mnt/7AE2D5D5E2D595AB/data/LiveJournal/";
const char* Twitter2010HDD = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010/";
const char* Friendster = "/home/inhpc/Documents/data/friendster_cgraph_p48/";
const char* FriendsterHDD = "/mnt/7AE2D5D5E2D595AB/data/friendster_cgraph_p48/";

typedef struct {
    vector_t degree;
    vector_t pagerank;
    vector_t sum;
    vector_t sumSecond;
} PRChannel;

static inline void postProcessForEachShard(uint32_t vertexIDBegin, uint32_t vertexIDEnd, void* channel) {
    PRChannel* ch = channel;
    // not include vertexIDEnd
    for (uint32_t i = vertexIDBegin; i < vertexIDEnd; i++) {
        float sum = vector_get_float(&ch->sum, i);
        float degree = (float)vector_get_uint32(&ch->degree, i);
        vector_set_float(&ch->sum, i, (.15f + .85f * sum) / degree);
    }
}

static inline void feWithCrossProp(const edge_t* eList, int eLen, void* channel) {
    PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        vector_atomic_add_float(&ch->sum, e.V, vector_get_float(&ch->pagerank, e.U));
        vector_atomic_add_float(&ch->sumSecond, e.V, vector_get_float(&ch->sum, e.U));
    }
}

static inline void feForIntraPropagation(const edge_t* eList, int eLen, void* channel) {
    PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        vector_atomic_add_float(&ch->sumSecond, e.V, vector_get_float(&ch->sum, e.U));
    }
}

static inline void fe(const edge_t* eList, int eLen, void* channel) {
    PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        vector_atomic_add_float(&ch->sum, e.V, vector_get_float(&ch->pagerank, e.U));
    }
}

extern inline void fgPrimary(const offset_t* off, const void* rawEdgeList, int rawEdgeListLen, void* channel) {
    if (off->mainAxis > off->crossAxis) {
        simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, feWithCrossProp, channel);
    } else {
        simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
    }
};

extern inline void fgForIntraPropagation(const offset_t* off, const void* rawEdgeList, int rawEdgeListLen, void* channel) {
    simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, feForIntraPropagation, channel);
};

extern inline void fgSecondary(const offset_t* off, const void* rawEdgeList, int rawEdgeListLen, void* channel) {
    simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
};

int main(int argc, char** args) {
    // config
    const int iterations = 10;
    const char* input = LiveJournal;
    const int threads = 8;
    printf("input = %s\n", input);

    // declare graph and vectors
    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);
    PRChannel channel;

    char* pagerankVectorFn = util_join_path(input, "pagerank.s2.cgraph");
    vector_init(&channel.pagerank, pagerankVectorFn, true, g.Vertices, sizeof(float));
    free(pagerankVectorFn);

    char* sumVectorFn = util_join_path(input, "sum.s2.cgraph");
    vector_init(&channel.sum, sumVectorFn, true, g.Vertices, sizeof(float));
    free(sumVectorFn);

    char* sumSecondVectorFn = util_join_path(input, "sumsecond.s2.cgraph");
    vector_init(&channel.sumSecond, sumSecondVectorFn, true, g.Vertices, sizeof(float));
    free(sumSecondVectorFn);

    // load degree
    double start = time_now();

    char* outDegreeFn = util_join_path(input, "out-degree.vector4");
    vector_init(&channel.degree, outDegreeFn, true, g.Vertices, sizeof(uint32_t));
    vector_mmap_file_to_mem(&channel.degree, outDegreeFn);
    free(outDegreeFn);

    printf("loading degree took %.2f seconds\n", time_since(start));

    start = time_now();

    // initialize pagerank
    for (int i = 0; i < g.Vertices; i++) {
        vector_set_float(&channel.pagerank, i, 1.f / (float)vector_get_uint32(&channel.degree, i));
    }

    int64_t KB = 1024;
    int64_t MB = 1024 * KB;
    int64_t GB = 1024 * MB;
    int64_t memory = 16LL * GB - vector_size(&channel.degree) - vector_size(&channel.pagerank) -
                     vector_size(&channel.sum) - vector_size(&channel.sumSecond) - 8 * config.IOSIZE;
    memory = memory * 0.25;

    if (argc > 1 && !strcmp(args[1], "nocache")) {
        printf("no cache\n");
        memory = 0;
    }

    printf("memory: %.2f MB\n", memory / 1024.0 / 1024.0);
    advanced_streamer_t streamer;
    advanced_streamer_init(&streamer, &g, DestinationOrient, threads, memory);

    for (int i = 0; i < iterations; i++) {
        if (i % 2 == 0) {
            double startPrimary = time_now();
            advanced_streamer_foreach_primary(&streamer, NULL, fgPrimary, fgForIntraPropagation,
                                              i != iterations - 1 ? postProcessForEachShard : NULL, &channel);

            if (i != iterations - 1) {
                for (int j = 0; j < g.Vertices; j++) {
                    vector_set_float(&channel.pagerank, j, vector_get_float(&channel.sum, j));
                    vector_set_float(&channel.sum, j, vector_get_float(&channel.sumSecond, j));
                }
            }
            printf("iteration %d took %.2lfs\n", i, time_since(startPrimary));
        } else {
            double startSecondary = time_now();
            advanced_streamer_foreach_secondary(&streamer, NULL, fgSecondary, &channel);
            if (i != iterations - 1) {
                for (int j = 0; j < g.Vertices; j++) {
                    float sumJ = vector_get_float(&channel.sum, j);
                    float degreeJ = (float)vector_get_uint32(&channel.degree, j);
                    vector_set_float(&channel.pagerank, j, (.15f + .85f * sumJ) / degreeJ);
                    vector_set_float(&channel.sum, j, .0f);
                    vector_set_float(&channel.sumSecond, j, .0f);
                }
            }
            printf("iteration %d took %.2lfs\n", i, time_since(startSecondary));
        }

        if (i == iterations - 1) {
            for (int j = 0; j < g.Vertices; j++) {
                vector_set_float(&channel.pagerank, j, (.15f + .85f * vector_get_float(&channel.sum, j)));
            }
        }
    }

    printf("%d iterations of pagerank took %.2f seconds\n", iterations, time_since(start));

    // print the previous 10 pagerank value
    for (int i = 0; i < 10; i++) {
        printf("[%2d] %.4f\n", i, vector_get_float(&channel.pagerank, (uint32_t)i));
    }

    // free the allocated memory
    advanced_streamer_destroy(&streamer);
    vector_destroy(&channel.degree);
    vector_destroy(&channel.pagerank);
    vector_destroy(&channel.sum);
    vector_destroy(&channel.sumSecond);
    graph_destroy(&g);

    return 0;
}
