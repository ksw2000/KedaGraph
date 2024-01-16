#include <pthread.h>
#include <stdio.h>

#include "../core/bitmap.h"
#include "../core/graph.h"
#include "../core/time.h"
#include "../core/vector.h"
#include "../core/util.h"

#define MAX_DEPTH 100000000.0

const char* LiveJournal = "/home/inhpc/Documents/data/cgraph/LiveJournal_with_weight_p4/";
const char* LiveJournalWithoutReIndex = "/home/inhpc/Documents/data/cgraph/LiveJournal_p4_without_reindex/";
const char* LiveJournalWithoutReIndexHDD = "/mnt/7AE2D5D5E2D595AB/data/cgraph/LiveJournal_p4_without_reindex/";
const char* Twitter2010 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p48_3/";
const char* LiveJournalHDD = "/mnt/7AE2D5D5E2D595AB/data/cgraph/LiveJournal_with_weight_cgraph_p4/";
const char* Twitter2010HDD = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010/Twitter2010/";

typedef struct {
    graph_t* g;
    int activities;
    vector_t depth;
    bitmap_t activitiesReader;
    bitmap_t activitiesWriter;
    bitmap_t shardLevelActivitiesReader;
    bitmap_t shardLevelActivitiesWriter;
    pthread_mutex_t lock;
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

                pthread_mutex_lock(&ch->lock);
                bitmap_set(&ch->activitiesWriter, e.V);
                bitmap_set(&ch->shardLevelActivitiesWriter, graph_get_partition_id(ch->g, e.V));
                ch->activities++;
                pthread_mutex_unlock(&ch->lock);
            }
        }
    }
}

extern inline void fg(const offset_t* off, const void* compressedEdgeList, int compressedEdgeLen, const void* edgeWeightList, void* channel) {
    simple8bDecodeWeightedEdgeStream((uint64_t*)compressedEdgeList, compressedEdgeLen >> 3, edgeWeightList, 4, fe, channel);
};

int main() {
    // const uint32_t startVertexID = 3993492;
    // const char* input = LiveJournal;

    const uint32_t startVertexID = 0;
    const char* input = LiveJournalWithoutReIndex;

    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    Channel channel = {
        .g = &g,
        .activities = 1,
        // .depth = NewVector("depth", true, g->Vertices, sizeof(uint32_t)),
        // .activitiesReader = NewBitmap(g->Vertices),
        // .activitiesWriter = NewBitmap(g->Vertices),
        // .shardLevelActivitiesReader = NewBitmap(g->Partitions),
        // .shardLevelActivitiesWriter = NewBitmap(g->Partitions),
    };

    vector_init(&channel.depth, "depth", true, g.Vertices, sizeof(uint32_t));
    bitmap_init(&channel.activitiesReader, g.Vertices);
    bitmap_init(&channel.activitiesWriter, g.Vertices);
    bitmap_init(&channel.shardLevelActivitiesReader, g.Vertices);
    bitmap_init(&channel.shardLevelActivitiesWriter, g.Vertices);

    pthread_mutex_init(&channel.lock, NULL);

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
    grid_streamer_init(&streamer, &g, SourceOrient, 8);
    bitmap_t tmp;
    while (channel.activities > 0 && iteration < 100) {
        // printf("%7d: %d\n", iteration, channel.activities);
        iteration++;
        channel.activities = 0;
        grid_streamer_foreach(&streamer, scheduler, fg, &channel);

        // swap activitiesReader and activitiesWriter
        tmp = channel.activitiesReader;
        channel.activitiesReader = channel.activitiesWriter;
        channel.activitiesWriter = tmp;
        bitmap_clear_all(&channel.activitiesWriter);

        // swap shardLevelActivities
        tmp = channel.shardLevelActivitiesReader;
        channel.shardLevelActivitiesReader = channel.shardLevelActivitiesWriter;
        channel.shardLevelActivitiesWriter = tmp;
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
    pthread_mutex_destroy(&channel.lock);
    graph_destroy(&g);
    
    return 0;
}