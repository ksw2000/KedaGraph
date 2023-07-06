#include <stdio.h>
#include <assert.h>
#include "type.h"

int main(){
    assert(sizeof(uint8) == 1);
    assert(sizeof(uint16) == 2);
    assert(sizeof(uint32) == 4);
    assert(sizeof(uint64) == 8);
    assert(sizeof(int8) == 1);
    assert(sizeof(int16) == 2);
    assert(sizeof(int32) == 4);
    assert(sizeof(int64) == 8);
    assert(sizeof(float32) == 4);
    assert(sizeof(float64) == 8);
    printf("✅ Test type.h success\n");
}