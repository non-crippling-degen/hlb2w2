// The battle view's own measures for each rule, in battle units: where the Pokémon stand and where the camera goes.
#include "world.h"
#include <SDL3/SDL.h>

void PcBwLayout_For(PcBwLayout *layout, u32 rule, bool trainer) {
    static const float single[2][3] = { { 0.5f, 0.4f, 7 }, { 0.3f, 0.4f, -10 } };
    static const float doubles[4][3] = { { -1.6875f, 0.4f, 6.375f }, { 2.5f, 0.4f, 7.625f },
                                         { 2.425f, 0.4f, -10.375f }, { -2.2f, 0.4f, -11.5625f } };
    static const float triple[6][3] = { { -4, 0.4f, 7 },       { 0.75f, 0.4f, 4.75f }, { 5.1875f, 0.4f, 6.1875f },
                                        { 4.5f, 0.4f, -12 },   { 0.7375f, 0.4f, -9 },  { -4.3875f, 0.4f, -12 } };
    static const float rotation[6][3] = { { 0, 0.4f, 7 },  { -4.33f, 0.4f, 14.5f },  { 4.33f, 0.4f, 14.5f },
                                          { 0, 0.4f, -8 }, { 4.33f, 0.4f, -15.5f }, { -4.33f, 0.4f, -15.5f } };
    const float(*slots)[3] = rule == PC_BW_DOUBLE ? doubles : rule == PC_BW_TRIPLE ? triple : rule == PC_BW_ROTATION ? rotation : single;
    SDL_zerop(layout);
    layout->slotCount = rule == PC_BW_SINGLE ? 2 : rule == PC_BW_DOUBLE ? 4 : 6;
    layout->ownCount = layout->slotCount / 2;
    SDL_memcpy(layout->slots, slots, layout->slotCount * sizeof(layout->slots[0]));
    // Eidos's measure for Black and White, whose maps and battle view these are: 0.18 battle units to a map unit,
    // which makes a grid square 2.88 wide and puts the two sides of a single battle six squares apart.
    layout->scale = 0.18f;
    // The camera's way, read from the game's camera through whole battles (POKEBW2_BATTLE_WORLD_CAMERA=1): the
    // command view; the view the opening pulls back to; where the opening starts, beside the wild Pokémon or before
    // the trainer, who stands behind the foe's line; the close-up of the foe that moves use; and the views halfway
    // along the opening's two legs.
    static const float command[2][3] = { { 6.7f, 6.7f, 17.3f }, { 0, 2.6f, 0 } };
    // A rotation battle's commands are chosen from further back, where all three of the player's show
    static const float rotationCommand[2][3] = { { 8.7f, 7.7f, 27.3f }, { 2, 3.6f, 10 } };
    static const float pulledBack[2][3] = { { 16.7f, 7.7f, 33.3f }, { 6, 4.6f, 16 } };
    static const float wildStart[2][3] = { { 16.8f, 7.2f, -2.9f }, { -0.1f, 2.9f, -10.4f } };
    static const float trainerStart[2][3] = { { 10.8f, 5.5f, -24.2f }, { 0.3f, 3.5f, -24.8f } };
    static const float foeZoom[2][3] = { { 6.6f, 6.9f, 6.9f }, { -0.1f, 2.9f, -10.4f } };
    const float(*start)[3] = trainer ? trainerStart : wildStart;
    SDL_memcpy(layout->eyes[0], command, sizeof(command));
    SDL_memcpy(layout->eyes[1], pulledBack, sizeof(pulledBack));
    SDL_memcpy(layout->eyes[2], start, sizeof(command));
    SDL_memcpy(layout->eyes[3], foeZoom, sizeof(foeZoom));
    for (int end = 0; end < 2; end++)
        for (int i = 0; i < 3; i++) {
            layout->eyes[4][end][i] = (start[end][i] + pulledBack[end][i]) / 2;
            layout->eyes[5][end][i] = (pulledBack[end][i] + command[end][i]) / 2;
        }
    static const float weights[6] = { 1, 0.8f, 0.8f, 0.6f, 0.35f, 0.5f };
    SDL_memcpy(layout->eyeWeights, weights, sizeof(weights));
    layout->eyeCount = 6;
    if (rule == PC_BW_ROTATION) {
        SDL_memcpy(layout->eyes[PC_BW_EYE_TURNS], command, sizeof(command));
        SDL_memcpy(layout->eyes[0], rotationCommand, sizeof(rotationCommand));
        layout->eyeWeights[PC_BW_EYE_TURNS] = 0.8f;
        layout->eyeCount = 7;
    }
    // The furthest the waiting camera slides from the command view, without turning
    static const float drifts[4][3] = { { -3.3f, -1.5f, 0 }, { -2, -2.5f, 1.9f }, { 3.8f, 1.4f, 2 }, { 3.8f, 1.8f, -1 } };
    layout->driftCount = SDL_arraysize(drifts);
    for (u32 drift = 0; drift < layout->driftCount; drift++)
        for (int end = 0; end < 2; end++)
            for (int i = 0; i < 3; i++)
                layout->eyes[layout->eyeCount + drift][end][i] = layout->eyes[0][end][i] + drifts[drift][i];
    layout->bodyHeight = 3.2f;
    layout->bodyHalfWidth = 1.5f;
}

// The command view also holds through switching, fainting, the level-up panel and the battle's end
const char *PcBwLayout_EyeName(const PcBwLayout *layout, u32 eye, bool trainer) {
    static const char *const names[] = { "command", "send-out", NULL, "attack", "opening", "settling", "turns" };
    (void)layout;
    return eye == 2 ? (trainer ? "trainer" : "encounter") : eye < SDL_arraysize(names) ? names[eye] : "other";
}

// Keep the slope between the innermost slots. In triples the middle pair stand closer than the leads.
PcBwGroundSpan PcBwLayout_GroundSpan(const PcBwLayout *layout) {
    PcBwGroundSpan span = { layout->slots[0][2], layout->slots[layout->ownCount][2] };
    for (u32 i = 0; i < layout->ownCount; i++)
        span.ownZ = SDL_min(span.ownZ, layout->slots[i][2]);
    for (u32 i = layout->ownCount; i < layout->slotCount; i++)
        span.foeZ = SDL_max(span.foeZ, layout->slots[i][2]);
    return span;
}
