#include "nitro/math.h"
#include <SDL3/SDL.h>

// The game's comparisons take what they compare without const
static int SDLCALL Compare(void *compare, const void *a, const void *b) {
    return (*(MATHCompareFunc *)compare)((void *)a, (void *)b);
}

// The SDK's is a quicksort in ARM, which needs the caller's room for its stack. Every key the game sorts by is its own,
// so which sort it is does not show.
void MATH_QSort(void *head, u32 num, u32 width, MATHCompareFunc compare, void *stackBuffer) {
    (void)stackBuffer;
    if (num > 1 && width)
        SDL_qsort_r(head, num, width, Compare, &compare);
}
