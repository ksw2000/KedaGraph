#include <dirent.h>  // opendir()
#include <fcntl.h>   // open()
#include <malloc.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>  // stat() mkdir()
#include <sys/types.h>
#include <unistd.h>  // read() write() pread()

#include "../core/config.h"
#include "../core/util.h"
#include "../core/vector.h"
#include "preprocess_simple8b2.h"

typedef struct {
    int fd;
    void* buffer;
    vector_t* inDegree;
    vector_t* outDegree;
    pthread_mutex_t* readLock;
    // [4 bytes src of edge] + [4 bytes dest of edge] + [n bytes weight of edge]
    size_t edgeSize;
    uint64_t readBytes;
} CountDegreeChannel;

void* countDegreeRoutine(void* args) {
    CountDegreeChannel* channel = args;

    void* buffer = channel->buffer;

    pthread_mutex_lock(channel->readLock);
    int n = read(channel->fd, buffer, config.IOSIZE);
    pthread_mutex_unlock(channel->readLock);

    int edgeSize = channel->edgeSize;
    while (n > 0) {
        channel->readBytes += n;

        for (int i = 0; i < n; i += edgeSize) {
            uint32_t u = *(uint32_t*)(buffer + i);
            uint32_t v = *(uint32_t*)(buffer + i + 4);
            vector_atomic_add_uint32(channel->outDegree, u, 1);
            vector_atomic_add_uint32(channel->inDegree, v, 1);
        }

        pthread_mutex_lock(channel->readLock);
        n = read(channel->fd, buffer, config.IOSIZE);
        pthread_mutex_unlock(channel->readLock);
    }

    return NULL;
}

struct labelWeight {
    uint32_t label;
    uint32_t inDegree;
    uint32_t outDegree;
};

int sortingInOutDegreeRatioInIncreasingOrder(const void* a, const void* b) {
    const struct labelWeight* labelA = (const struct labelWeight*)a;
    const struct labelWeight* labelB = (const struct labelWeight*)b;
    return (labelA->inDegree / ((float)(labelA->outDegree) + 1e-10)) > (labelB->inDegree / ((float)(labelB->outDegree) + 1e-10)) ? 1 : -1;
}

