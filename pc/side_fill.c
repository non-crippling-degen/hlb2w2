#include "side_fill.h"
#include "gx_backend.h"
#include "settings.h"
#include "ui_draw.h"
#include "ui_space.h"
#include "ui_theme.h"
#include <math.h>

// The fill goes from the picture to the scene's edges, whatever the window's shape: at its sides from the top to the
// bottom, and above and below it. SHARDS facets to 160 of the port's pixels across.
enum { SHARDS = 9, SHARDS_WIDTH = 160, STEP = 4 };

// A colour as the console's master brightness leaves it: sixteen steps down to black, or up to white
static u32 Faded(u32 color) {
    u32 brightness = PcGxRegisters[0].words[27], mode = brightness >> 14;
    float amount = SDL_min(brightness & 31u, 16u) / 16.0f;
    u32 out = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
        float channel = (float)((color >> shift) & 255);
        if (mode == 1)
            channel += (255 - channel) * amount;
        else if (mode == 2)
            channel *= 1 - amount;
        out |= (u32)channel << shift;
    }
    return out;
}

// A facet with four corners, cut in steps as the port's panels are, lighter along its upper left edge
static void Shard(float centerX, float centerY, float halfWidth, float halfHeight, const float part[4], u32 color,
                  u32 edge, float alpha) {
    for (float y = -halfHeight; y < halfHeight; y += STEP) {
        float half = halfWidth * (1 - fabsf(y + STEP / 2.0f) / halfHeight);
        float x0 = SDL_max(centerX - half, part[0]), x1 = SDL_min(centerX + half, part[2]);
        float y0 = SDL_max(centerY + y, part[1]), y1 = SDL_min(centerY + y + STEP, part[3]);
        if (x1 - x0 < 1 || y1 <= y0)
            continue;
        PcUi_Fill(x0, y0, x1 - x0, y1 - y0, -0.12f, color, alpha);
        if (y < 0 && centerX - half >= part[0])
            PcUi_Fill(x0, y0, SDL_min(3.0f, x1 - x0), y1 - y0, -0.13f, edge, alpha * 0.8f);
    }
}

void PcSideFill_Draw(Uint64 tick, float across, float down) {
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    const float halfX = PC_UI_WIDTH / 2.0f * across, halfY = PC_UI_HEIGHT / 2.0f * down;
    const float picture[4] = { PC_UI_WIDTH / 2.0f - halfX, PC_UI_HEIGHT / 2.0f - halfY, PC_UI_WIDTH / 2.0f + halfX, PC_UI_HEIGHT / 2.0f + halfY };
    const float parts[4][4] = { { bounds[0], bounds[1], picture[0], bounds[3] },
                                { picture[2], bounds[1], bounds[2], bounds[3] },
                                { picture[0], bounds[1], picture[2], picture[1] },
                                { picture[0], picture[3], picture[2], bounds[3] } };
    const float top = bounds[1], height = bounds[3] - bounds[1];
    // The same facets every time: where each stands comes from its number alone
    float drift = PcSettings_Get()->reducedMotion ? 0 : (float)(tick % 14400) / 14400;
    const u32 edge = Faded(PC_UI_ACCENT_DEEP);
    for (unsigned side = 0; side < 4; side++) {
        const float *part = parts[side], left = part[0], width = part[2] - left;
        if (width < 2 || part[3] - part[1] < 2 || (!PcUi_Started() && !PcUi_Begin()))
            continue;
        // Darker toward the top and the bottom
        for (int band = 0; band < 12; band++) {
            float middle = 1 - fabsf(band - 5.5f) / 6;
            u32 shade = (u32)(6 + 6 * middle), color = (shade << 16) | ((shade + 3) << 8) | (shade + 9);
            float y0 = SDL_max(top + band * height / 12, part[1]), y1 = SDL_min(top + (band + 1) * height / 12, part[3]);
            PcUi_Fill(left, y0, width, y1 - y0, -0.10f, Faded(color), 1);
        }
        const unsigned shards = (unsigned)(SHARDS * width / SHARDS_WIDTH);
        for (unsigned i = 0; i < shards; i++) {
            unsigned seed = (i * 2 + (side & 1)) * 2654435761u;
            float x = left + (float)((seed >> 8) % 1000) / 1000 * width;
            float halfHeight = 46 + (float)((seed >> 16) % 70), halfWidth = halfHeight * 0.42f;
            // Each rises slowly and comes round again, the nearer ones faster
            float speed = 1 + (float)(i % 3), way = height + 180;
            float y = top + SDL_fmodf((float)((seed >> 4) % 1000) / 1000 * way + (3 - drift * speed) * way, way) - 90;
            u32 tone = PcUi_Mix(PC_UI_PANEL, PC_UI_ACCENT_DARK, 0.25f + (i % 3) * 0.12f);
            Shard(x, y, halfWidth, halfHeight, part, Faded(tone), edge, 0.4f);
        }
        // Black against the picture, so that its edge is the only edge there
        const float step = SDL_min(5.0f, (side < 2 ? width : part[3] - part[1]) / 12);
        for (int i = 0; i < 12; i++) {
            const float near = i * step, far = (i + 1) * step, alpha = 1 - i / 12.0f;
            if (side < 2)
                PcUi_Fill(side ? left + near : part[2] - far, part[1], step, part[3] - part[1], -0.14f, 0, alpha);
            else
                PcUi_Fill(left, side == 3 ? part[1] + near : part[3] - far, width, step, -0.14f, 0, alpha);
        }
    }
}
