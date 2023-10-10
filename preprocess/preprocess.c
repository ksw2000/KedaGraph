#include <dirent.h>  // opendir()
#include <fcntl.h>   // open()
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/stat.h>  // stat() mkdir()
#include <sys/types.h>
#include <unistd.h>  // read() write() pread()

#include "../util/util.h"
#include "../vector/vector.h"
#include "preprocess_simple8b2.h"


typedef struct {
    int fd;
    char* buffer;
    Vector* inDegree;
    Vector* outDegree;
    pthread_mutex_t* readLock;
    // [4 bytes src of edge] + [4 bytes dest of edge] + [n bytes weight of edge]
    size_t edgeSize;
    uint64_t readBytes;
} CountDegreeChannel;

void* countDegreeRoutine(void* args) {
    CountDegreeChannel* channel = (CountDegreeChannel*)args;

    char* buffer = channel->buffer;

    pthread_mutex_lock(channel->readLock);
    int n = read(channel->fd, buffer, config.IOSIZE);
    pthread_mutex_unlock(channel->readLock);

    int edgeSize = channel->edgeSize;
    while (n > 0) {
        channel->readBytes += n;

        for (int i = 0; i < n; i += edgeSize) {
            uint32_t u = *(uint32_t*)(buffer + i);
            uint32_t v = *(uint32_t*)(buffer + i + 4);
            vector_AtomicAddUint32(channel->outDegree, u, 1);
            vector_AtomicAddUint32(channel->inDegree, v, 1);
        }

        pthread_mutex_lock(channel->readLock);
        n = read(channel->fd, buffer, config.IOSIZE);
        pthread_mutex_unlock(channel->readLock);
    }

    return NULL;
}

struct labelWeight {
    uint32_t label;
    float weight;
};

int sortingByInOutDegreeRatio(const void* a, const void* b) {
    float wa = ((struct labelWeight*)a)->weight;
    float wb = ((struct labelWeight*)b)->weight;
    return wa > wb ? 1 : -1;
}

static inline uint32_t* renumber(const char* input, const char* output, uint32_t vertices, int threads, size_t edgeWeightUnit) {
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

    size_t edgeSize = 8 + edgeWeightUnit;
    assert(config.IOSIZE % edgeSize == 0);

    pthread_t* threadList = calloc(sizeof(pthread_t), threads);
    CountDegreeChannel* channelList = calloc(sizeof(CountDegreeChannel), threads);
    for (int i = 0; i < threads; i++) {
        CountDegreeChannel* channel = channelList + i;
        channel->fd = fd;
        channel->buffer = bufferPool + config.IOSIZE * i;
        channel->inDegree = inDegree;
        channel->outDegree = outDegree;
        channel->readLock = readLock;
        channel->edgeSize = edgeSize;
        pthread_create(threadList + i, NULL, countDegreeRoutine, channel);
    }

    for (int i = 0; i < threads; i++) {
        pthread_join(threadList[i], NULL);
    }

    uint64_t processed = 0;
    for (int i = 0; i < threads; i++) {
        printf("thread %d processed %lu bytes\n", i, channelList[i].readBytes);
        processed += channelList[i].readBytes;
    }

    printf("read %lu bytes\n", processed);

    // STEP2: sorting
    // inDegree/outDegree in increasing order

    struct labelWeight* mapper = calloc(vertices, sizeof(struct labelWeight));
    assert(mapper);

    for (uint32_t i = 0; i < vertices; i++) {
        mapper[i].label = i;
        mapper[i].weight = vector_GetUint32(inDegree, i) / ((float)(vector_GetUint32(outDegree, i)) + 1e-30);
    }
    vector_Close(outDegree);
    vector_Close(inDegree);

    qsort(mapper, vertices, sizeof(struct labelWeight), sortingByInOutDegreeRatio);

    uint32_t* simpleMapper = calloc(vertices, sizeof(uint32_t));
    assert(simpleMapper);

    // newVertexIDToOldMapper
    for (uint32_t i = 0; i < vertices; i++){
        simpleMapper[i] = mapper[i].label;
    }

    char* newVertexIDToOldVertexIDFilename = calloc(strlen(output) + 16, sizeof(char));
    sprintf(newVertexIDToOldVertexIDFilename, "%snto", output);
    FILE* newVertexIDToOldVertexIDFile = fopen(newVertexIDToOldVertexIDFilename, "wb");
    assert(newVertexIDToOldVertexIDFile);
    free(newVertexIDToOldVertexIDFilename);

    fwrite(simpleMapper, sizeof(uint32_t), vertices, newVertexIDToOldVertexIDFile);
    fclose(newVertexIDToOldVertexIDFile);

    for (uint32_t i = 0; i < vertices; i++) {
        simpleMapper[mapper[i].label] = i;
    }

    // oldVertexIDToNewIDMapper
    char* oldVertexIDToNewVertexIDFilename = calloc(strlen(output) + 16, sizeof(char));
    sprintf(oldVertexIDToNewVertexIDFilename, "%sotn", output);
    FILE* oldVertexIDToNewVertexIDFile = fopen(oldVertexIDToNewVertexIDFilename, "wb");
    assert(oldVertexIDToNewVertexIDFile);
    free(oldVertexIDToNewVertexIDFilename);

    fwrite(simpleMapper, sizeof(uint32_t), vertices, oldVertexIDToNewVertexIDFile);
    fclose(oldVertexIDToNewVertexIDFile);

    close(fd);
    free(mapper);

    // oldVertexIDToNewIDMapper
    return simpleMapper;
}

