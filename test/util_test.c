#include "../core/util.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main() {
    const char* path1 = "./foo/foo";
    const char* path2 = "./foo/foo/";
    const char* base = "bar";
    const char* groundTruth = "./foo/foo/bar";

    char* res1 = util_join_path(path1, base);
    assert(!strcmp(res1, groundTruth));
    char* res2 = util_join_path(path2, base);
    assert(!strcmp(res2, groundTruth));

    free(res1);
    free(res2);

    printf("✅ Test util_join_path() success\n");

    return 0;
}