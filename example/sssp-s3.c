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
    graph_t g;
    int activities;
    vector_t depth;
    bitmap_t activitiesReader;
    bitmap_t activitiesWriter;
    pthread_mutex_t lock;
} Channel;

extern inline bool scheduler(const OffsetV* restrict off, void* restrict channel) {
    Channel* ch = channel;
    for (uint32_t i = off->startVertexID; i <= off->endVertexID; i++) {
        if (bitmap_get(&ch->activitiesReader, i)) {
            return true;
        }
    }
    return false;
}

void fv(uint32_t vertex, const uint32_t* vertexList, int inEdgesLen, int outEdgesLen, const void* edgeWeightList, void* channel) {
    Channel* ch = channel;
    const float* weight = edgeWeightList;

    float depthV = vector_get_float(&ch->depth, vertex);
    bool updated = false;
    for (int i = 0; i < inEdgesLen; i++) {
        uint32_t u = vertexList[i];
        float n = vector_get_float(&ch->depth, u) + weight[i];
        if (n < depthV) {
            depthV = n;
            updated = true;
        }
    }

    vector_atomic_set_float(&ch->depth, vertex, depthV);

    vertexList += inEdgesLen;
    weight += inEdgesLen;

    int activities = 0;
    if (updated || bitmap_get(&ch->activitiesReader, vertex)) {
        for (int i = 0; i < outEdgesLen; i++) {
            uint32_t v = vertexList[i];
            float r = vector_get_float(&ch->depth, v);
            float n = depthV + weight[i];
            if (n < r) {
                vector_atomic_set_float(&ch->depth, v, n);
                pthread_mutex_lock(&ch->lock);
                bitmap_set(&ch->activitiesWriter, v);
                pthread_mutex_unlock(&ch->lock);
                activities++;
            }
        }
    }
    pthread_mutex_lock(&ch->lock);
    ch->activities += activities;
    pthread_mutex_unlock(&ch->lock);
}

int main() {
    // const uint32_t startVertexID = 3993492;
    // const char* input = LiveJournal;

    const uint32_t startVertexID = 0;
    const char* input = LiveJournalWithoutReIndexHDD;

    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    vector_t oton;
    vector_init(&oton, "", true, g.Vertices, 4);
    char* otonFn = util_join_path(input, "otn.vector4");
    vector_mmap_file_to_mem(&oton, otonFn);
    free(otonFn);

    Channel channel = {
        .g = g,
        .activities = 1,
    };

    vector_init(&channel.depth, "depth.vector4", true, g.Vertices, sizeof(uint32_t));
    bitmap_init(&channel.activitiesReader, g.Vertices);
    bitmap_init(&channel.activitiesWriter, g.Vertices);
    pthread_mutex_init(&channel.lock, NULL);

    for (uint32_t i = 0; i < g.Vertices; i++) {
        vector_set_float(&channel.depth, i, MAX_DEPTH);
    }
    vector_set_float(&channel.depth, startVertexID, .0);

    bitmap_set(&channel.activitiesReader, startVertexID);

    // initialize
    double start = time_now();
    int iteration = 0;

    vector_t inDegree, outDegree;
    graph_get_indegree(&g, &inDegree);
    graph_get_outdegree(&g, &outDegree);

    vertex_streamer_t streamer;
    vertex_streamer_init(&streamer, &g, &inDegree, &outDegree, 8);

    while (channel.activities > 0 && iteration < 100) {
        // printf("%7d: %d\n", iteration, channel.activities);
        iteration++;
        channel.activities = 0;
        vertex_streamer_foreach(&streamer, scheduler, fv, &channel);

        // swap activitiesReader and activitiesWriter
        bitmap_t tmp = channel.activitiesReader;
        channel.activitiesReader = channel.activitiesWriter;
        channel.activitiesWriter = tmp;
        bitmap_clear_all(&channel.activitiesWriter);
    }
    double took = time_since(start);

    int discovered = 0;
    for (uint32_t i = 0; i < g.Vertices; i++) {
        if (vector_get_float(&channel.depth, i) < MAX_DEPTH) {
            discovered++;
        }
    }
    printf("discovered %d vertices from %d in %.2f seconds.\n", discovered, startVertexID, took);

    for (uint32_t i = 0; i < 100; i++) {
        uint32_t j = vector_get_uint32(&oton, i);
        // printf("%d %f\n", i, vector_get_float(channel.depth, j));
    }

    vector_destroy(&inDegree);
    vector_destroy(&outDegree);
    vector_destroy(&channel.depth);
    bitmap_destroy(&channel.activitiesReader);
    bitmap_destroy(&channel.activitiesWriter);
    vertex_streamer_destroy(&streamer);
    pthread_mutex_destroy(&channel.lock);
    graph_destroy(&g);
    return 0;
}