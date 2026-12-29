// What every build of the picture's fragment shaders reads: the memory pc/gx_frame.c sends, in the order it binds it,
// and how what is being drawn lies in the picture.
layout(set=2,binding=0,std430) readonly buffer TextureMemory { uint texels[]; };
layout(set=2,binding=1,std430) readonly buffer PaletteMemory { uint palettes[]; };
// One of the console's two 2D engines, as PcGxBackgroundState lays it out
struct Engine {
    uint layers[131072], palette[128], layerPalettes[8192];
    uint sprites[65536], spritePalette[128], spritePalettes[2048], oam[256];
    uint registers[32], display;
};
layout(set=2,binding=2,std430) readonly buffer EngineMemory { Engine engines[2]; };
struct RearPixel { uint color; float depth; };
layout(set=2,binding=3,std430) readonly buffer RearPlaneMemory { RearPixel rearPixels[]; };
layout(set=2,binding=4,std430) readonly buffer WideCaptureMemory { uint widePixels[]; };
layout(set=2,binding=5,std430) readonly buffer UiTextureMemory { uint uiTexels[]; };
// PcGxView, as SetView in pc/gx_frame.c fills it in
layout(set=3,binding=0) uniform View {
    // The rectangle of the picture that is drawn into: x, y, width, height
    vec4 place;
    // Its nearest and farthest depth, and 1 where something of the scene can lie behind the rear plane
    vec4 depths;
    // 0 for the picture, 1 for a capture of all of it, 2 for one of the 3D layer alone
    uint captureMode;
    // 1 while only what the edges of cut-outs cover in part is drawn, 2 while only what is solid of a picture with
    // shades of alpha is
    uint drawnPart;
    // 1 for the triangles of a battle's map
    uint worldMode;
    uint spriteFilter;
    // 1 while a film is shown: its frames are enlarged smoothly
    uint filmFilter;
    uint wideCaptureActive;
    uint wipeType;
    float wipeProgress;
    // The wide capture's width and height
    uvec4 captureSize;
};
layout(location=0) out vec4 outColor;

vec3 rgb(uint value) { return vec3(value & 31u, (value >> 5u) & 31u, (value >> 10u) & 31u) / 31.0; }
// The rear plane's pixel here: it has the console's 256 by 192, whatever is drawn into
RearPixel rearHere() {
    ivec2 at = clamp(ivec2((gl_FragCoord.xy - place.xy) / place.zw * vec2(256, 192)), ivec2(0), ivec2(255, 191));
    return rearPixels[at.y * 256 + at.x];
}
float sixteenths(uint value) { return float(min(value & 31u, 16u)) / 16.0; }
// A colour as the screen shows it: a plane of the engine can be on its way to white or black by itself, and then the
// whole screen can. A capture is taken before either.
vec3 shown(vec3 colour, uint engine, uint plane) {
    if (captureMode != 0u) return colour;
    uint effects = engines[engine].registers[20], master = engines[engine].registers[27];
    uint effect = (effects & (1u << plane)) != 0u ? (effects >> 6u) & 3u : 0u, way = master >> 14u;
    float own = sixteenths(engines[engine].registers[21]), all = sixteenths(master);
    if (effect == 2u) colour = mix(colour, vec3(1), own);
    else if (effect == 3u) colour *= 1.0 - own;
    return way == 1u ? mix(colour, vec3(1), all) : way == 2u ? colour * (1.0 - all) : colour;
}
