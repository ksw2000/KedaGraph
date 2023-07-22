#include <assert.h>
#include <fcntl.h>  // open()
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>  // read() write() pread()

#include "../config/config.h"
#include "../type/type.h"
#include "../util/util.h"

const char* LiveJournal = "/home/inhpc/Documents/data/LiveJournal/";
typedef struct {
    uint16 U;
    uint16 V;
} CompressedEdge;

typedef struct {
    uint32 U;
    uint32 V;
} Edge;

void TestIsDecodedFileEqualToOriginalFile(FILE* groundTruth, FILE* decodeFile) {
    Edge buffer;
    Edge buffer2;
    int incorrect = 0;
    int line = 0;
    for (int n = fread(&buffer, 8, 1, groundTruth); n > 0; n = fread(&buffer, 8, 1, groundTruth)) {
        fread(&buffer2, 8, 1, decodeFile);
        if (buffer.U != buffer2.U || buffer.V != buffer2.V) {
            printf("buffer: (%x, %x) buffer2: (%x, %x) line:%d\n", buffer.U, buffer.V, buffer2.U, buffer2.V, line);
            incorrect++;
        }
        if (incorrect > 30) {
            break;
        }
        line++;
    }
    if(incorrect){
        printf("TestIsDecodedFileEqualToOriginalFile() Fail\n");
        assert(false);
    }else{
        printf("✅ TestIsDecodedFileEqualToOriginalFile() Success\n");
    }
}

// preprocess2_test 測試壓縮過的資料解壓縮後是否等於原本的資料
int main() {
    FILE* read = fopen("/home/inhpc/Documents/data/LiveJournal/col-compressed", "rb");
    assert(read);
    FILE* readOffsets = fopen("/home/inhpc/Documents/data/LiveJournal/col-offset-compressed", "rb");
    assert(readOffsets);
    FILE* decodeFile = fopen("/home/inhpc/Documents/data/LiveJournal/col-offset-compressed-decoded", "wb+");
    assert(decodeFile);
    FILE* groundTruth = fopen("/home/inhpc/Documents/data/LiveJournal/column", "rb");
    assert(groundTruth);

    uint32 baseU = 0;
    uint32 baseV = 0;
    uint64 current = 0;
    uint64 next = 0;
    CompressedEdge colBuffer;
    uint64 offsetBuffer;
    for (int n = fread(&offsetBuffer, 8, 1, readOffsets); n > 0; n = fread(&offsetBuffer, 8, 1, readOffsets)) {
        next = (offsetBuffer & 0x7FFFFFFFFFFF0000UL) >> 16;
        if (next > current) {
            fseek(readOffsets, -8, SEEK_CUR);
            while (next > current) {
                int m = fread(&colBuffer, 4, 1, read);
                if (m == 0) {
                    printf("line41\n");
                    goto End;
                }
                uint32 u = ((uint32)(colBuffer.U) | baseU);
                uint32 v = ((uint32)(colBuffer.V) | baseV);
                fwrite(&u, 4, 1, decodeFile);
                fwrite(&v, 4, 1, decodeFile);
                current += m * 4;
            }
        } else if(next == current){
            if (offsetBuffer & 0x8000000000000000UL) {
                baseV = (offsetBuffer & 0xFFFFUL) << 16;
            } else {
                baseU = (offsetBuffer & 0xFFFFUL) << 16;
            }
        } else{
            assert(false);
        }
    }
End:
    // 由於有可能在 offset 讀完時，row, col 還沒解壓縮完，遇到此狀況時，還是要繼續解壓縮
    for(int n = fread(&colBuffer, 4, 1, read); n > 0; n = fread(&colBuffer, 4, 1, read)){
        uint32 u = ((uint32)(colBuffer.U) | baseU);
        uint32 v = ((uint32)(colBuffer.V) | baseV);
        fwrite(&u, 4, 1, decodeFile);
        fwrite(&v, 4, 1, decodeFile);
        // current += m * 4; unused
    }
    fclose(read);
    fclose(readOffsets);

    fseek(decodeFile, 0, SEEK_SET);

    TestIsDecodedFileEqualToOriginalFile(groundTruth, decodeFile);
    fclose(decodeFile);
    fclose(groundTruth);

    return 0;
}