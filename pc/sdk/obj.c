#include "../gx_backend.h"
#include "nnsys/g2d.h"
#include <string.h>

static GXOamAttr ReadOam(unsigned engine, unsigned index) {
    GXOamAttr oam;
    memcpy(&oam, PcGx2D[engine].oam + index * sizeof(oam), sizeof(oam));
    return oam;
}

// The sprite's quad, its texture coordinates in the sprite's own pixels. A double-size sprite has twice the room.
static void PushSprite(unsigned engine, PcViewport viewport, unsigned index) {
    static const u8 corners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    GXOamAttr oam = ReadOam(engine, index);
    GXOamShape shape = (GXOamShape)(oam.attr01 & GX_OAM_ATTR01_SHAPE_MASK);
    int width = NNS_G2dGetOamSizeX(&shape), height = NNS_G2dGetOamSizeY(&shape);
    int room = oam.rsMode == 3 ? 2 : 1;
    // Positions wrap: past the screen's right and bottom edges they mean left of and above it
    int x = oam.x >= 256 ? (int)oam.x - 512 : (int)oam.x;
    int y = oam.y >= 192 ? (int)oam.y - 256 : (int)oam.y;
    PcGxVertex vertex = { .clip = { 0, 0, 0.495f + oam.priority * 0.08f + index * 0.00001f, 1 },
                          .color = { 1, 1, 1, 1 },
                          .texture = index | ((u32)width << 8) | ((u32)height << 16),
                          .palette = engine,
                          .polygon = 0x40000000u | (31u << 16) | 192u };
    for (unsigned i = 0; i < 6; i++) {
        float u = corners[i][0] * width * room, v = corners[i][1] * height * room;
        vertex.clip[0] = (viewport.x + (x + u) * viewport.width / 256) * 2 / PC_CANVAS_WIDTH - 1;
        vertex.clip[1] = 1 - (viewport.y + (y + v) * viewport.height / 192) * 2 / PC_CANVAS_HEIGHT;
        vertex.uv[0] = u;
        vertex.uv[1] = v;
        PcGx.vertices[PcGx.vertex_count++] = vertex;
    }
}

void PcGx_DrawObjects(unsigned engine, PcViewport viewport) {
    if (engine > 1 || !((engine ? PcGxSubDisplay : PcGxMainDisplay) & (1u << 12)))
        return;
    // Alpha at a sprite edge must blend with the object behind it. Collect visible entries in
    // OAM order, then submit larger priorities and larger indices first within this viewport.
    unsigned char order[4][128];
    unsigned count[4] = { 0 }, accepted = 0;
    for (unsigned i = 0; i < 128; i++) {
        GXOamAttr oam = ReadOam(engine, i);
        // Hidden, of no shape, or only a window's outline
        if (oam.rsMode == 2 || oam.shape == 3 || oam.objMode == GX_OAM_MODE_OBJWND)
            continue;
        if (!PcGx_HasRoom((accepted + 1) * 6))
            break;
        accepted++;
        order[oam.priority][count[oam.priority]++] = (unsigned char)i;
    }
    for (unsigned priority = 4; priority-- > 0;) {
        while (count[priority])
            PushSprite(engine, viewport, order[priority][--count[priority]]);
    }
}

// Each sprite belongs to the upper location label or the lower season label. The whole quad moves to its side of the
// canvas, so glyphs keep their scale and slide timing while their anchors reach the widescreen edges.
void PcGx_DrawBannerObjects(unsigned engine, PcViewport viewport) {
    u32 first = PcGx.vertex_count;
    PcGx_DrawObjects(engine, viewport);
    float left = -(float)viewport.x, right = (float)(PC_CANVAS_WIDTH - viewport.x - viewport.width);
    for (PcGxVertex *quad = PcGx.vertices + first; quad < PcGx.vertices + PcGx.vertex_count; quad += 6) {
        float offset = quad[0].clip[1] + quad[2].clip[1] > 0 ? left : right;
        for (unsigned i = 0; i < 6; i++)
            quad[i].clip[0] += offset * 2 / PC_CANVAS_WIDTH;
    }
}