// int sortingEdgeU(const void* a, const void* b) {
//     uint32_t* s = (uint32_t*)a;
//     uint32_t* t = (uint32_t*)b;
//     return s[0] - t[0] != 0 ? s[0] - t[0] : s[1] - t[1];
// }

typedef struct {
    char* buffer;
    uint64_t len;
    uint64_t cap;
} Buffer;

typedef struct {
    uint32_t vertices;
    uint32_t partitions;
    int readFD;
    uint32_t* oldVertexIDToNewIDMapper;
    int** writeFD;
    pthread_mutex_t** writeLock;
    Buffer** writeBuffer;
    pthread_mutex_t* readLock;
    char* readBuffer;
    size_t edgeSize;
    uint64_t writtenBytes;
} GenerateGridRoutineChannel;

void* generateGridRoutine(void* args) {
    GenerateGridRoutineChannel* channel = (GenerateGridRoutineChannel*)args;

    char* readBuffer = channel->readBuffer;  // cap: config.IOSIZE
    const uint32_t* restrict mapper = channel->oldVertexIDToNewIDMapper;
    const uint32_t vertices = channel->vertices;
    const uint32_t partitions = channel->partitions;
    const int edgeSize = channel->edgeSize;
    char* lineBuffer = malloc(sizeof(char) * edgeSize);

    pthread_mutex_lock(channel->readLock);
    int n = read(channel->readFD, readBuffer, config.IOSIZE);
    pthread_mutex_unlock(channel->readLock);
    while (n > 0) {
        for (int i = 0; i < n; i += edgeSize) {
            // original u, v
            const uint32_t u = *(uint32_t*)(readBuffer + i);
            const uint32_t v = *(uint32_t*)(readBuffer + i + 4);
            const int r = util_GetPartitionID(vertices, partitions, mapper[u]);
            const int c = util_GetPartitionID(vertices, partitions, mapper[v]);

            memcpy(lineBuffer, mapper + u, sizeof(uint32_t));
            memcpy(lineBuffer + 4, mapper + v, sizeof(uint32_t));
            if (edgeSize - 8 > 0) {
                memcpy(lineBuffer + 8, readBuffer + i + 8, edgeSize - 8);
            }

            // prepare to write edge
            pthread_mutex_lock(&channel->writeLock[r][c]);
            // if writeBuffer is large enough, write into writeBuffer
            // else store writeBuffer to the disk and clear writeBuffer
            if (channel->writeBuffer[r][c].len + edgeSize > channel->writeBuffer[r][c].cap) {
                // qsort(channel->writeBuffer[r][c].buffer, channel->writeBuffer[r][c].len / edgeSize, edgeSize, sortingEdgeU);
                uint64_t writtenBytes = write(channel->writeFD[r][c], channel->writeBuffer[r][c].buffer, channel->writeBuffer[r][c].len);
                assert(writtenBytes == channel->writeBuffer[r][c].len);
                channel->writtenBytes += writtenBytes;
                channel->writeBuffer[r][c].len = 0;
            }

            memcpy(channel->writeBuffer[r][c].buffer + channel->writeBuffer[r][c].len, lineBuffer, edgeSize);
            channel->writeBuffer[r][c].len += edgeSize;

            pthread_mutex_unlock(&channel->writeLock[r][c]);
        }

        pthread_mutex_lock(channel->readLock);
        n = read(channel->readFD, readBuffer, config.IOSIZE);
        pthread_mutex_unlock(channel->readLock);
    }

    free(lineBuffer);
    return NULL;
}

