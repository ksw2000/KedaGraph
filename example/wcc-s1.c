#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "../core/bitmap.h"
#include "../core/graph.h"
#include "../core/time.h"
#include "../core/util.h"

typedef struct {
    graph_t* graph;
    vector_t label;
    bitmap_t activitiesReader;
    bitmap_t activitiesWriter;
} WCCChannel;

extern inline bool scheduler(const offset_t* restrict off, void* restrict channel) {
    WCCChannel* restrict ch = channel;
    return bitmap_get(&ch->activitiesReader, off->crossAxis) != 0;
}

static inline int fe(const edge_t* restrict eList, int eLen, void* channel) {
    WCCChannel* restrict ch = channel;
    int activity = 0;
    for (int i = 0; i < eLen; i++) {
        const edge_t e = eList[i];
        const uint32_t labelU = vector_get_uint32(&ch->label, e.U);
        const uint32_t labelV = vector_get_uint32(&ch->label, e.V);
        if (labelU < labelV) {
            vector_atomic_set_uint32(&ch->label, e.V, labelU);
            activity++;
        }
    }
    return activity;
}

extern inline int fg(const offset_t* off, const void* rawEdgeList, int rawEdgeListLen, const void* edgeWeightList, void* channel) {
    int activity = simple8bDecodeEdgeStream((uint64_t*)rawEdgeList, rawEdgeListLen >> 3, fe, channel);
    if (activity > 0) {
        WCCChannel* restrict ch = channel;
        bitmap_atomic_set(&ch->activitiesWriter, off->mainAxis);
    }
    return activity;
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

    // initialize
    double start = time_now();

    grid_streamer_t streamer;
    grid_streamer_init(&streamer, &g, DestinationOrient, threads);

    WCCChannel channel = {
        .graph = &g,
    };

    // label
    char* labelVectorFn = util_join_path(input, "label.vector4");
    vector_init(&channel.label, labelVectorFn, true, g.Vertices, 4);
    free(labelVectorFn);

    for (int i = 0; i < g.Vertices; i++) {
        vector_set_uint32(&channel.label, i, i);
    }

    bitmap_init(&channel.activitiesReader, g.Partitions);
    bitmap_init(&channel.activitiesWriter, g.Partitions);

    bitmap_set_all(&channel.activitiesReader);

    int iteration = 0;
    while (bitmap_get_set_bits(&channel.activitiesReader) > 0) {
        iteration++;
        // printf("%7d: %d\n", iteration, bitmap_get_set_bits(&channel.activitiesReader));
        grid_streamer_foreach(&streamer, scheduler, fg, &channel);

        // swap activitiesReader and activitiesWriter
        bitmap_swap(&channel.activitiesReader, &channel.activitiesWriter);
        bitmap_clear_all(&channel.activitiesWriter);
    }
    double took = time_since(start);

    bitmap_t counter;
    bitmap_init(&counter, g.Vertices);

    for (int i = 0; i < g.Vertices; i++) {
        uint32_t j = vector_get_uint32(&channel.label, i);
        bitmap_set(&counter, j);
    }

    printf("bitmap counter wcc: %d took: %fs\n", bitmap_get_set_bits(&counter), took);

    grid_streamer_destroy(&streamer);
    vector_destroy(&channel.label);
    bitmap_destroy(&channel.activitiesReader);
    bitmap_destroy(&channel.activitiesWriter);
    bitmap_destroy(&counter);
    graph_destroy(&g);
}