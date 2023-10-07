#include <dirent.h>  // opendir()
#include <fcntl.h>   // open()
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>  // stat() mkdir()
#include <sys/types.h>
#include <unistd.h>  // read() write() pread()

#include "../vector/vector.h"

typedef struct {
    int fd;
    char* buffer;
    Vector* inDegree;
    Vector* outDegree;
    pthread_mutex_t* readLock;
    // [4 bytes src of edge] + [4 bytes dest of edge] + [n bytes weight of edge]
    size_t sizeOfLine;
    unsigned long long readBytes;
} CountDegreeChannel;

void* countDegreeRoutine(void* args) {
    CountDegreeChannel* channel = (CountDegreeChannel*)args;

    char* buffer = channel->buffer;

    // pthread_mutex_lock(channel->readLock);
    int n = read(channel->fd, buffer, config.IOSIZE);
    // pthread_mutex_unlock(channel->readLock);

    int line = channel->sizeOfLine;
    while (n > 0) {
        channel->readBytes += n;

        for (int i = 0; i < n; i += line) {
            uint32_t u = *(uint32_t*)(buffer + i);
            uint32_t v = *(uint32_t*)(buffer + i + 4);
            vector_AtomicAddUint32(channel->outDegree, u, 1);
            vector_AtomicAddUint32(channel->inDegree, v, 1);
        }

        // pthread_mutex_lock(channel->readLock);
        n = read(channel->fd, buffer, config.IOSIZE);
        // pthread_mutex_unlock(channel->readLock);
    }
}

struct element {
    uint32_t label;
    float weight;
};

int less(const void* a, const void* b) {
    float wa = ((struct element*)a)->weight;
    float wb = ((struct element*)b)->weight;
    return wa > wb ? 1 : -1;
}

uint32_t* renumber(const char* input, const char* output, uint32_t vertices, int threads, size_t edgeWeightUnit) {
    int fd = open(input, O_RDONLY, 0444);
    if (fd == -1) perror("open");

    pthread_mutex_t* readLock = malloc(sizeof(pthread_mutex_t));
    pthread_mutex_init(readLock, NULL);

    // STEP1: count inDegree and outDegree for each vertex
    Vector* inDegree = NewVector("", true, vertices, sizeof(uint32_t));
    Vector* outDegree = NewVector("", true, vertices, sizeof(uint32_t));
    vector_Open(inDegree);
    vector_Open(outDegree);

    char* bufferPool = calloc(sizeof(char), threads * config.IOSIZE);
    assert(bufferPool);

    // 4bytes u + 4 bytes v + n bytes weight
    // config.IOSIZE % (4 + 4 + n) == 0

    size_t sizeOfLine = 8 + edgeWeightUnit;
    assert(config.IOSIZE % sizeOfLine == 0);

    pthread_t* threadList = calloc(sizeof(pthread_t), threads);
    CountDegreeChannel* channelList = calloc(sizeof(CountDegreeChannel), threads);
    for (int i = 0; i < threads; i++) {
        CountDegreeChannel* channel = channelList + i;
        channel->fd = fd;
        channel->buffer = bufferPool + config.IOSIZE * i;
        channel->inDegree = inDegree;
        channel->outDegree = outDegree;
        channel->readLock = readLock;
        channel->sizeOfLine = 8 + edgeWeightUnit;
        pthread_create(threadList + i, NULL, countDegreeRoutine, channel);
    }

    for (int i = 0; i < threads; i++) {
        pthread_join(threadList[i], NULL);
    }

    unsigned long long processed = 0;
    for (int i = 0; i < threads; i++) {
        printf("thread %d processed %llu bytes\n", i, channelList[i].readBytes);
        processed += channelList[i].readBytes;
    }

    printf("---- %lld ----\n", processed);

    // STEP2: sorting
    // inDegree/outDegree in increasing order

    struct element* map = calloc(vertices, sizeof(struct element));
    assert(map);

    for (uint32_t i = 0; i < vertices; i++) {
        map[i].label = i;
        map[i].weight = (float)(vector_GetUint32(inDegree, i)) / ((float)(vector_GetUint32(outDegree, i)) + 1e-30);
    }
    vector_Close(outDegree);
    vector_Close(inDegree);

    qsort(map, vertices, sizeof(struct element), less);

    uint32_t* inverted = calloc(vertices, sizeof(uint32_t));
    assert(inverted);

    for (uint32_t i = 0; i < vertices; i++) {
        inverted[map[i].label] = i;
    }

    // oton
    char* oToN = calloc(sizeof(char), strlen(output) + 64);
    sprintf(oToN, "%soton", output);

    FILE* oToNFile = fopen(oToN, "wb");
    assert(oToNFile);

    fwrite(inverted, sizeof(uint32_t), vertices, oToNFile);
    fclose(oToNFile);

    close(fd);
    free(map);
    return inverted;
}

void generateGrid(const char* input, const char* output, uint32_t vertices, uint32_t partitions, int threads, size_t edgeWeightUnit) {
    uint32_t* oldToNew = renumber(input, output, vertices, 8, 0);
    // create block
    // TODO
}

int main() {
    // char* input = "/home/inhpc/Documents/data/twitter2010_fmt.txt";
    // uint32_t vertices = 41652230;
    // uint32_t partitions = 32;
    // size_t edgeWeightUnit = 0;

    char* input = "/home/inhpc/Documents/data/LiveJournal_fmt.txt";
    char* output = "/home/inhpc/Documents/data/LiveJournal2/";

    // create output directory
    struct stat info;
    if (!stat(output, &info)) {
        if (info.st_mode & S_IFDIR) {
            printf("output directory:%s \nAlready Existed\n", output);
        } else {
            printf("output is not a directory:%s \n", output);
        }
    } else {
        mkdir(output, 0700);
    }

    uint32_t vertices = 4847571;
    uint32_t partitions = 4;
    size_t edgeWeightUnit = 0;

    generateGrid(input, output, vertices, partitions, 8, 0);
    return 0;
}