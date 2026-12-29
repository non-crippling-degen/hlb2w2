#ifndef POKEBW2_PC_GX_BACKEND_H
#define POKEBW2_PC_GX_BACKEND_H
#include "menu_skin.h"
#include "nitro/gx.h"
#include "video.h"

// Of a frame's vertices the last 32768 are kept from the geometry engine: the backgrounds, the sprites and the port's own
// interface are drawn after the scene, and a scene that fills its share must not take the dialogue and menus with it.
enum { PC_GX_MAX_VERTICES = 262144, PC_GX_SCENE_VERTICES = PC_GX_MAX_VERTICES - 32768 };
enum { PC_GX_TEX_BYTES = 524288, PC_GX_PLTT_BYTES = 98304 };
// Bits 24-29 belong to the DS polygon ID, including particle IDs. Bits 21 and 23 are unused by the hardware.
// Native UI colors are independent of the original screen's brightness and blend registers.
enum { PC_GX_POLYGON_WIDE_CAPTURE = 1u << 21, PC_GX_POLYGON_UI = 1u << 23 };
enum { PC_GX_POLYGON_WIPE = PC_GX_POLYGON_WIDE_CAPTURE | PC_GX_POLYGON_UI };
// Bit 22 is unused by the hardware as well: one of the game's 2D pictures, shaded as such (brightness, blending),
// but placed in the scene's own rectangle rather than the 16:9 frame's: what carries a banner past the frame's
// sides on a window wider than 16:9. Its positions are already the scene's (PcUiSpace_FrameClipToScene).
enum { PC_GX_POLYGON_SCENE_SPACE = 1u << 22 };
// Bit 8 is unused by the hardware too: the polygon's texture is read from the port's own pictures (PcUiTextures),
// never from the console's texture memory, which belongs to the game alone.
enum { PC_GX_POLYGON_UI_TEXTURE = 1u << 8 };
// Bits 9 and 10, unused by the hardware, on a background's or a sprite's quad: it is a picture of footage, enlarged by
// the films' filter. A background's layers are shared by the callers of a call, a cell of 128 by 192 pixels each, or of
// 128 by 96 with the second bit: the filter reads nothing from another cell.
enum { PC_GX_POLYGON_FOOTAGE = 1u << 9, PC_GX_POLYGON_FOOTAGE_HALF = 1u << 10 };
typedef struct {
    float clip[4], uv[2], color[4];
    u32 texture, palette, polygon;
} PcGxVertex;
typedef struct {
    PcGxVertex vertices[PC_GX_MAX_VERTICES];
    u32 vertex_count;
    bool composite_scene;
    // While set, vertices keep their eye-space position (w = 1) in clip[], every box test passes and a full list
    // drops triangles and sets eye_capture_full instead of failing: the battle world's capture of the field's map.
    bool eye_capture, eye_capture_full;
    // Whether the game asked for the scene to be depth tested by W, the distance from the camera, as it does where
    // surfaces lie too close together for Z; set by each swap of the buffers.
    bool w_buffer;
    // The projection matrix the frame's first vertex was drawn with.
    float first_projection[4][4];
    // Added to a vertex's palette word while scenery is drawn with its textures' enlarged copies, 0 otherwise
    // (texture_detail.h)
    u32 scenery_mark;
    bool wide_scene;
    // The next capture is of all of a wide scene, pressed into the console's 256 pixels, and not of its middle
    bool capture_whole;
    // What stands farthest back in the 4:3 picture is carried straight out to the scene's edges (the introduction: a
    // gradient, flat ground and the rival's band, which run off the picture's sides), and the 3D layer in front of it
    // is drawn over the scene's whole width, at the picture's size
    bool edge_extend;
    // A film is shown: its frames are enlarged by a smooth filter. Set by each drawing of the scene.
    bool film;
    // The game's own picture, its 2D layers and its 3D together, is drawn this many times its size about the frame's
    // middle (PcUiSpace_PictureScale); 0 counts as 1. Set by each drawing of the scene.
    float picture_scale;
    float projection_scale_x;
    // A wide scene can also be drawn smaller and raised, to stand clear of panels along the bottom of the canvas.
    float projection_scale_y, projection_shift_y;
    bool battle_ui;
    u32 menu_layer_count;
    PcMenuSkinLayer menu_layers[160];
    PcViewport scene_viewport;
    u8 textures[PC_GX_TEX_BYTES], palettes[PC_GX_PLTT_BYTES];
    u16 clear_color[256 * 256], clear_depth[256 * 256];
    bool failed;
    char error[128];
} PcGxFrame;
extern PcGxFrame PcGx;
// Counted up by whoever writes the game's texture memory, its texture palettes and the wide capture (pc/sdk/gx.c,
// bg.c, display.c; the capture's read-back in pc/gx_capture.c): the renderer sends each to the GPU only when its
// number has moved. A new writer must count, or its change is not seen; POKEBW2_TEST_TEXTURE_VERSIONS=1 compares the
// memory with what was last sent every frame and stops the game with an error if one changed uncounted.
extern u32 PcGxTextureVersion, PcGxPaletteVersion, PcGxWideCaptureVersion;
// The same for the rear plane's image (PcGx.clear_color, clear_depth), which only pc/sdk/gx.c writes.
extern u32 PcGxClearImageVersion;
// The field as it stood when the game captured it, over the whole scene and not the frame alone: the canvas's own
// pixels, and as many again beside or above them as the window shows
enum { PC_GX_CAPTURE_WIDEST = 2 * PC_CANVAS_WIDTH, PC_GX_CAPTURE_TALLEST = PC_CANVAS_HEIGHT * 4 / 3 };
extern u32 PcGxWideCapture[PC_GX_CAPTURE_WIDEST * PC_GX_CAPTURE_TALLEST];
extern u32 PcGxWideCaptureWidth, PcGxWideCaptureHeight;
bool PcGx_WideCaptureActive(void);
// Decoded rear-plane pixels are shared by the display and capture passes.
typedef struct {
    u32 color;
    float depth;
} PcGxRearPixel;
void PcGx_ReadRearPlane(PcGxRearPixel pixels[256 * 192]);
typedef struct {
    u8 object[262144], object_palette[512], object_extended_palette[8192], oam[1024];
    u8 background_palette[512], background_extended_palette[32768];
} PcGx2DMemory;
typedef struct {
    u8 vram[524288], palette[512], extended_palette[32768];
    u8 object[262144], object_palette[512], object_extended_palette[8192], oam[1024];
    u32 registers[32], display;
} PcGxBackgroundState;
extern PcGx2DMemory PcGx2D[2];
void PcGx_BeginFrame(void);
// Whether the frame holds so many vertices more; what does not fit is to be left out, and that is logged once
bool PcGx_HasRoom(u32 count);
void PcGx_DrawBackgrounds(unsigned engine);
void PcGx_DrawObjects(unsigned engine, PcViewport viewport);
void PcGx_DrawBannerObjects(unsigned engine, PcViewport viewport);
void PcGx_DrawBackgroundsInViewport(unsigned engine, PcViewport viewport, unsigned source_width,
                                    unsigned source_height);
