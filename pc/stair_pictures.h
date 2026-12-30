#ifndef POKEBW2_PC_STAIR_PICTURES_H
#define POKEBW2_PC_STAIR_PICTURES_H

// The game's pictures of stairs, for the field's steps (field_stairs.c) and the battle's (battle_world/stairs.c). The
// game draws a flight as a slope with its steps painted on.

// How many painted steps fit in the whole length of a picture, by its name in the game's files, or 0 for one of
// anything else. The picture may show other things too, and hold fewer.
float PcStairs_Count(const char name[16]);

// How the painted steps lie on a slope, in texels along the picture
typedef struct {
    // The texel at height 0, the texels to a unit of height, below 0 where they are counted upward, and those of one
    // step
    float zero, rate, step;
    // The slope's highest and lowest corners
    float top, foot;
} PcStairs_Paint;
// How far down from the slope's top the first painted step begins, with the brightness of each row of texels from there
// down: the lighter half of a step is its tread. most is as far as it may be. Neither rows nor most is over
// PC_STAIRS_ROWS.
enum { PC_STAIRS_ROWS = 128 };
float PcStairs_Begin(const float *bright, int rows, float step, int most);
// The texel where the painted step at a height begins, given where one of them does
float PcStairs_StepAt(const PcStairs_Paint *paint, float begin, float height);
#endif
