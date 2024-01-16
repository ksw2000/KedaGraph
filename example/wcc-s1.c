#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "../core/bitmap.h"
#include "../core/graph.h"
#include "../core/time.h"
#include "../core/util.h"

const char* LiveJournal = "/home/inhpc/Documents/data/cgraph/LiveJournal_with_weight_p4/";
const char* Twitter2010 = "/home/inhpc/Documents/data/Twitter2010_cgraph_p48_3/";
const char* LiveJournalHDD = "/mnt/7AE2D5D5E2D595AB/data/LiveJournal_with_weight_cgraph_p4_test/";
const char* Twitter2010HDD = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010/Twitter2010/";

typedef struct {
    graph_t* graph;
    int activity;
    pthread_mutex_t lock;
    vector_t label;
    bitmap_t activitiesReader;
    bitmap_t activitiesWriter;
} WCCChannel;

extern inline bool scheduler(const offset_t* restrict off, void* restrict channel) {
    WCCChannel* restrict ch = channel;
    return bitmap_get(&ch->activitiesReader, off->crossAxis) != 0;
}

static inline void fe(const edge_t* restrict eList, int eLen, void* channel) {
    WCCChannel* restrict ch = channel;
    int activity = 0;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        const uint32_t labelU = vector_get_uint32(&ch->label, e.U);
        const uint32_t labelV = vector_get_uint32(&ch->label, e.V);
        if (labelU < labelV) {
            vector_atomic_set_uint32(&ch->label, e.V, labelU);
            activity++;
            bitmap_set(&ch->activitiesWriter, graph_get_partition_id(ch->graph, e.V));
        }
    }
    pthread_mutex_lock(&ch->lock);
    ch->activity = ch->activity + activity;
    pthread_mutex_unlock(&ch->lock);
}

extern inline void fg(const offset_t* off, const void* rawEdgeList, int rawEdgeListLen, const void* edgeWeightList, void* channel) {
    simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
};

int main() {
    const char* input = "/mnt/7AE2D5D5E2D595AB/data/cgraph/LiveJournal_p4_without_reindex2/";
    // const char* input = LiveJournal;
    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    // initialize
    double start = time_now();

    grid_streamer_t streamer;
    grid_streamer_init(&streamer, &g, DestinationOrient, 8);

    WCCChannel channel = {
        .graph = &g,
        .activity = g.Vertices,
    };
    pthread_mutex_init(&channel.lock, NULL);

    // label
    char* labelVectorFn = util_join_path(input, "label.simple8b2.cgraph");
    vector_init(&channel.label, labelVectorFn, true, g.Vertices, 4);

    for (int i = 0; i < g.Vertices; i++) {
        vector_set_uint32(&channel.label, i, i);
    }
    free(labelVectorFn);

    bitmap_init(&channel.activitiesReader, g.Partitions);
    bitmap_init(&channel.activitiesWriter, g.Partitions);

    bitmap_set_all(&channel.activitiesReader);

    int iteration = 0;
    while (channel.activity > 0) {
        iteration++;
        printf("%7d: %d\n", iteration, channel.activity);
        channel.activity = 0;
        grid_streamer_foreach(&streamer, scheduler, fg, &channel);

        // swap activitiesReader and activitiesWriter
        bitmap_t tmp = channel.activitiesReader;
        channel.activitiesReader = channel.activitiesWriter;
        channel.activitiesWriter = tmp;
        bitmap_clear_all(&channel.activitiesWriter);
    }
    double took = time_since(start);

    bitmap_t counter;
    bitmap_init(&counter, g.Vertices);

    for (int i = 0; i < g.Vertices; i++) {
        uint32_t j = vector_get_uint32(&channel.label, i);
        bitmap_set(&counter, j);
    }

    // LiveJournal  397380 (388749)
    // Twitter2010 6271207 (6030533)
    printf("bitmap counter wcc: %d took: %fs\n", bitmap_get_set_bits(&counter), took);

    grid_streamer_destroy(&streamer);
    pthread_mutex_destroy(&channel.lock);
    vector_destroy(&channel.label);
    bitmap_destroy(&channel.activitiesReader);
    bitmap_destroy(&channel.activitiesWriter);
    bitmap_destroy(&counter);
    graph_destroy(&g);
}