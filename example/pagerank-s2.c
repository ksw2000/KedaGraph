#include <stdio.h>
#include <string.h>

#include "../core/config.h"
#include "../core/graph.h"
#include "../core/time.h"
#include "../core/util.h"
#include "../core/vector.h"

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

static inline int feWithCrossProp(const edge_t* eList, int eLen, void* channel) {
    PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        vector_atomic_add_float(&ch->sum, e.V, vector_get_float(&ch->pagerank, e.U));
        vector_atomic_add_float(&ch->sumSecond, e.V, vector_get_float(&ch->sum, e.U));
    }
    return 0;
}

static inline int feForIntraPropagation(const edge_t* eList, int eLen, void* channel) {
    PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        vector_atomic_add_float(&ch->sumSecond, e.V, vector_get_float(&ch->sum, e.U));
    }
    return 0;
}

static inline int fe(const edge_t* eList, int eLen, void* channel) {
    PRChannel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        vector_atomic_add_float(&ch->sum, e.V, vector_get_float(&ch->pagerank, e.U));
    }
    return 0;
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

int main(int argc, char** argv) {
    if (argc != 5) {
        printf("%s [graph] [iterations] [threads] [memory (GB)]\n", argv[0]);
        return 0;
    }
    char* input = argv[1];
    int iterations = atoi(argv[2]);
    int threads = atoi(argv[3]);
    int64_t memory = atoi(argv[4]);

    // declare graph and vectors
    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);
    PRChannel channel;

    char* pagerankVectorFn = util_join_path(input, "pagerank.s2.vector4");
    vector_init(&channel.pagerank, pagerankVectorFn, true, g.Vertices, sizeof(float));
    free(pagerankVectorFn);

    char* sumVectorFn = util_join_path(input, "sum.s2.vector4");
    vector_init(&channel.sum, sumVectorFn, true, g.Vertices, sizeof(float));
    free(sumVectorFn);

    char* sumSecondVectorFn = util_join_path(input, "sumsecond.s2.vector4");
    vector_init(&channel.sumSecond, sumSecondVectorFn, true, g.Vertices, sizeof(float));
    free(sumSecondVectorFn);

    // load degree
    double start = time_now();
    graph_get_outdegree(&g, &channel.degree);
    printf("loading degree took %.2f seconds\n", time_since(start));

    start = time_now();

    // initialize pagerank
    for (int i = 0; i < g.Vertices; i++) {
        vector_set_float(&channel.pagerank, i, 1.f / (float)vector_get_uint32(&channel.degree, i));
    }

    const int64_t GB = 1LL << 30;
    memory = memory * GB - vector_size(&channel.degree) - vector_size(&channel.pagerank) -
             vector_size(&channel.sum) - vector_size(&channel.sumSecond) - 8 * config.IOSIZE;
    memory = memory * 0.7;
    if (memory < 0) {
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

    // print the first 10 pagerank value
    for (int i = 0; i < 10; i++) {
        printf("[%2d] %.4f\n", i, vector_get_float(&channel.pagerank, (uint32_t)i));
    }

    // vector_t otn;
    // graph_get_old_vertex_id_to_new_vertex_id(&g, &otn);
    // vector_t pagerank2;
    // char* pagerank2Fn = util_join_path(input, "pagerank.ori.vector4");
    // vector_init(&pagerank2, pagerank2Fn, true, g.Vertices, sizeof(float));
    // free(pagerank2Fn);
    // for (int i = 0; i < g.Vertices; i++) {
    //     vector_set_float(&pagerank2, i, vector_get_float(&channel.pagerank, vector_get_uint32(&otn, i)));
    // }
    // vector_in_mem_to_mmap(&pagerank2);

    // vector_destroy(&pagerank2);
    // vector_destroy(&otn);

    // free the allocated memory
    advanced_streamer_destroy(&streamer);
    vector_destroy(&channel.degree);
    vector_destroy(&channel.pagerank);
    vector_destroy(&channel.sum);
    vector_destroy(&channel.sumSecond);
    graph_destroy(&g);

    return 0;
}
