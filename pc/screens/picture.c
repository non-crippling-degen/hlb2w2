#include "picture.h"
#include "../gx_backend.h"
#include "../ui_components.h"
#include "../ui_frame.h"
#include "../ui_motion.h"
#include "gfl/key.h"

enum { WIDTH = 256, HEIGHT = 192 };

// Whether the line at the foot offered to close the picture, when it was last drawn and lit
static bool closes;

PcUiRect PcPicture_Room(void) {
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    return (PcUiRect){ bounds[0], bounds[1], bounds[2] - bounds[0], PC_UI_FOOTER_BAR_TOP + PcUiFrame_FooterDrop() - bounds[1] };
}

PcUiRect PcPicture_Fit(PcUiRect room, float margin) {
    const float scale = SDL_min((room.width - 2 * margin) / WIDTH, (room.height - 2 * margin) / HEIGHT);
    return PcUi_CenterRect(room, WIDTH * scale, HEIGHT * scale);
}

// The console's vertices from first on, made for a picture of width by height at the canvas's top left corner, to place
static void Place(u32 first, float width, float height, PcUiRect place, float depth) {
    for (u32 i = first; i < PcGx.vertex_count; i++) {
        PcGxVertex *vertex = &PcGx.vertices[i];
        const float x = (vertex->clip[0] + 1) * PC_CANVAS_WIDTH / 2 / width, y = (1 - vertex->clip[1]) * PC_CANVAS_HEIGHT / 2 / height;
        PcUiSpace_ToClip(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, place.x + x * place.width, place.y + y * place.height,
                         &vertex->clip[0], &vertex->clip[1]);
        // Their order among themselves, in a thin band
        vertex->clip[2] = depth + vertex->clip[2] * 0.01f;
        vertex->polygon |= PC_GX_POLYGON_UI;
    }
}

void PcPicture_Layers(unsigned layers, SDL_FRect source, PcUiRect place, float depth) {
    const u32 first = PcGx.vertex_count;
    PcGx_DrawBackgroundRegion(0, (PcViewport){ 0, 0, WIDTH, HEIGHT }, source, layers);
    Place(first, WIDTH, HEIGHT, place, depth);
}

void PcPicture_Objects(PcUiRect place, float depth) {
    const u32 first = PcGx.vertex_count;
    PcGx_DrawObjects(0, (PcViewport){ 0, 0, WIDTH, HEIGHT });
    Place(first, WIDTH, HEIGHT, place, depth);
}

void PcPicture_Shadow(PcUiRect rect, float depth) {
    for (int i = 0; i < 5; i++) {
        const float grow = 10 - i * 4.0f;
        PcUi_Fill(rect.x + 8 - grow, rect.y + 12 - grow, rect.width + 2 * grow, rect.height + 2 * grow, depth, PC_UI_PURE_BLACK, 0.13f);
    }
}

float PcPicture_Dark(void) {
    const u32 brightness = PcGxRegisters[0].words[27];
    return brightness >> 14 == 2 ? SDL_min(brightness & 31u, 16u) / 16.0f : 0;
}

void PcPicture_End(Font *font, const char *hint) {
    // The game's layers and sprites fade by themselves as they are drawn; the port's own are darkened here
    const float light = 1 - PcPicture_Dark();
    for (u32 i = 0; i < PcGx.vertex_count; i++)
        if (PcGx.vertices[i].polygon & PC_GX_POLYGON_UI_TEXTURE)
            for (int channel = 0; channel < 3; channel++)
                PcGx.vertices[i].color[channel] *= light;
    const PcUiRect room = PcPicture_Room();
    // The whole picture takes a click, without the line and the dimming a button has under the pointer
    const u32 count = PcGx.vertex_count;
    PcUi_Control((PcUiShape){ .rect = room }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    PcGx.vertex_count = count;
    closes = hint && SDL_strstr(hint, "Close") && light == 1;
    PcUiFrame_FooterStrip();
    if (hint)
        PcUiFrame_Footer(font, hint, NULL, false, false);
    PcUi_Fill(room.x, room.y + room.height - 2, room.width, PC_UI_FOOTER_BAR_HEIGHT + 2, -0.69f, PC_UI_PURE_BLACK, 1 - light);
}

bool PcPicture_Event(PcUiInput *input, const void *owner, PcVideo *video, const SDL_Event *event) {
    PcUiInput_Sync(input, owner, 0);
    return PcUiInput_Event(input, video, event);
}

Uint16 PcPicture_Keys(PcUiInput *input, const void *owner, Uint16 keys) {
    Uint16 pressed;
    PcUiAction action;
    PcUiInput_Sync(input, owner, 0);
    keys = PcUiInput_Read(input, keys, &pressed, &action);
    // The game closes these without a sound
    if (closes && pressed & (PAD_BUTTON_A | PAD_BUTTON_B)) {
        PcUi_Sound(PC_UI_SOUND_CLOSE);
        closes = false;
    }
    return keys;
}