void PcGx_DrawBackgroundLayers(unsigned engine, PcViewport viewport, unsigned source_width, unsigned source_height,
                               unsigned layers);
void PcGx_DrawBackgroundRegion(unsigned engine, PcViewport viewport, SDL_FRect source, unsigned layers);
bool PcGxVideo_Init(PcVideo *video);
void PcGxVideo_Destroy(PcVideo *video);
void PcGxVideo_TargetSize(PcVideo *video, Uint32 *width, Uint32 *height);
bool PcGxVideo_Present(PcVideo *video, bool *presented);
// What the renderer did since it began, for measurements (POKEBW2_TEST_FRAME_TIMES prints it): frames presented,
// render passes begun, draw calls, bytes handed to the GPU, uploads of the port's own textures, and the processor
// time spent building each frame's commands (to the point they are handed over, no waiting in it).
typedef struct {
    Uint64 frames, passes, draws, uploadBytes, uiUploads, buildNanoseconds, vertices;
    // The game's own tick, and the port's drawing of it (PcBoot_Draw), counted by the host loop
    Uint64 ticks, tickNanoseconds, drawNanoseconds;
} PcGxVideoStats;
extern PcGxVideoStats PcGxVideoCounters;
bool PcGxVideo_Screenshot(PcVideo *video, const char *path);
#endif
