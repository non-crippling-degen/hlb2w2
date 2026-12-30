// The console's divider and square root: the game writes the operands and mode, and reads the results
#include "nitro/host_cp.h"
#include <SDL3/SDL.h>
#include <math.h>

PcCpValue PcCpNumerator, PcCpDenominator, PcCpSqrtParameter;
u16 PcCpDivMode, PcCpSqrtMode;

typedef struct {
    u64 quotient;
    u32 remainder;
} Division;

// Mode 0 divides 32 bits by 32, mode 1 64 by 32 and mode 2 64 by 64
static Division Divide(void) {
    const s64 n = PcCpDivMode == 0 ? (s32)PcCpNumerator.words[0] : (s64)PcCpNumerator.wide;
    const s64 d = PcCpDivMode == 2 ? (s64)PcCpDenominator.wide : (s32)PcCpDenominator.words[0];
    if (d == 0) {
        // The divider gives 1 or -1 by the numerator's sign, and in mode 0 with the upper word turned over
        const u64 one = n < 0 ? 1 : UINT64_MAX;
        return (Division){ PcCpDivMode == 0 ? one ^ 0xffffffff00000000u : one, (u32)n };
    }
    if (d == -1) // The host traps the one quotient that does not fit
        return (Division){ 0u - (u64)n, 0 };
    return (Division){ (u64)(n / d), (u32)(n % d) };
}

PcCpValue *PcCp_GetQuotient(void) {
    static PcCpValue result;
    result.wide = Divide().quotient;
    return &result;
}

u32 PcCp_GetRemainder(void) {
    return Divide().remainder;
}

// Rounded down. The host's root of a large number may be one off either way.
u32 *PcCp_GetSqrt(void) {
    static u32 result;
    const u64 value = PcCpSqrtMode == 1 ? PcCpSqrtParameter.wide : PcCpSqrtParameter.words[0];
    u64 root = SDL_min((u64)sqrt((double)value), (u64)UINT32_MAX);
    while (root * root > value)
        root--;
    while (root < UINT32_MAX && (root + 1) * (root + 1) <= value)
        root++;
    result = (u32)root;
    return &result;
}
