#include <pthread.h>
#include <stdio.h>

#include "../core/bitmap.h"
#include "../core/graph.h"
#include "../core/time.h"
#include "../core/util.h"
#include "../core/vector.h"

#define MAX_DEPTH 100000000.0

typedef struct {
    graph_t* g;
    vector_t depth;
    bitmap_t activitiesReader;
    bitmap_t activitiesWriter;
    bitmap_t shardLevelActivitiesReader;
    bitmap_t shardLevelActivitiesWriter;
} Channel;

extern inline bool scheduler(const offset_t* restrict off, void* restrict channel) {
    Channel* ch = channel;
    return bitmap_get(&ch->shardLevelActivitiesReader, off->mainAxis) != 0;
}

static inline void fe(const weighted_edge_t* restrict eList, int eLen, void* channel) {
    Channel* ch = channel;
    for (int i = 0; i < eLen; i++) {
        const weighted_edge_t e = eList[i];
        if (bitmap_get(&ch->activitiesReader, e.U)) {
            float r = vector_get_float(&ch->depth, e.V);
            float n = vector_get_float(&ch->depth, e.U) + *((float*)e.W);
            if (n < r) {
                vector_atomic_set_float(&ch->depth, e.V, n);
                bitmap_atomic_set(&ch->activitiesWriter, e.V);
                bitmap_atomic_set(&ch->shardLevelActivitiesWriter, graph_get_partition_id(ch->g, e.V));
            }
        }
    }
}

extern inline void fg(const offset_t* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel) {
    simple8bDecodeWeightedEdgeStream((uint64_t*)compressedEdgeList, compressedEdgeLen >> 3, edgeWeightList, 4, fe, channel);
};

int main(int argc, char** argv) {
    if (argc != 4) {
        printf("%s [graph] [startVertexID] [threads]\n", argv[0]);
        return 0;
    }
    char* input = argv[1];
    uint32_t startVertexID = atoi(argv[2]);
    int threads = atoi(argv[3]);

    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    Channel channel = {
        .g = &g,
    };

    vector_init(&channel.depth, "depth.vector4", true, g.Vertices, sizeof(uint32_t));
    bitmap_init(&channel.activitiesReader, g.Vertices);
    bitmap_init(&channel.activitiesWriter, g.Vertices);
    bitmap_init(&channel.shardLevelActivitiesReader, g.Vertices);
    bitmap_init(&channel.shardLevelActivitiesWriter, g.Vertices);

    for (uint32_t i = 0; i < g.Vertices; i++) {
        vector_set_float(&channel.depth, i, MAX_DEPTH);
    }
    vector_set_float(&channel.depth, startVertexID, .0);

    bitmap_set(&channel.activitiesReader, startVertexID);
    bitmap_set(&channel.shardLevelActivitiesReader, graph_get_partition_id(&g, startVertexID));

    // initialize
    double start = time_now();
    int iteration = 0;
    grid_streamer_t streamer;
    grid_streamer_init(&streamer, &g, SourceOrient, threads);
    while (bitmap_get_set_bits(&channel.activitiesReader) > 0 && iteration < 100) {
        iteration++;
        grid_streamer_foreach(&streamer, scheduler, fg, &channel);

        bitmap_swap(&channel.activitiesReader, &channel.activitiesWriter);
        bitmap_clear_all(&channel.activitiesWriter);

        bitmap_swap(&channel.shardLevelActivitiesReader, &channel.shardLevelActivitiesWriter);
        bitmap_clear_all(&channel.shardLevelActivitiesWriter);
    }
    double took = time_since(start);
    int discovered = 0;
    for (uint32_t i = 0; i < g.Vertices; i++) {
        if (vector_get_float(&channel.depth, i) < MAX_DEPTH) {
            discovered++;
        }
    }
    printf("discovered %d vertices from %d in %.2f seconds.\n", discovered, startVertexID, took);

    vector_t oton;
    vector_init(&oton, "", true, g.Vertices, 4);
    char* otonFn = util_join_path(input, "otn.vector4");
    vector_mmap_file_to_mem(&oton, otonFn);
    free(otonFn);

    for (uint32_t i = 0; i < 100; i++) {
        uint32_t j = vector_get_uint32(&oton, i);
        printf("%d %f\n", i, vector_get_float(&channel.depth, j));
    }

    vector_destroy(&channel.depth);
    bitmap_destroy(&channel.activitiesReader);
    bitmap_destroy(&channel.activitiesWriter);
    grid_streamer_destroy(&streamer);
    graph_destroy(&g);

    return 0;
}