void generateMeta(const char* input, const char* output, uint32_t vertices, uint64_t edges, uint32_t partitions, size_t edgeWeightUnit) {
    char* metaDataFn = calloc(strlen(output), 64);
    sprintf(metaDataFn, "%smeta", output);

    FILE* metaData = fopen(metaDataFn, "w");
    fprintf(metaData, "%lu %u %lu %u", edgeWeightUnit, vertices, edges, partitions);
    fclose(metaData);

    free(metaDataFn);
}

void generateBlocks(const char* input, const char* output, uint32_t vertices, uint32_t partitions, int threads, size_t edgeWeightUnit) {
    uint32_t* oldVertexIDToNewIDMapper = renumber(input, output, vertices, 8, 0);
    // create block

    int readFD = open(input, O_RDONLY, 0444);
    if (readFD == -1) perror("open");

    int** writeFD2DPool = calloc(partitions, sizeof(int*));
    pthread_mutex_t** writeLock2DPool = calloc(partitions, sizeof(pthread_mutex_t*));

    // open fd and initialize writeLock2DPool
    for (uint32_t i = 0; i < partitions; i++) {
        writeFD2DPool[i] = calloc(partitions, sizeof(int));
        writeLock2DPool[i] = calloc(partitions, sizeof(pthread_mutex_t));
        for (uint32_t j = 0; j < partitions; j++) {
            char* blockFileName = calloc(strlen(output) + 32, sizeof(char));
            sprintf(blockFileName, "%sblock-%u-%u", output, i, j);
            writeFD2DPool[i][j] = open(blockFileName, O_CREAT | O_RDWR, 0666);
            free(blockFileName);
            pthread_mutex_init(&writeLock2DPool[i][j], NULL);
        }
    }

    const int gridBufferSize = 768;  // 12 * 8 * 8
    char* writeBufferUnderlyingList = calloc(partitions * partitions, gridBufferSize * config.PAGESIZE);

    // initialize writeBuffer for each grid
    Buffer** writeBuffer2DPool = calloc(partitions, sizeof(Buffer*));
    for (uint32_t i = 0; i < partitions; i++) {
        writeBuffer2DPool[i] = calloc(partitions, sizeof(Buffer));
        for (uint32_t j = 0; j < partitions; j++) {
            writeBuffer2DPool[i][j].buffer = writeBufferUnderlyingList + (i * partitions + j) * gridBufferSize * config.PAGESIZE;
            writeBuffer2DPool[i][j].len = 0;
            writeBuffer2DPool[i][j].cap = gridBufferSize * config.PAGESIZE;
        }
    }

    // initialize readBuffer for each thread
    char* readBuffer = calloc(config.IOSIZE * threads, sizeof(char));

    // initialize readLock
    pthread_mutex_t* readLock = calloc(1, sizeof(pthread_mutex_t));
    pthread_mutex_init(readLock, NULL);

    size_t edgeSize = 8 + edgeWeightUnit;
    assert(config.IOSIZE % edgeSize == 0);

    pthread_t* threadList = calloc(threads, sizeof(pthread_t));
    GenerateGridRoutineChannel* channelList = calloc(threads, sizeof(GenerateGridRoutineChannel));
    for (int i = 0; i < threads; i++) {
        GenerateGridRoutineChannel* channel = channelList + i;
        channel->vertices = vertices;
        channel->partitions = partitions;
        channel->readFD = readFD;
        channel->oldVertexIDToNewIDMapper = oldVertexIDToNewIDMapper;
        channel->writeFD = writeFD2DPool;          // used for writing each grid
        channel->writeLock = writeLock2DPool;      // used for writing each grid
        channel->writeBuffer = writeBuffer2DPool;  // used for writing each grid
        channel->readLock = readLock;
        channel->readBuffer = readBuffer + i * config.IOSIZE;
        channel->edgeSize = edgeSize;
        channel->writtenBytes = 0;
        pthread_create(threadList + i, NULL, generateGridRoutine, channel);
    }

    for (int i = 0; i < threads; i++) {
        pthread_join(threadList[i], NULL);
    }

    // write the non-empty write buffer to the disk
    uint64_t writtenBytes = 0;
    for (int i = 0; i < threads; i++) {
        printf("thread %d write %lu bytes\n", i, channelList[i].writtenBytes);
        writtenBytes += channelList[i].writtenBytes;
    }
    free(channelList);

    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            if (writeBuffer2DPool[i][j].len > 0) {
                printf("write block[%2u][%2u] %lu bytes\n", i, j, writeBuffer2DPool[i][j].len);
                // qsort(writeBuffer2DPool[i][j].buffer, writeBuffer2DPool[i][j].len / edgeSize, edgeSize, sortingEdgeU);
                uint64_t _writtenBytes = write(writeFD2DPool[i][j], writeBuffer2DPool[i][j].buffer, writeBuffer2DPool[i][j].len);
                assert(_writtenBytes == writeBuffer2DPool[i][j].len);
                writtenBytes += _writtenBytes;
                writeBuffer2DPool[i][j].len = 0;
            }
        }
    }

    printf("write %lu bytes\n", writtenBytes);

    // free write buffer
    free(writeBufferUnderlyingList);

    // close fd
    // destroy and free mutex
    for (uint32_t i = 0; i < partitions; i++) {
        for (uint32_t j = 0; j < partitions; j++) {
            close(writeFD2DPool[i][j]);
            pthread_mutex_destroy(&writeLock2DPool[i][j]);
        }
        free(writeLock2DPool[i]);
        free(writeFD2DPool[i]);
        free(writeBuffer2DPool[i]);
    }
    free(writeLock2DPool);
    free(writeFD2DPool);
    free(writeBuffer2DPool);

    free(readBuffer);

    // destroy and free readLock
    pthread_mutex_destroy(readLock);
    free(readLock);

    // close readFD
    close(readFD);

    // free mapper
    free(oldVertexIDToNewIDMapper);

    generateMeta(input, output, vertices, writtenBytes / edgeSize, partitions, edgeWeightUnit);
}

int main() {
    char* input = "/home/inhpc/Documents/data/twitter2010_fmt.txt";
    char* output = "/home/inhpc/Documents/data/Twitter2010_cgraph_p32/";
    // char* input = "/home/inhpc/Documents/data/LiveJournal_fmt.txt";
    // char* output = "/home/inhpc/Documents/data/LiveJournal_cgraph_p8/";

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

    // const uint32_t vertices = 4847571;
    // const uint32_t partitions = 8;
    // const size_t edgeWeightUnit = 0;

    const uint32_t vertices = 41652230;
    const uint32_t partitions = 32;
    const size_t edgeWeightUnit = 0;

    const int threads = 8;

    generateBlocks(input, output, vertices, partitions, threads, edgeWeightUnit);
    mergeBySimple8bV2(output, partitions);

    return 0;
}