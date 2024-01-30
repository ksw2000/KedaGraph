#include <pthread.h>
#include <stdio.h>

#include "../core/bitmap.h"
#include "../core/graph.h"
#include "../core/stack.h"
#include "../core/time.h"
#include "../core/util.h"
#include "../core/vector.h"

const char* LiveJournal = "/home/inhpc/Documents/data/cgraph/LiveJournal_p8/";
const char* Twitter2010 = "/home/inhpc/Documents/data/cgraph/Twitter2010_p48/";
const char* LiveJournalHDD = "/mnt/7AE2D5D5E2D595AB/data/cgraph/LiveJournal_p4/";
const char* Twitter2010HDD = "/mnt/7AE2D5D5E2D595AB/data/cgraph/Twitter2010_p48/";
const char* Twitter2010HDDWithoutReindex32 = "/mnt/7AE2D5D5E2D595AB/data/cgraph/twitter2010_p32_without_reindex/";

typedef struct {
    graph_t* graph;
    int activity;
    vector_t label;
    vector_t* degree;
    stack_t* restrict offsets;
    bitmap_t activitiesReader;
    bitmap_t activitiesWriter;
    pthread_mutex_t lock;
} WCCChannel;

extern inline int getVertexIDInWhichOffset(const stack_t* restrict s, uint32_t v) {
    for (int i = 1; i < s->len; i++) {
        OffsetV* off = stack_read(s, i);
        if (off->startVertexID > v) {
            return i - 1;
        }
    }
    return s->len - 1;
}

extern inline bool scheduler(const OffsetV* restrict off, void* restrict channel) {
    WCCChannel* restrict ch = channel;
    return bitmap_get(&ch->activitiesReader, off->offsetID) > 0;
}

extern inline void fv(uint32_t vertex, const uint32_t* vertexList, int inEdgesLen, int outEdgesLen, const void* edgeWeight, void* channel) {
    WCCChannel* restrict ch = channel;
    // process inEdges
    uint32_t labelVertex = vector_get_uint32(&ch->label, vertex);
    uint32_t minLabelU = labelVertex;
    for (uint32_t i = 0; i < inEdgesLen; i++) {
        uint32_t u = vertexList[i];
        uint32_t labelU = vector_get_uint32(&ch->label, u);
        if (labelU < minLabelU) {
            minLabelU = labelU;
        }
    }
    if (labelVertex != minLabelU) {
        vector_atomic_set_uint32(&ch->label, vertex, minLabelU);
        labelVertex = minLabelU;
    }

    vertexList += inEdgesLen;

    // process outEdges
    int activity = 0;
    for (uint32_t i = 0; i < outEdgesLen; i++) {
        uint32_t v = vertexList[i];
        uint32_t labelV = vector_get_uint32(&ch->label, v);
        if (labelVertex < labelV) {
            vector_atomic_set_uint32(&ch->label, v, labelVertex);
            activity++;
            // convert v to offsetID
            int id = getVertexIDInWhichOffset(ch->offsets, v);
            bitmap_set(&ch->activitiesWriter, id);
        }
    }
    pthread_mutex_lock(&ch->lock);
    ch->activity = ch->activity + activity;
    pthread_mutex_unlock(&ch->lock);
}

int main() {
    const char* input = Twitter2010HDDWithoutReindex32;

    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    vector_t inDegree, outDegree;
    graph_get_indegree(&g, &inDegree);
    graph_get_outdegree(&g, &outDegree);

    vertex_streamer_t streamer;
    vertex_streamer_init(&streamer, &g, &inDegree, &outDegree, 8);

    int iteration = 0;
    WCCChannel channel = {
        .graph = &g,
        .activity = g.Vertices,
        .offsets = &streamer.offsets,
    };

    vector_init(&channel.label, "", true, g.Vertices, 4);

    vector_t nto;
    graph_get_new_vertex_id_to_old_vertex_id(&g, &nto);
    for (int i = 0; i < g.Vertices; i++) {
        vector_set_uint32(&channel.label, i, vector_get_uint32(&nto, i));
    }
    vector_destroy(&nto);

    bitmap_init(&channel.activitiesReader, streamer.offsets.len);
    bitmap_init(&channel.activitiesWriter, streamer.offsets.len);
    bitmap_set_all(&channel.activitiesReader);

    pthread_mutex_init(&channel.lock, NULL);

    double start = time_now();
    while (channel.activity > 0) {
        printf("%7d: %d\n", iteration, channel.activity);
        channel.activity = 0;
        vertex_streamer_foreach(&streamer, scheduler, fv, &channel);

        // swap activitiesReader and activitiesWriter
        bitmap_t tmp = channel.activitiesReader;
        channel.activitiesReader = channel.activitiesWriter;
        channel.activitiesWriter = tmp;
        iteration++;
    }
    double took = time_since(start);

    bitmap_t counter;
    bitmap_init(&counter, g.Vertices);
    for (int i = 0; i < g.Vertices; i++) {
        uint32_t j = vector_get_uint32(&channel.label, i);
        bitmap_set(&counter, j);
    }
    vector_destroy(&channel.label);
    vector_destroy(&inDegree);
    vector_destroy(&outDegree);

    // LiveJournal  397380   / 388749   (after remap)
    // Twitter2010 6271207   / 6030533  (after remap)

    printf("bitmap counter wcc: %d took: %fs\n", bitmap_get_set_bits(&counter), took);

    vertex_streamer_destroy(&streamer);
    bitmap_destroy(&channel.activitiesReader);
    bitmap_destroy(&channel.activitiesWriter);
    bitmap_destroy(&counter);
    pthread_mutex_destroy(&channel.lock);
    graph_destroy(&g);
    return 0;
}