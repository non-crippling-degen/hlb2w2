#include "side_fill.h"
#include "gx_backend.h"
#include "settings.h"
#include "ui_draw.h"
#include "ui_space.h"
#include "ui_theme.h"

// The picture is 288 of the canvas's 384 pixels wide, in its middle, times what boot_scene.c enlarged it by. The fill
// goes from its sides to the scene's edges, whatever the window's shape. SHARDS facets to 160 of the port's pixels.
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
static void Shard(float centerX, float centerY, float halfWidth, float halfHeight, float left, float right, u32 color,
                  float alpha) {
    for (float y = -halfHeight; y < halfHeight; y += STEP) {
        float half = halfWidth * (1 - SDL_fabsf(y + STEP / 2.0f) / halfHeight);
        float x0 = SDL_max(centerX - half, left), x1 = SDL_min(centerX + half, right);
        if (x1 - x0 < 1)
            continue;
        PcUi_Fill(x0, centerY + y, x1 - x0, STEP, -0.12f, Faded(color), alpha);
        if (y < 0 && centerX - half >= left)
            PcUi_Fill(x0, centerY + y, SDL_min(3.0f, x1 - x0), STEP, -0.13f, Faded(PC_UI_ACCENT_DEEP), alpha * 0.8f);
    }
}

void PcSideFill_Draw(Uint64 tick, float enlarged) {
    if (!PcUi_Begin())
        return;
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    const float half = (float)PC_PICTURE_WIDTH * PC_UI_WIDTH / PC_CANVAS_WIDTH / 2 * enlarged, middleX = PC_UI_WIDTH / 2.0f;
    const float top = bounds[1], height = bounds[3] - bounds[1];
    // The same facets every time: where each stands comes from its number alone
    float drift = PcSettings_Get()->reducedMotion ? 0 : (float)(tick % 14400) / 14400;
    for (int side = 0; side < 2; side++) {
        float left = side ? middleX + half : bounds[0], right = side ? bounds[2] : middleX - half, width = right - left;
        if (width < 2)
            continue;
        // Darker toward the top and the bottom
        for (int band = 0; band < 12; band++) {
            float middle = 1 - SDL_fabsf(band - 5.5f) / 6;
            u32 shade = (u32)(6 + 6 * middle), color = (shade << 16) | ((shade + 3) << 8) | (shade + 9);
            PcUi_Fill(left, top + band * height / 12, width, height / 12, -0.10f, Faded(color), 1);
        }
        const unsigned shards = (unsigned)(SHARDS * width / SHARDS_WIDTH);
        for (unsigned i = 0; i < shards; i++) {
            unsigned seed = (i * 2 + (unsigned)side) * 2654435761u;
            float x = left + (float)((seed >> 8) % 1000) / 1000 * width;
            float halfHeight = 46 + (float)((seed >> 16) % 70), halfWidth = halfHeight * 0.42f;
            // Each rises slowly and comes round again, the nearer ones faster
            float speed = 1 + (float)(i % 3), way = height + 180;
            float y = top + SDL_fmodf((float)((seed >> 4) % 1000) / 1000 * way + (3 - drift * speed) * way, way) - 90;
            u32 tone = PcUi_Mix(PC_UI_PANEL, PC_UI_ACCENT_DARK, 0.25f + (i % 3) * 0.12f);
            Shard(x, y, halfWidth, halfHeight, left, right, tone, 0.4f);
        }
        // Black against the picture, so that its edge is the only edge there
        const float step = SDL_min(5.0f, width / 12);
        for (int i = 0; i < 12; i++) {
            float x = side ? left + i * step : right - (i + 1) * step;
            PcUi_Fill(x, top, step, height, -0.14f, 0, 1 - i / 12.0f);
        }
    }
}
