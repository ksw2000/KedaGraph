#include <stdio.h>

#include "../core/bitmap.h"
#include "../core/graph.h"
#include "../core/time.h"
#include "../core/vector.h"

typedef struct {
    graph_t* graph;
    vector_t label;
    vector_t* degree;
    bitmap_t activitiesReader;
    bitmap_t activitiesWriter;
} WCCChannel;

extern inline bool scheduler(const OffsetV* restrict off, void* restrict channel) {
    WCCChannel* restrict ch = channel;
    for (uint32_t v = off->startVertexID; v <= off->endVertexID; v++) {
        if (bitmap_get(&ch->activitiesReader, v) > 0) {
            return true;
        }
    }
    return false;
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
    for (uint32_t i = 0; i < outEdgesLen; i++) {
        uint32_t v = vertexList[i];
        uint32_t labelV = vector_get_uint32(&ch->label, v);
        if (labelVertex < labelV) {
            vector_atomic_set_uint32(&ch->label, v, labelVertex);
            bitmap_atomic_set(&ch->activitiesWriter, v);
        }
    }
}

int main(int argc, char** argv) {
    if (argc != 3) {
        printf("%s [graph] [threads]\n", argv[0]);
        return 0;
    }
    char* input = argv[1];
    int threads = atoi(argv[2]);

    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    vector_t inDegree, outDegree;
    graph_get_indegree(&g, &inDegree);
    graph_get_outdegree(&g, &outDegree);

    vertex_streamer_t streamer;
    vertex_streamer_init(&streamer, &g, &inDegree, &outDegree, threads);

    int iteration = 0;
    WCCChannel channel = {
        .graph = &g,
    };

    vector_init(&channel.label, "", true, g.Vertices, 4);

    vector_t nto;
    graph_get_new_vertex_id_to_old_vertex_id(&g, &nto);
    for (int i = 0; i < g.Vertices; i++) {
        vector_set_uint32(&channel.label, i, vector_get_uint32(&nto, i));
    }
    vector_destroy(&nto);

    bitmap_init(&channel.activitiesReader, g.Vertices);
    bitmap_init(&channel.activitiesWriter, g.Vertices);
    bitmap_set_all(&channel.activitiesReader);

    double start = time_now();
    while (bitmap_get_set_bits(&channel.activitiesReader) > 0) {
        printf("%7d: %d\n", iteration, bitmap_get_set_bits(&channel.activitiesReader));
        vertex_streamer_foreach(&streamer, scheduler, fv, &channel);
        bitmap_swap(&channel.activitiesReader, &channel.activitiesWriter);
        bitmap_clear_all(&channel.activitiesWriter);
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

    printf("bitmap counter wcc: %d took: %fs\n", bitmap_get_set_bits(&counter), took);

    vertex_streamer_destroy(&streamer);
    bitmap_destroy(&channel.activitiesReader);
    bitmap_destroy(&channel.activitiesWriter);
    bitmap_destroy(&counter);
    graph_destroy(&g);
    return 0;
}