// when dryRun is set, the renum
static inline uint32_t* renumber(const char* input, const char* output, uint32_t vertices, int threads, size_t sizeOfEdgeWeight, bool dryRun) {
    int fd = open(input, O_RDONLY, 0444);
    if (fd == -1) {
        perror("open");
        assert(false);
    }

    pthread_mutex_t readLock;
    pthread_mutex_init(&readLock, NULL);

    // STEP1: count inDegree and outDegree for each vertex
    char* inDegreeVectorFn = util_join_path(output, "in-degree.vector4");
    char* outDegreeVectorFn = util_join_path(output, "out-degree.vector4");

    vector_t inDegree;
    vector_init(&inDegree, inDegreeVectorFn, true, vertices, sizeof(uint32_t));
    vector_t outDegree;
    vector_init(&outDegree, outDegreeVectorFn, true, vertices, sizeof(uint32_t));

    free(inDegreeVectorFn);
    free(outDegreeVectorFn);

    void* bufferPool = calloc(threads * config.IOSIZE, 1);
    assert(bufferPool);

    // 4bytes u + 4 bytes v + n bytes weight
    // config.IOSIZE % (4 + 4 + n) == 0

    size_t edgeSize = 8 + sizeOfEdgeWeight;
    assert(config.IOSIZE % edgeSize == 0);

    pthread_t* threadList = calloc(threads, sizeof(pthread_t));
    assert(threadList);
    CountDegreeChannel* channelList = calloc(threads, sizeof(CountDegreeChannel));
    assert(channelList);

    for (int i = 0; i < threads; i++) {
        CountDegreeChannel* channel = channelList + i;
        channel->fd = fd;
        channel->buffer = bufferPool + config.IOSIZE * i;
        channel->inDegree = &inDegree;
        channel->outDegree = &outDegree;
        channel->readLock = &readLock;
        channel->edgeSize = edgeSize;
        pthread_create(threadList + i, NULL, countDegreeRoutine, channel);
    }

    for (int i = 0; i < threads; i++) {
        pthread_join(threadList[i], NULL);
    }
    free(threadList);

    uint64_t processed = 0;
    for (int i = 0; i < threads; i++) {
        printf("thread %d processed %lu bytes\n", i, channelList[i].readBytes);
        processed += channelList[i].readBytes;
    }
    free(channelList);

    printf("read %lu bytes\n", processed);

    // STEP2: sorting
    // inDegree/outDegree in increasing order
    struct labelWeight* labelWithDegree = calloc(vertices, sizeof(struct labelWeight));
    assert(labelWithDegree);

    for (uint32_t i = 0; i < vertices; i++) {
        labelWithDegree[i].label = i;
        labelWithDegree[i].inDegree = vector_get_uint32(&inDegree, i);
        labelWithDegree[i].outDegree = vector_get_uint32(&outDegree, i);
    }

    if (!dryRun) {
        qsort(labelWithDegree, vertices, sizeof(struct labelWeight), sortingInOutDegreeRatioInIncreasingOrder);
    }

    // map outDegree & inDegree
    for (uint32_t i = 0; i < vertices; i++) {
        vector_set_uint32(&outDegree, i, labelWithDegree[i].outDegree);
        vector_set_uint32(&inDegree, i, labelWithDegree[i].inDegree);
    }

    vector_in_mem_to_mmap(&outDegree);
    vector_in_mem_to_mmap(&inDegree);

    vector_destroy(&outDegree);
    vector_destroy(&inDegree);

    uint32_t* mapper = calloc(vertices, sizeof(uint32_t));
    assert(mapper);

    uint32_t* newIDToOldIdMapper = mapper;

    // newVertexIDToOldMapper
    for (uint32_t i = 0; i < vertices; i++) {
        newIDToOldIdMapper[i] = labelWithDegree[i].label;
    }

    char* newVertexIDToOldVertexIDFilename = util_join_path(output, "nto.vector4");
    FILE* newVertexIDToOldVertexIDFile = fopen(newVertexIDToOldVertexIDFilename, "wb");
    assert(newVertexIDToOldVertexIDFile);
    free(newVertexIDToOldVertexIDFilename);

    fwrite(newIDToOldIdMapper, sizeof(uint32_t), vertices, newVertexIDToOldVertexIDFile);
    fclose(newVertexIDToOldVertexIDFile);

    uint32_t* oldIDToNewIDMapper = mapper;
    for (uint32_t i = 0; i < vertices; i++) {
        oldIDToNewIDMapper[labelWithDegree[i].label] = i;
    }

    // oldVertexIDToNewIDMapper
    char* oldVertexIDToNewVertexIDFilename = util_join_path(output, "otn.vector4");
    FILE* oldVertexIDToNewVertexIDFile = fopen(oldVertexIDToNewVertexIDFilename, "wb");
    assert(oldVertexIDToNewVertexIDFile);
    free(oldVertexIDToNewVertexIDFilename);

    fwrite(oldIDToNewIDMapper, sizeof(uint32_t), vertices, oldVertexIDToNewVertexIDFile);
    fclose(oldVertexIDToNewVertexIDFile);

    close(fd);
    free(labelWithDegree);
    free(bufferPool);
    return oldIDToNewIDMapper;
}

typedef struct {
    void* buffer;
    uint64_t len;
    uint64_t cap;
    pthread_mutex_t lock;
    int fd;
} Writer;

typedef struct {
    uint32_t vertices;
    uint32_t partitions;
    int readFD;
    uint32_t* oldIDToNewIDMapper;
    Writer** writer;
    pthread_mutex_t* readLock;
    void* readBuffer;
    size_t edgeSize;
    uint64_t writtenBytes;
} GenerateGridRoutineChannel;

