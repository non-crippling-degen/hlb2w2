#include "check.h"
#include "nitro/math.h"
#include <stdint.h>

enum { MOST = 601 };

typedef struct {
    s32 key;
    u32 identity;
    u8 payload[7];
} Record;

static int direction;

static s32 Compare(void *a, void *b) {
    const Record *left = a, *right = b;
    return direction * ((left->key > right->key) - (left->key < right->key));
}

// Few distinct keys, so that many are equal, and the two ends of the range
static void Fill(Record *records, u32 count, u32 *seed) {
    for (u32 i = 0; i < count; i++) {
        *seed = *seed * 1664525 + 1013904223;
        records[i] = (Record){ .key = (s32)(*seed % 23) - 11, .identity = i };
        for (u32 j = 0; j < sizeof(records[i].payload); j++)
            records[i].payload[j] = (u8)(i + j);
    }
    records[0].key = INT32_MIN;
    if (count > 1)
        records[1].key = INT32_MAX;
}

// In order, and every record still there once and whole
static void CheckSorted(Record *records, u32 count) {
    u8 seen[MOST] = { 0 };
    for (u32 i = 0; i < count; i++) {
        CHECK(records[i].identity < count && !seen[records[i].identity]++);
        CHECK(i == 0 || Compare(&records[i - 1], &records[i]) <= 0);
        for (u32 j = 0; j < sizeof(records[i].payload); j++)
            CHECK(records[i].payload[j] == (u8)(records[i].identity + j));
    }
}

int main(void) {
    static Record records[MOST];
    u32 seed = 1;
    direction = 1;
    MATH_QSort(NULL, 0, sizeof(Record), Compare, NULL);
    for (u32 count = 1; count <= MOST; count++) {
        Fill(records, count, &seed);
        for (direction = 1; direction >= -1; direction -= 2) {
            MATH_QSort(records, count, sizeof(Record), Compare, NULL);
            CheckSorted(records, count);
        }
    }
    puts("SDK sort ordering and record integrity passed");
    return 0;
}
