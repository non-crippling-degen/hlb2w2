#include <stdio.h>
#include "nitro/fx.h"

// A vector multiplied into its own place gives what it gives into another, as on the console
int main(void) {
    const MtxFx43 matrix = { .m = { { 0, 4096, 0 }, { 0, 0, 4096 }, { 8192, 0, 0 }, { 4096, 8192, 12288 } } };
    const VecFx32 start = { 1 * 4096, 2 * 4096, 3 * 4096 };
    VecFx32 apart, place = start;
    MTX_MultVec43(&start, &matrix, &apart);
    MTX_MultVec43(&place, &matrix, &place);
    const int right = apart.x == 7 * 4096 && apart.y == 3 * 4096 && apart.z == 5 * 4096;
    if (!right || place.x != apart.x || place.y != apart.y || place.z != apart.z) {
        printf("apart (%d, %d, %d), in place (%d, %d, %d)\n", apart.x, apart.y, apart.z, place.x, place.y, place.z);
        return 1;
    }
    return 0;
}
