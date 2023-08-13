#include "bitmap.h"
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>

bool inList(int* list, int list_len, int n){
    int i = 0;
    for(i = 0; i < list_len; i++){
        if(list[i] == n){
            return true;
        }
    }
    return false;
}

int main(){
    int i;
    for(i = 1; i < 1000; i++){
        Bitmap* bp = NewBitmap(i);
        bitmap_SetAll(bp);
        int bits = bitmap_GetSetBits(bp);
        assert(bits == i);
    }
    printf("✅ Test bitmap_SetAll() success\n");
    printf("✅ Test bitmap_GetSetBits success\n");

    const uint32 size = 127;
	Bitmap* bp = NewBitmap(size);
    int set[] = {0, 2, 3, 7, 10, 17, 20, 35, 67, 89, 102, 108};
    int set_len = sizeof(set) / sizeof(set[0]);
    for(i = 0; i < set_len; i++){
        bitmap_Set(bp, set[i]);
    }
    for(i = 0; i < size; i++){
        assert(!(bitmap_Get(bp, i) ^ inList(set, set_len, i)));
    }

    assert(bitmap_GetSetBits(bp) == set_len);
    printf("✅ Test bitmap_Set() success\n");
    printf("✅ Test bitmap_Get() success\n");
    
	for(i = 0; i < set_len/2; i++){
		bitmap_Clear(bp, set[i]);
	}
    assert(bitmap_GetSetBits(bp) == set_len - set_len/2);
    printf("✅ Test bitmap_Clear() success\n");
    
    return 0;
}