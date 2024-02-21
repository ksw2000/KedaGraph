#include <assert.h>
#include <pthread.h>
#include <stdio.h>

#include "../core/bitmap.h"
#include "../core/graph.h"
#include "../core/stack.h"
#include "../core/time.h"
#include "../core/util.h"
#include "../core/vector.h"

typedef struct hash_el {
    int key;
    int val;
    struct hash_el* next;
} hash_el;

typedef struct hash_t {
    hash_el** bucket;
    int cap;
} hash_t;

inline void hash_init(hash_t* h) {
    h->bucket = calloc(64, sizeof(hash_el*));
    h->cap = 64;
}

inline hash_el* hash_get(hash_t* h, int key) {
    unsigned code = key & (h->cap-1);
    for (hash_el* cur = h->bucket[code]; cur; cur = cur->next) {
        if (cur->key == key) {
            return cur;
        }
    }
    return NULL;
}

inline void hash_set(hash_t* h, int key, int val) {
    hash_el* el = hash_get(h, key);
    if (el) {
        el->val = val;
    } else {
        unsigned code = key & (h->cap-1);
        hash_el* e = calloc(1, sizeof(hash_el));
        e->key = key;
        e->val = val;
        e->next = h->bucket[code];
        h->bucket[code] = e;
    }
}

void hash_destroy(hash_t* h) {
    for (int i = 0; i < h->cap; i++) {
        for (hash_el* cur = h->bucket[i]; cur;) {
            hash_el* next = cur->next;
            free(cur);
            cur = next;
        }
    }
    free(h->bucket);
}

typedef struct channel {
    graph_t* graph;
    vector_t label;
    bitmap_t readActivity;
    bitmap_t writeActivity;
} Channel;

extern inline bool scheduler(const OffsetV* restrict off, void* restrict channel) {
    Channel* restrict ch = channel;
    for (uint32_t i = off->startVertexID; i <= off->endVertexID; i++) {
        if (bitmap_get(&ch->readActivity, i)) {
            return true;
        }
    }
    return false;
}

extern inline void fv(uint32_t vertex, const uint32_t* vertexList, int inEdgesLen, int outEdgesLen, const void* edgeWeight, void* channel) {
    Channel* restrict ch = channel;

    if (bitmap_get(&ch->readActivity, vertex) == 0) return;

    hash_t map;
    hash_init(&map);

    int numOfEdges = inEdgesLen + outEdgesLen;

    int maxLabel = 0;
    int maxCount = 0;
    if (numOfEdges == 0) return;
    for (uint32_t i = 0; i < numOfEdges; i++) {
        uint32_t neighbor = vertexList[i];
        // get the label of neighbor
        uint32_t nbLabel = vector_get_uint32(&ch->label, neighbor);
        hash_el* existing = hash_get(&map, nbLabel);
        int newCount = 0;
        if (!existing) {
            hash_set(&map, nbLabel, 1);
            newCount = 1;
        } else {
            existing->val++;
            newCount = existing->val;
        }

        if (newCount > maxCount || (maxCount == newCount && nbLabel > maxLabel)) {
            maxCount = newCount;
            maxLabel = nbLabel;
        }
    }

    hash_destroy(&map);

    // write newLabel to neighbors
    if (maxLabel != vector_get_uint32(&ch->label, vertex)) {
        vector_atomic_set_uint32(&ch->label, vertex, maxLabel);
        for (uint32_t i = 0; i < numOfEdges; i++) {
            uint32_t neighbor = vertexList[i];
            bitmap_atomic_set(&ch->writeActivity, neighbor);
        }
    }
}

struct vertexWithLabel {
    uint32_t label;
    uint32_t count;
};

int decreasingInts(const void* a, const void* b) {
    const struct vertexWithLabel* s = a;
    const struct vertexWithLabel* t = b;
    return t->count - s->count;
}