void* generateGridRoutine(void* args) {
    GenerateGridRoutineChannel* channel = (GenerateGridRoutineChannel*)args;

    void* readBuffer = channel->readBuffer;  // cap: config.IOSIZE
    const uint32_t* restrict mapper = channel->oldIDToNewIDMapper;
    const uint32_t vertices = channel->vertices;
    const uint32_t partitions = channel->partitions;
    const int edgeSize = channel->edgeSize;
    void* lineBuffer = malloc(edgeSize);
    assert(lineBuffer);

    pthread_mutex_lock(channel->readLock);
    int n = read(channel->readFD, readBuffer, config.IOSIZE);
    pthread_mutex_unlock(channel->readLock);
    while (n > 0) {
        for (int i = 0; i < n; i += edgeSize) {
            const uint32_t u = mapper[*(uint32_t*)(readBuffer + i)];
            const uint32_t v = mapper[*(uint32_t*)(readBuffer + i + 4)];

            const uint32_t r = util_get_partition_id(vertices, partitions, u);
            const uint32_t c = util_get_partition_id(vertices, partitions, v);

            memcpy(lineBuffer, &u, sizeof(uint32_t));
            memcpy(lineBuffer + 4, &v, sizeof(uint32_t));
            if (edgeSize - 8 > 0) {
                memcpy(lineBuffer + 8, readBuffer + i + 8, edgeSize - 8);
            }

            // prepare to write edge
            pthread_mutex_lock(&channel->writer[r][c].lock);
            // if writeBuffer is large enough, write into writeBuffer
            // else store writeBuffer to the disk and clear writeBuffer
            if (channel->writer[r][c].len + edgeSize > channel->writer[r][c].cap) {
                uint64_t writtenBytes = write(channel->writer[r][c].fd, channel->writer[r][c].buffer, channel->writer[r][c].len);
                assert(writtenBytes == channel->writer[r][c].len);
                channel->writtenBytes += writtenBytes;
                channel->writer[r][c].len = 0;
            }

            memcpy(channel->writer[r][c].buffer + channel->writer[r][c].len, lineBuffer, edgeSize);
            channel->writer[r][c].len += edgeSize;

            pthread_mutex_unlock(&channel->writer[r][c].lock);
        }

        pthread_mutex_lock(channel->readLock);
        n = read(channel->readFD, readBuffer, config.IOSIZE);
        pthread_mutex_unlock(channel->readLock);
    }

    free(lineBuffer);
    return NULL;
}

void generateMeta(const char* input, const char* output, uint32_t vertices, uint64_t edges, uint32_t partitions, size_t sizeOfEdgeWeight) {
    char* metaFn = util_join_path(output, "meta");
    FILE* metaData = fopen(metaFn, "w");
    assert(metaData);
    free(metaFn);

    fprintf(metaData, "%lu %u %lu %u", sizeOfEdgeWeight, vertices, edges, partitions);
    fclose(metaData);
}

