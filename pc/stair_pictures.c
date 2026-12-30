#include "stair_pictures.h"
#include "types.h"
#include <SDL3/SDL.h>
#include <math.h>

static const struct {
    const char *name;
    float steps;
} pictures[] = {
    // clang-format off
    { "kaidan01a", 1 }, { "d0kaidan_01", 1 }, { "17kaidan00", 1 }, { "in77_kaidan", 1 }, { "in66_kaidan01", 1 },
    { "in65_kaidan01", 1 }, { "in81_kaidan", 1 }, { "in85_kaidan", 1 }, { "c13kaidan", 1 }, { "c8k_dan01w", 1 },
    { "d6kaidan_001", 1 }, { "out07_kaidan", 1 }, { "h1_kaidan", 1 }, { "t02kaidan", 1 }, { "in39_kaidan2", 1 },
    { "in6_kaidan", 1 }, { "c4g_kaidan1", 1 }, { "in20_kaidan", 1 }, { "in20_kaidan02", 1 }, { "out57_kaidan", 1 },
    { "in80_kaidan", 1 }, { "out36_kaidan", 1 }, { "out18_dan01", 1 }, { "out69_kaidan", 1 }, { "in40_kaidan01", 1 },
    { "in30_dan01", 3 }, { "gs_slope_b", 2 }, { "c15_kaidan02", 2 }, { "kaidan", 3 }, { "in33w_stair1", 2 },
    { "step", 2 }, { "in45_step", 2 }, { "c12_step", 2 }, { "in48_step", 2 }, { "in02_step", 2 }, { "in76_step", 2 },
    { "out34_step", 2 }, { "cafe_step01", 2 }, { "step01", 2 }, { "step02", 2 }, { "step03", 2 }, { "out56_step", 2 },
    { "tg_stair", 2 }, { "in14_slope_a", 3 }, { "bs_slope_b", 3 }, { "bs_slope_a", 3 }, { "maq_slope_a", 3 },
    { "o23_slope_a", 3 }, { "out32_u_kaida", 4 }, { "h04_stair", 4 }, { "slope2", 32 / 7.0f }, { "slope3", 32 / 7.0f },
    { "in65_stair", 4 }, { "in81_stair", 4 }, { "in10_satir01", 1 }, { "d4satir_u", 1 }, { "d7satirs", 1 },
    { "d7satirs_2", 1 }, { "d29satirs", 1 }, { "out22_dan", 1 }, { "out70_dan1", 1 }, { "out70_dan2", 1 },
    { "s_out25_dan1", 1 }, { "in24_kaidan", 1 }, { "in27_cs_dan", 1 }, { "in71kaidan01", 1 }, { "in79kaidan01", 1 },
    { "in85_enter02", 1 }, { "cr_obj_05", 1 }, { "tg_h01", 1 }, { "idr_stair_u01", 2 }, { "in09_stair_1", 2 },
    { "in33_stair_1", 2 }, { "d6_dan3", 2 }, { "ukaidan_001", 2 }, { "m_whouse08", 2 }, { "c15_carpet03", 2 },
    { "d6_udan2", 3 }, { "out58_hashi04", 3 }, { "out32_u_k1", 4 }, { "out32_u_k2", 4 }, { "out32_u_k6", 4 },
    { "out32_u_k7", 4 }, { "d0stair_d01", 4 }, { "d0stair_u01", 4 }, { "in15_stair", 4 }, { "in65_stair02", 4 },
    { "in81_stair02", 4 }, { "n_stair", 4 }, { "d23_kaidan1", 4 }, { "backparts", 4 }, { "d4stair_d01", 6 },
    { "out_65_dai1", 8 }, { "out38_t02", 8 }, { "bgate01_t01", 16 }, { "c1sch001", 16 }, { "c2b1k", 16 },
    { "cafe38", 16 }, { "n_kaidan", 32 / 7.0f }, { "in38_kaidan", 32 / 7.0f }, { "c09_04_16", 32 / 7.0f },
    { "c04_002", 32 / 7.0f }, { "in20yuka_02", 32 / 9.0f }, { "out41_musi03", 16 / 5.0f },
    { "c1_build01_1", 64 / 6.0f }, { "c15_theatr_3", 64 / 6.0f }, { "c1b2", 16 },
    // clang-format on
};

float PcStairs_Count(const char name[16]) {
    for (u32 i = 0; i < SDL_arraysize(pictures); i++)
        if (*name == *pictures[i].name && !SDL_strncmp(name, pictures[i].name, 16))
            return pictures[i].steps;
    return 0;
}

float PcStairs_Begin(const float *bright, int rows, float step, int most) {
    // Whole steps, where there is one, or the part left over would weigh in
    const int whole = rows >= step ? (int)(floorf((float)rows / step) * step) : rows;
    float mean = 0, best = -1e30f;
    for (int i = 0; i < whole; i++)
        mean += bright[i] / (float)whole;
    // 1 for a row in a step's lighter half, -1 for one in its darker, by how far it is from where the first begins
    s8 lighter[2 * PC_STAIRS_ROWS];
    const int before = SDL_max(SDL_min((int)ceilf(step) - 1, most), 0);
    for (int i = -before; i < whole; i++)
        lighter[before + i] = SDL_fmodf((float)i + 0.5f + step, step) < step / 2 ? 1 : -1;
    int found = 0;
    for (int first = 0; first < step && first <= most; first++) {
        float sum = 0;
        for (int i = 0; i < whole; i++)
            sum += (float)lighter[before + i - first] * (bright[i] - mean);
        if (sum > best + 0.5f) {
            best = sum;
            found = first;
        }
    }
    return (float)found;
}

float PcStairs_StepAt(const PcStairs_Paint *paint, float begin, float height) {
    const float way = paint->rate < 0 ? -1 : 1, step = way * paint->step;
    const float at = (paint->zero - begin) / step, steps = fabsf(paint->rate) / paint->step;
    // Not one that begins over the slope's top or ends under its foot: the picture may show something else there
    const float first = ceilf(at - paint->top * steps - 0.1f),
                last = floorf(at - paint->foot * steps + 0.1f) - 1;
    return begin + step * SDL_max(first, SDL_min(last, roundf(at - height * steps)));
}