int main(int argc, char** argv) {
    if (argc != 2) {
        printf("%s [path_of_graph]\n", argv[0]);
        return 0;
    }

    char* input = argv[1];

    graph_t g;
    graph_init(&g, input, Compress_Simple8b2);

    vector_t inDegree, outDegree;
    graph_get_indegree(&g, &inDegree);
    graph_get_outdegree(&g, &outDegree);

    vertex_streamer_t streamer;
    vertex_streamer_init(&streamer, &g, &inDegree, &outDegree, 1);

    Channel ch = {
        .graph = &g,
    };

    vector_init(&ch.label, "", true, g.Vertices, sizeof(uint32_t));
    bitmap_init(&ch.readActivity, g.Vertices);
    bitmap_init(&ch.writeActivity, g.Vertices);

    // initialize activity bitmap
    bitmap_set_all(&ch.readActivity);
    // initialize label
    for (uint32_t i = 0; i < g.Vertices; i++) {
        vector_set_uint32(&ch.label, i, i);
    }

    double start = time_now();
    for (int iteration = 0; bitmap_get_set_bits(&ch.readActivity) > 0; iteration++) {
        printf("%7d: %d\n", iteration, bitmap_get_set_bits(&ch.readActivity));

        vertex_streamer_foreach(&streamer, scheduler, fv, &ch);

        // for (int i = 0; i < streamer.offsets.len; i++) {
        //     offset_t* off = stack_read(&streamer.offsets, i);
        //     off->priority = rand();
        // }
        // vertex_streamer_sort_offsets_by_priority(&streamer);

        bitmap_swap(&ch.writeActivity, &ch.readActivity);
        bitmap_clear_all(&ch.writeActivity);
    }
    printf("It took: %.5fs\n", time_since(start));

    struct vertexWithLabel* labelCount = calloc(g.Vertices, sizeof(struct vertexWithLabel));
    for (int i = 0; i < g.Vertices; i++) {
        uint32_t label = vector_get_uint32(&ch.label, i);
        labelCount[label].count++;
        labelCount[i].label = i;
    }
    int labels = 0;
    for (int i = 0; i < g.Vertices; i++) {
        if (labelCount[i].count != 0) {
            labels++;
        }
    }
    printf("number of different label: %d\n", labels);

    qsort(labelCount, g.Vertices, sizeof(struct vertexWithLabel), decreasingInts);
    for (int i = 0; i < 10; i++) {
        printf("label: %d count: %d\n", labelCount[i].label, labelCount[i].count);
    }

    vector_destroy(&ch.label);
    bitmap_destroy(&ch.readActivity);
    bitmap_destroy(&ch.writeActivity);
    vector_destroy(&inDegree);
    vector_destroy(&outDegree);
    vertex_streamer_destroy(&streamer);
    graph_destroy(&g);

    return 0;
}

/**
cgraph

number of different label: 96325
label: 4162205 count: 4055112
label: 10142 count: 493379
label: 4845737 count: 4108
label: 2696115 count: 3016
label: 9276 count: 929
label: 4835034 count: 844
label: 2622150 count: 624
label: 1651488 count: 597
label: 2689484 count: 425
label: 4819316 count: 406

graph-chi

Total number of different labels (components/communities): 64222
List of labels was written to file: /home/inhpc/Documents/data/graphchi/LiveJournal/LiveJournal.components
1. label: 4162205, size: 4064724
2. label: 10142, size: 502412
3. label: 4845737, size: 16683
4. label: 2696115, size: 3028
5. label: 9276, size: 933
6. label: 4835034, size: 807
7. label: 2622150, size: 673
8. label: 1651488, size: 597
9. label: 2689484, size: 427
10. label: 4819316, size: 407
11. label: 4297732, size: 380
12. label: 2618942, size: 367
13. label: 2790862, size: 366
14. label: 3208570, size: 356
15. label: 3520389, size: 325
16. label: 18792, size: 315
17. label: 4210525, size: 288
18. label: 3035301, size: 281
19. label: 3541589, size: 273
20. label: 3829186, size: 268

    ./bin/example_apps/communitydetection file /home/inhpc/Documents/data/graphchi/LiveJournal/LiveJournal
*/