// input format [4-byte vertices] [4-bytes vertices] [sizeOfEdgeWeight-byte weight]
void generateBlocks(const char* input, const char* output, uint32_t vertices, uint32_t partitions, int threads, size_t sizeOfEdgeWeight, bool enableRenumber) {
    uint32_t* oldIDToNewIDMapper = renumber(input, output, vertices, threads, sizeOfEdgeWeight, !enableRenumber);

    // create block
    int readFD = open(input, O_RDONLY, 0444);
    if (readFD == -1) {
        perror("open");
        assert(false);
    }

    // const int gridBufferSize = 768;  // 12 * 8 * 8
    const int gridBufferSize = 768;

    // initialize writeBuffer for each grid
    Writer** writer = calloc(partitions, sizeof(Writer*));
    assert(writer);

    for (uint32_t i = 0; i < partitions; i++) {
        writer[i] = calloc(partitions, sizeof(Writer));
        assert(writer[i]);
        for (uint32_t j = 0; j < partitions; j++) {
            writer[i][j].buffer = calloc(gridBufferSize * config.PAGESIZE, 1);
            assert(writer[i][j].buffer);
            writer[i][j].len = 0;
            writer[i][j].cap = gridBufferSize * config.PAGESIZE;
            pthread_mutex_init(&writer[i][j].lock, NULL);
            char blockFileName[64];
            sprintf(blockFileName, "block-%u-%u", i, j);
            char* writerFn = util_join_path(output, blockFileName);
            writer[i][j].fd = open(writerFn, O_CREAT | O_RDWR, 0666);
            assert(writer[i][j].fd != -1);
            free(writerFn);
        }
    }

    // initialize readBuffer for each thread
    void* readBuffer = memalign(config.PAGESIZE, config.IOSIZE * threads);
    assert(readBuffer);

    // initialize readLock
    pthread_mutex_t readLock;
    pthread_mutex_init(&readLock, NULL);

    size_t edgeSize = 8 + sizeOfEdgeWeight;
    assert(config.IOSIZE % edgeSize == 0);

    pthread_t* threadList = calloc(threads, sizeof(pthread_t));
    assert(threadList);
    GenerateGridRoutineChannel* channelList = calloc(threads, sizeof(GenerateGridRoutineChannel));
    assert(channelList);
    for (int i = 0; i < threads; i++) {
        GenerateGridRoutineChannel* channel = channelList + i;
        channel->vertices = vertices;
        channel->partitions = partitions;
        channel->readFD = readFD;
        channel->oldIDToNewIDMapper = oldIDToNewIDMapper;
        channel->writer = writer;  // used for writing each grid
        channel->readLock = &readLock;
        channel->readBuffer = readBuffer + i * config.IOSIZE;
        channel->edgeSize = edgeSize;
        channel->writtenBytes = 0;
        pthread_create(threadList + i, NULL, generateGridRoutine, channel);
    }

    for (int i = 0; i < threads; i++) {
        pthread_join(threadList[i], NULL);
    }
    free(threadList);
    free(oldIDToNewIDMapper);

    // write back the non-empty buffer to the disk
    uint64_t writtenBytes = 0;
    for (int i = 0; i < threads; i++) {
        printf("thread %d write %lu bytes\n", i, channelList[i].writtenBytes);
        writtenBytes += channelList[i].writtenBytes;
    }
    free(channelList);

    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            if (writer[i][j].len > 0) {
                printf("write block[%2u][%2u] %lu bytes\n", i, j, writer[i][j].len);
                if (writer[i][j].len > 0) {
                    uint64_t _writtenBytes = write(writer[i][j].fd, writer[i][j].buffer, writer[i][j].len);
                    assert(_writtenBytes == writer[i][j].len);
                    writtenBytes += _writtenBytes;
                    writer[i][j].len = 0;
                }
            }
        }
    }

    printf("write %lu bytes\n", writtenBytes);

    // close fd
    // destroy and free mutex
    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            free(writer[i][j].buffer);
            close(writer[i][j].fd);
            pthread_mutex_destroy(&writer[i][j].lock);
        }
        free(writer[i]);
    }
    free(writer);
    free(readBuffer);

    // destroy and free readLock
    pthread_mutex_destroy(&readLock);

    // close readFD
    close(readFD);

    generateMeta(input, output, vertices, writtenBytes / edgeSize, partitions, sizeOfEdgeWeight);
}

int main(int argc, char** args) {
    // if(argc < 3){
    //     printf("%s [input] [output-directory (end with slash)]\n", args[0]);
    //     return 0;
    // }
    // char* input = args[1];
    // char* output = args[2];
    // printf("input: %s\n", input);
    // printf("output: %s\n", output);

    // char* input = "/mnt/7AE2D5D5E2D595AB/data/com-friendster-fmt-reindex.ungraph.txt";
    // char* output = "/mnt/7AE2D5D5E2D595AB/data/friendster_cgraph_p48_2/";

    // char* input = "/home/inhpc/Documents/data/twitter2010_fmt.txt";
    // char* output = "/mnt/7AE2D5D5E2D595AB/data/Twitter2010_cgraph_p48_5/";

    // char* input = "/home/inhpc/Documents/data/twitter2010_fmt.txt";
    // char* output = "/home/inhpc/Documents/data/Twitter2010_cgraph_p48_3/";

    char* input = "/home/inhpc/Documents/data/raw/LiveJournal_fmt_with_random_weight.txt";
    char* output = "/mnt/7AE2D5D5E2D595AB/data/cgraph/LiveJournal_p4_without_reindex2/";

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

    // LiveJournal
    const uint32_t vertices = 4847571;
    const uint32_t partitions = 4;
    const size_t sizeOfEdgeWeight = 4;

    // Twitter2010
    // const uint32_t vertices = 41652230;
    // const uint32_t partitions = 48;
    // const size_t sizeOfEdgeWeight = 0;

    // Friendster
    // const uint32_t vertices = 65608366;
    // const uint32_t partitions = 40;
    // const size_t sizeOfEdgeWeight = 0;

    const int threads = 8;

    generateBlocks(input, output, vertices, partitions, threads, sizeOfEdgeWeight, false);
    mergeBySimple8b(output, partitions, sizeOfEdgeWeight, "row");
    mergeBySimple8b(output, partitions, sizeOfEdgeWeight, "col");

    return 0;
}