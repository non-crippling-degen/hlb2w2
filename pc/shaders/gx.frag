#version 450
layout(set=2,binding=0,std430) readonly buffer TextureMemory { uint texels[]; };
layout(set=2,binding=1,std430) readonly buffer PaletteMemory { uint palettes[]; };
struct BackgroundState {
    uint vram[131072];
    uint palette[128];
    uint extendedPalette[8192];
    uint object[65536];
    uint objectPalette[128];
    uint objectExtendedPalette[2048];
    uint oam[256];
    uint registers[32];
    uint display;
};
layout(set=2,binding=2,std430) readonly buffer BackgroundMemory { BackgroundState backgrounds[2]; };
struct RearPixel { uint color; float depth; };
layout(set=2,binding=3,std430) readonly buffer RearPlaneMemory { RearPixel rearPixels[]; };
layout(set=2,binding=4,std430) readonly buffer WideCaptureMemory { uint widePixels[]; };
layout(set=2,binding=5,std430) readonly buffer UiTextureMemory { uint uiTexels[]; };
#ifdef TEXTURE_DETAIL
// Enlarged copies of scenery's textures, each followed by its smaller versions (pc/texture_detail.c)
layout(set=2,binding=6,std430) readonly buffer DetailMemory { uint detailTexels[]; };
#endif
layout(location=0) in vec2 texcoord;
layout(location=1) in vec4 vertexColor;
layout(location=2) flat in uvec3 attributes;
layout(location=3) in vec3 worldPosition;
layout(location=0) out vec4 outColor;
layout(set=3, binding=0) uniform CaptureState {
    vec4 sceneRect;
    vec4 sceneDepth;
    uint captureMode;
    uint spriteFilter;
    uint wideCaptureActive;
    uint wipeType;
    float wipeProgress;
    // A battle's map: 1 for its triangles, 2 for the sky behind them
    uint worldMode;
    uint shadowCount;
    // 1 while only what the edges of cut-outs cover in part is drawn, 2 while only what is solid of a picture with
    // shades of alpha is
    uint drawnPart;
    vec4 skyColor;
    // How soft the shadows' edges are (0 to 1) and how dark they are
    vec4 shadowStyle;
    vec4 fogColor;
    vec4 fogRange;
    // A move's effect on the background: a colour, and how far the map goes toward it
    vec4 tintColor;
    // Where each Pokémon stands (x, the height of its ground, z) and its shadow's radius
    vec4 shadows[8];
    // The wide capture's width and height
    uvec4 captureSize;
    // The battle sky's clouds: how far round they have gone, in heights of the scene, and how much of them shows
    vec4 clouds;
    // The rest of that sky: how far right of the scene's middle the sun or the moon stands, in heights of the scene;
    // the hour (0 morning to 4 the dead of night); how much of the far hills shows; and 1 where there is such a sky
    vec4 heavens;
    // 1 while a film is shown: its frames are enlarged smoothly
    uint filmFilter;
};
#ifdef SCENE
// The field's fences, drawn anew, lie past the game's own textures and palettes (pc/field_fences.c)
bool redrawn = (attributes.z & 256u) != 0u;
uint textureWord(uint at) { return texels[redrawn ? at + 131072u : at & 131071u]; }
#else
const bool redrawn = false;
// The port's own pictures are read from memory of their own, so that drawing them never touches the game's textures.
bool uiTexture = false;
uint textureWord(uint at) { return uiTexture ? uiTexels[at & 131071u] : texels[at & 131071u]; }
#endif
vec3 rgb(uint value) { return vec3(value & 31u, (value >> 5u) & 31u, (value >> 10u) & 31u) / 31.0; }
vec3 palette(uint address) {
    if (address >= 98304u) return vec3(1,0,1);
    return rgb((palettes[(address >> 2u) + (redrawn ? 24576u : 0u)] >> ((address & 2u) * 8u)) & 65535u);
}
#ifndef SCENE
uint objectByte(uint engine, uint address) {
    address &= engine == 0u ? 262143u : 131071u;
    return (backgrounds[engine].object[address >> 2u] >> ((address & 3u) * 8u)) & 255u;
}
int objectMatrix(uint engine, uint entry) {
    return int(backgrounds[engine].oam[entry * 2u + 1u]) >> 16;
}
vec4 objectPixel(uint engine, uint descriptor, vec2 uv) {
    uint entry = descriptor & 127u;
    uint a01 = backgrounds[engine].oam[entry * 2u], a2 = backgrounds[engine].oam[entry * 2u + 1u] & 65535u;
    uint display = backgrounds[engine].display, mode = (a01 >> 10u) & 3u;
    int width = int((descriptor >> 8u) & 127u), height = int((descriptor >> 16u) & 127u);
    ivec2 p = ivec2(floor(uv));
    if ((a01 & 256u) != 0u) {
        uint matrix = ((a01 >> 25u) & 31u) * 4u;
        ivec2 center = ivec2(width, height) / ((a01 & 512u) != 0u ? 1 : 2);
        p -= center;
        p = ivec2((objectMatrix(engine, matrix) * p.x + objectMatrix(engine, matrix + 1u) * p.y) >> 8,
                  (objectMatrix(engine, matrix + 2u) * p.x + objectMatrix(engine, matrix + 3u) * p.y) >> 8);
        p += ivec2(width, height) / 2;
        if (p.x < 0 || p.y < 0 || p.x >= width || p.y >= height) return vec4(0);
    } else {
        if ((a01 & 268435456u) != 0u) p.x = width - 1 - p.x;
        if ((a01 & 536870912u) != 0u) p.y = height - 1 - p.y;
    }
    if (p.x < 0 || p.y < 0 || p.x >= width || p.y >= height) return vec4(0);
    uint name = a2 & 1023u, bank = a2 >> 12u;
    if (mode == 3u) {
        uint address;
        if ((display & 64u) != 0u) address = (name << (7u + ((display >> 22u) & 1u))) + uint(p.y * width + p.x) * 2u;
        else {
            uint stride = (display & 32u) != 0u ? 256u : 128u;
            address = ((name / (stride / 8u) * 8u + uint(p.y)) * stride + name % (stride / 8u) * 8u + uint(p.x)) * 2u;
        }
        uint value = objectByte(engine, address) | (objectByte(engine, address + 1u) << 8u);
        return vec4(rgb(value), (value & 32768u) != 0u && bank != 0u ? float(bank + 1u) / 16.0 : 0);
    }
    bool eightBit = (a01 & 8192u) != 0u;
    uint tileBytes = eightBit ? 64u : 32u;
    uint address;
    if ((display & 16u) != 0u)
        address = (name << (5u + ((display >> 20u) & 3u))) + uint(p.y / 8 * (width / 8) + p.x / 8) * tileBytes;
    else address = (eightBit ? name & ~1u : name) * 32u + uint(p.y / 8) * 1024u + uint(p.x / 8) * tileBytes;
    uint pixel = uint((p.y & 7) * 8 + (p.x & 7));
    uint value = objectByte(engine, address + (eightBit ? pixel : pixel / 2u));
    uint index = eightBit ? value : (value >> ((pixel & 1u) * 4u)) & 15u;
    if (index == 0u) return vec4(0);
    bool extended = eightBit && (display & 2147483648u) != 0u;
    uint paletteIndex = index + (extended ? bank * 256u : eightBit ? 0u : bank * 16u);
    uint color = extended ? backgrounds[engine].objectExtendedPalette[paletteIndex / 2u] : backgrounds[engine].objectPalette[paletteIndex / 2u];
    return vec4(rgb(color >> ((paletteIndex & 1u) * 16u)), 1);
}
#endif
int coordinate(int coord, int size, bool repeat, bool mirror) {
    if (!repeat) return clamp(coord, 0, size - 1);
    int wrapped = coord & (size - 1);
    return mirror && (coord & size) != 0 ? size - 1 - wrapped : wrapped;
}
// The polygon's texture, whose fields every texel needs: base is where it begins, in words
uint param = attributes.x, format = (param >> 26u) & 7u, base = (param & 65535u) * 2u;
uint texelBits = format == 2u ? 2u : format == 3u ? 4u : format == 7u ? 16u : 8u, texelMask = (1u << texelBits) - 1u;
ivec2 textureSize = ivec2(8 << ((param >> 20u) & 7u), 8 << ((param >> 23u) & 7u));
// The upper half of the word is texture_detail.c's
uint palbase = (attributes.y & 65535u) * (format == 2u ? 8u : 16u);
// Where a texel of it is, repeated or held at the sides as the polygon asks
int texelColumn(int x) { return coordinate(x, textureSize.x, (param & 65536u) != 0u, (param & 262144u) != 0u); }
int texelRow(int y) { return coordinate(y, textureSize.y, (param & 131072u) != 0u, (param & 524288u) != 0u); }
// What the texture's memory holds for a texel, in one or two reads: its colour's index with, above it, how opaque it is
// or its block's control word; or, without a palette, the colour itself
uint texelValue(int column, int row) {
    uint x = uint(column), y = uint(row), width = uint(textureSize.x);
    if (format == 5u) {
        uint at = base + (y >> 2u) * (width >> 2u) + (x >> 2u);
        uint control = textureWord(32768u + ((at & 32767u) >> 1u) + ((at & 65536u) >> 2u)) >> ((at & 1u) * 16u);
        return ((textureWord(at) >> ((y & 3u) * 8u + (x & 3u) * 2u)) & 3u) | ((control & 65535u) << 2u);
    }
    uint bit = (y * width + x) * texelBits;
    return (textureWord(base + (bit >> 5u)) >> (bit & 31u)) & texelMask;
}
float valueAlpha(uint value) {
    if (format == 1u) return float(value >> 5u) / 7.0;
    if (format == 6u) return float(value >> 3u) / 31.0;
    if (format == 5u) return (value & 3u) == 3u && value >> 17u == 0u ? 0.0 : 1.0;
    if (format == 7u) return float(value >> 15u);
    return value == 0u && (param & 536870912u) != 0u ? 0.0 : 1.0;
}
vec3 valueColour(uint value) {
    if (format == 7u) return rgb(value);
    if (format == 5u) {
        uint index = value & 3u, mode = value >> 16u, colors = palbase + ((value >> 2u) & 16383u) * 4u;
        if (index < 2u || (mode & 1u) == 0u || (mode == 1u && index == 3u)) return palette(colors + index * 2u);
        vec3 c0 = palette(colors), c1 = palette(colors + 2u);
        return mode == 1u ? (c0 + c1) * 0.5 : index == 2u ? (c0 * 5 + c1 * 3) / 8 : (c0 * 3 + c1 * 5) / 8;
    }
    return palette(palbase + (format == 1u ? value & 31u : format == 6u ? value & 7u : value) * 2u);
}
vec4 texel(ivec2 at) {
    if (format == 0u) return vec4(1);
    uint value = texelValue(texelColumn(at.x), texelRow(at.y));
    return vec4(valueColour(value), valueAlpha(value));
}
#ifdef SCENE
// A texture on a surface seen at a slant. Its texels stay the flat squares they are, and only the pixel that a border
// between two of them crosses is mixed from both: taken from one side, such borders ran in steps and crawled as the
// camera moved. A cut-out's outline (a fence, leaves) goes round the squares of its texels, so that no corner of one is
// cut off, and cover is how much of the pixel lies over the opaque ones. Opacity that comes in grades passes evenly
// from one texel to the next where they are of one colour (shadows, light), and only there: a drawing in several keeps
// its squares, and so does a step from solid to nothing.
// across and down are how far the texture moves in one pixel to the right and one down.
vec4 sceneTexel(vec2 across, vec2 down, out float cover) {
    vec2 from = floor(texcoord - 0.5), part = texcoord - 0.5 - from;
    ivec2 corner = ivec2(from), last = corner + 1;
    // Of the four texels round the pixel's middle, whether its own is the right one and the lower one
    bvec2 far = equal(ivec2(floor(texcoord)), last);
    // How much of the pixel lies over the border to the next texel, sideways and up or down
    vec2 width = clamp(sqrt(across * across + down * down), 1e-5, 1.0);
    vec2 over = clamp(0.5 - abs(part - 0.5) / width, 0.0, 0.5);
    // Where a texture begins again its other side is not what lies next to it when the polygon ends there
    bool endX = (param & 327680u) == 65536u && (last.x & (textureSize.x - 1)) == 0;
    bool endY = (param & 655360u) == 131072u && (last.y & (textureSize.y - 1)) == 0;
    if (endX) over.x = 0.0;
    if (endY) over.y = 0.0;
    // How much of the pixel lies over the right column of the four and over their lower row
    vec2 weight = mix(over, 1.0 - over, vec2(far));
    // At a corner, the nearer of the two: one more texel is read and not three
    bvec2 beside = over.x >= over.y ? bvec2(!far.x, far.y) : bvec2(far.x, !far.y);
    float share = max(over.x, over.y);
    cover = 1.0;
#ifndef SOLID
    if (format >= 2u && format <= 4u && (param & 536870912u) == 0u)
#endif
    {
        vec3 colour = valueColour(texelValue(texelColumn(far.x ? last.x : corner.x), texelRow(far.y ? last.y : corner.y)));
        if (share > 0.0)
            colour = mix(colour, valueColour(texelValue(texelColumn(beside.x ? last.x : corner.x), texelRow(beside.y ? last.y : corner.y))), share);
        return vec4(colour, 1);
    }
#ifndef SOLID
    // In the order of the texels: the corner and the next to the right, then the two below them
    vec4 area = vec4((1.0 - weight.x) * (1.0 - weight.y), weight.x * (1.0 - weight.y), (1.0 - weight.x) * weight.y, weight.x * weight.y);
    vec4 even = vec4((1.0 - part.x) * (1.0 - part.y), part.x * (1.0 - part.y), (1.0 - part.x) * part.y, part.x * part.y);
    int left = texelColumn(corner.x), right = texelColumn(last.x), top = texelRow(corner.y), bottom = texelRow(last.y);
    uvec4 values;
    if (format == 5u) {
        values = uvec4(texelValue(left, top), texelValue(right, top), texelValue(left, bottom), texelValue(right, bottom));
    } else {
        // As texelValue does it, for the four at once
        uvec4 bit = (uvec4(top, top, bottom, bottom) * uint(textureSize.x) + uvec4(left, right, left, right)) * texelBits;
        uvec4 at = base + (bit >> 5u);
        values = (uvec4(textureWord(at.x), textureWord(at.y), textureWord(at.z), textureWord(at.w)) >> (bit & 31u)) & texelMask;
    }
    vec4 each = vec4(valueAlpha(values.x), valueAlpha(values.y), valueAlpha(values.z), valueAlpha(values.w)), alpha = each;
    uint own = (far.x ? 1u : 0u) + (far.y ? 2u : 0u), next = (beside.x ? 1u : 0u) + (beside.y ? 2u : 0u);
#ifndef CUT_OUT
    if (format == 1u || format == 6u) {
        if (endX) alpha = far.x ? alpha.yyww : alpha.xxzz;
        if (endY) alpha = far.y ? alpha.zwzw : alpha.xyxy;
        float most = max(max(alpha.x, alpha.y), max(alpha.z, alpha.w)), least = min(min(alpha.x, alpha.y), min(alpha.z, alpha.w));
        if (most <= 0.0) return vec4(0);
        // Within a shade only the colours can differ
        if (each == each.yzwx) {
            vec3 colour = valueColour(values[own]);
            return vec4(share > 0.0 ? mix(colour, valueColour(values[next]), share) : colour, most);
        }
        vec4 a = vec4(valueColour(values.x), each.x), b = vec4(valueColour(values.y), each.y);
        vec4 c = vec4(valueColour(values.z), each.z), d = vec4(valueColour(values.w), each.w);
        vec4 here = far.y ? far.x ? d : c : far.x ? b : a, other = beside.y ? beside.x ? d : c : beside.x ? b : a;
        float both = mix(here.a, other.a, share), drawn = dot(alpha, area), evenly = dot(alpha, even);
        vec3 colour = both > 0.0 ? mix(here.rgb * here.a, other.rgb * other.a, share) / both :
                      (a.rgb * a.a * even.x + b.rgb * b.a * even.y + c.rgb * c.a * even.z + d.rgb * d.a * even.w) / max(dot(each, even), 1e-5);
        // From solid to nothing in one step is an outline too, and not a shade
        evenly = mix(evenly, drawn, smoothstep(0.75, 0.95, most) * (1.0 - smoothstep(0.1, 0.3, least)));
        // Texels with nothing in them have no colour to compare
        vec3 apart = max(max(abs(a.rgb - d.rgb) * sign(a.a * d.a), abs(b.rgb - c.rgb) * sign(b.a * c.a)),
                         max(abs(a.rgb - b.rgb) * sign(a.a * b.a), abs(c.rgb - d.rgb) * sign(c.a * d.a)));
        apart = max(apart, max(abs(a.rgb - c.rgb) * sign(a.a * c.a), abs(b.rgb - d.rgb) * sign(b.a * d.a)));
        return vec4(colour, mix(evenly, drawn, smoothstep(0.1, 0.25, max(apart.r, max(apart.g, apart.b)))));
    }
#endif
    if (alpha != vec4(1)) {
        cover = dot(alpha, area);
        // Less than a step of colour from all or nothing is that: a sum of shares need not come out at 1 exactly
        if (cover < 0.004) return vec4(0);
        if (cover > 0.996) cover = 1.0;
        // Outside the drawing's own texels the nearest of them gives the colour
        vec4 near = alpha * (area + 0.001);
        bvec4 best = greaterThanEqual(near, vec4(max(max(near.x, near.y), max(near.z, near.w))));
        uint nearest = best.x ? 0u : best.y ? 1u : best.z ? 2u : 3u;
        if (alpha[next] == 0.0 || nearest != own) share = 0.0;
        own = nearest;
    }
    if (drawnPart == 1u && cover >= 1.0) return vec4(0);
    vec3 colour = valueColour(values[own]);
    if (share > 0.0) colour = mix(colour, valueColour(values[next]), share);
    return vec4(colour, 1);
#endif
}
#endif
#ifdef TEXTURE_DETAIL
// One version of a copy, blended between its four nearest texels
vec4 detailVersion(uint start, int level, vec2 uv, ivec2 size, uint param) {
    for (int i = 0; i < level; i++) {
        start += uint(size.x * size.y);
        size = max(size >> 1, ivec2(1));
    }
    vec2 at = uv / exp2(float(level)) - 0.5, weight = fract(at);
    int x0 = coordinate(int(floor(at.x)), size.x, (param & 65536u) != 0u, (param & 262144u) != 0u);
    int x1 = coordinate(int(floor(at.x + 1.0)), size.x, (param & 65536u) != 0u, (param & 262144u) != 0u);
    int y0 = coordinate(int(floor(at.y)), size.y, (param & 131072u) != 0u, (param & 524288u) != 0u) * size.x;
    int y1 = coordinate(int(floor(at.y + 1.0)), size.y, (param & 131072u) != 0u, (param & 524288u) != 0u) * size.x;
    return mix(mix(unpackUnorm4x8(detailTexels[start + uint(y0 + x0)]), unpackUnorm4x8(detailTexels[start + uint(y0 + x1)]), weight.x),
               mix(unpackUnorm4x8(detailTexels[start + uint(y1 + x0)]), unpackUnorm4x8(detailTexels[start + uint(y1 + x1)]), weight.x), weight.y);
}
// A pixel covers a long thin piece of ground seen at a slant: up to four samples along it, each of the version whose
// texels are as wide as the piece
vec4 detailPixel(uint block, ivec2 size, uint param) {
    size *= 4;
    vec2 uv = texcoord * 4.0, along = dFdx(texcoord) * 4.0, across = dFdy(texcoord) * 4.0;
    if (dot(along, along) < dot(across, across)) { vec2 swap = along; along = across; across = swap; }
    float longest = length(along), shortest = max(length(across), longest * 0.25);
    int samples = longest > 1.0 ? int(clamp(ceil(longest / max(shortest, 1.0)), 1.0, 4.0)) : 1;
    float level = clamp(log2(max(longest / float(samples), 1.0)), 0.0, log2(float(max(size.x, size.y))));
    int first = int(level);
    vec4 sum = vec4(0);
    for (int i = 0; i < samples; i++) {
        vec2 at = uv + along * ((float(i) + 0.5) / float(samples) - 0.5);
        vec4 near = detailVersion(block * 1024u, first, at, size, param);
        if (level > float(first)) near = mix(near, detailVersion(block * 1024u, first + 1, at, size, param), level - float(first));
        sum += near;
    }
    return sum / float(samples);
}
#endif
#ifndef SCENE
uint bgByte(uint engine, uint address) {
    address &= engine == 0u ? 524287u : 131071u;
    return (backgrounds[engine].vram[address >> 2u] >> ((address & 3u) * 8u)) & 255u;
}
uint bgHalf(uint engine, uint address) { return bgByte(engine, address) | (bgByte(engine, address + 1u) << 8u); }
vec4 wideCapturedBackground(vec2 uv) {
    uint ab = backgrounds[0].registers[8], cd = backgrounds[0].registers[9];
    int a = int(ab << 16u) >> 16, b = int(ab) >> 16;
    int c = int(cd << 16u) >> 16, d = int(cd) >> 16;
    int x = int(backgrounds[0].registers[10] << 4u) >> 4;
    int y = int(backgrounds[0].registers[11] << 4u) >> 4;
    vec2 ds = (uv - vec2(48, 0)) / 1.125;
    vec2 source = vec2(x + a * ds.x + b * ds.y, y + c * ds.x + d * ds.y) * (1.125 / 256.0) + vec2(48, 0);
    // The capture has the canvas in its middle and what the window showed round it
    ivec2 size = ivec2(captureSize.xy);
    ivec2 p = ivec2(floor(source + vec2(size - ivec2(384, 216)) * 0.5));
    if (p.x < 0 || p.y < 0 || p.x >= size.x || p.y >= size.y) return vec4(0);
    uint pixel = widePixels[p.y * size.x + p.x];
    return vec4(vec3(pixel & 255u, (pixel >> 8u) & 255u, (pixel >> 16u) & 255u) / 255.0, vertexColor.a);
}
// One pixel of the picture a background layer shows, at p of it
vec4 layerPixel(uint engine, uint layer, uint control, uint charBase, uint screenBase, bool affine, bool extended, ivec2 p, int width) {
    uint display = backgrounds[engine].display;
    bool bitmap = extended && (control & 128u) != 0u;
    uint index, paletteBank = 0u;
    // Bit 7 selects 256 colours on a text layer and a bitmap on an extended one, whose tiles always have 256.
    bool extendedPalette = !affine && !bitmap && (extended || (control & 128u) != 0u) && (display & 1073741824u) != 0u;
    if (bitmap) {
        uint offset = uint(p.y * width + p.x);
        if ((control & 4u) != 0u) {
            uint value = bgHalf(engine, screenBase + offset * 2u);
            return vec4(rgb(value), (value & 32768u) != 0u ? 1 : 0);
        }
        index = bgByte(engine, screenBase + offset);
    } else if (affine) {
        uint tile = bgByte(engine, screenBase + uint((p.y / 8) * (width / 8) + p.x / 8));
        index = bgByte(engine, charBase + tile * 64u + uint((p.y & 7) * 8 + (p.x & 7)));
    } else {
        uint mapIndex = extended ? uint((p.y / 8) * (width / 8) + p.x / 8) :
            uint(((p.y / 256) * (width / 256) + p.x / 256) * 1024 + ((p.y / 8) & 31) * 32 + ((p.x / 8) & 31));
        uint tile = bgHalf(engine, screenBase + mapIndex * 2u);
        ivec2 pixel = p & 7;
        if ((tile & 1024u) != 0u) pixel.x = 7 - pixel.x;
        if ((tile & 2048u) != 0u) pixel.y = 7 - pixel.y;
        bool eightBit = extended || (control & 128u) != 0u;
        uint offset = uint(pixel.y * 8 + pixel.x);
        uint value = bgByte(engine, charBase + (tile & 1023u) * (eightBit ? 64u : 32u) + (eightBit ? offset : offset / 2u));
        index = eightBit ? value : (value >> ((offset & 1u) * 4u)) & 15u;
        paletteBank = eightBit ? (extendedPalette ? (tile >> 12u) * 256u : 0u) : (tile >> 12u) * 16u;
    }
    if (index == 0u) return vec4(0);
    uint entry = paletteBank + index, color;
    if (extendedPalette) {
        uint slot = layer < 2u && (control & 8192u) != 0u ? layer + 2u : layer;
        entry += slot * 4096u;
        color = backgrounds[engine].extendedPalette[entry / 2u] >> ((entry & 1u) * 16u);
    } else color = backgrounds[engine].palette[entry / 2u] >> ((entry & 1u) * 16u);
    return vec4(rgb(color), 1);
}
// What the filter enlarges: a background layer, or a sprite (layer is then its descriptor)
struct Picture {
    bool sprite;
    uint engine, layer, control, charBase, screenBase;
    bool affine, extended;
    ivec2 size;
};
vec4 pictureTexel(Picture of, ivec2 p) {
    if (of.sprite) return objectPixel(of.engine, of.layer, vec2(p) + 0.5);
    vec4 texel = layerPixel(of.engine, of.layer, of.control, of.charBase, of.screenBase, of.affine, of.extended, p, of.size.x);
    // In a call the caller (BG2) stands before a backdrop of the same kind (BG3): the two are filtered as the one
    // picture they make, or the filter would draw a rough edge round the caller
    if (texel.a == 0.0 && of.layer == 2u && (attributes.z & 512u) != 0u) {
        uint control = backgrounds[of.engine].registers[3] >> 16u, display = backgrounds[of.engine].display;
        uint charBase = ((control >> 2u) & 15u) * 16384u, screenBase = ((control >> 8u) & 31u) * 2048u;
        if (of.engine == 0u) {
            charBase += ((display >> 24u) & 7u) * 65536u;
            screenBase += ((display >> 27u) & 7u) * 65536u;
        }
        texel = layerPixel(of.engine, 3u, control, charBase, screenBase, false, true, p, of.size.x);
        // Marked as not the layer's own: filmPixel draws nothing where only the backdrop is near
        texel.a *= 0.5;
    }
    return texel;
}
// A film's frames are footage of 256 by 192, shown many times that size. Each pixel of the window is made from the
// sixteen of the frame round it, by weights that keep edges sharp (Catmull-Rom's), and held between the four nearest
// so that no edge gets a halo. A pixel the frame doesn't have counts for nothing. The picture is then sharpened: what it
// has over a soft copy of itself, made from the same sixteen (a B-spline's weights), is added to it again. A call's
// pictures are footage too, and are read through it the same way: pixels outside first and last are not the picture's.
const float FILM_SHARPENING = 1.0;
vec4 filmPixel(Picture of, vec2 source, ivec2 first, ivec2 last, bool repeat) {
    vec2 at = source - 0.5, f = fract(at);
    ivec2 origin = ivec2(floor(at));
    vec2 w[4] = vec2[4](f * (-0.5 + f * (1.0 - 0.5 * f)), 1.0 + f * f * (-2.5 + 1.5 * f),
                        f * (0.5 + f * (2.0 - 1.5 * f)), f * f * (-0.5 + 0.5 * f));
    vec2 g = 1.0 - f;
    vec2 soft[4] = vec2[4](g * g * g / 6.0, (4.0 + f * f * (3.0 * f - 6.0)) / 6.0,
                           (4.0 + g * g * (3.0 * g - 6.0)) / 6.0, f * f * f / 6.0);
    vec4 sum = vec4(0), softSum = vec4(0);
    vec3 least = vec3(1), most = vec3(0);
    float own = 0.0;
    for (int row = 0; row < 4; row++)
        for (int column = 0; column < 4; column++) {
            ivec2 p = origin + ivec2(column, row) - 1;
            if (repeat) p &= of.size - 1;
            else if (any(lessThan(p, first)) || any(greaterThan(p, last))) continue;
            vec4 texel = pictureTexel(of, p);
            if (texel.a == 0.0) continue;
            vec3 colour = texel.rgb;
            sum += vec4(colour, 1) * w[column].x * w[row].y;
            softSum += vec4(colour, 1) * soft[column].x * soft[row].y;
            if (row == 1 || row == 2) if (column == 1 || column == 2) {
                least = min(least, colour);
                most = max(most, colour);
                own = max(own, texel.a);
            }
        }
    // Away from the caller its own layer is left open, for the backdrop's and the sprites that drift behind the caller
    if (sum.a <= 0.25 || (!of.sprite && own < 1.0)) return vec4(0);
    vec3 sharp = sum.rgb / sum.a;
    sharp += (sharp - softSum.rgb / softSum.a) * FILM_SHARPENING;
    return vec4(clamp(sharp, least, most), 1);
}
vec4 backgroundPixel(uint engine, uint layer) {
    if (wideCaptureActive != 0u && engine == 0u && layer == 2u) return wideCapturedBackground(texcoord);
    if (layer == 4u) return vec4(rgb(backgrounds[engine].palette[0] & 65535u), 1);
    uint display = backgrounds[engine].display;
    uint control = (backgrounds[engine].registers[2u + layer / 2u] >> ((layer & 1u) * 16u)) & 65535u;
    uint mode = display & 7u, size = control >> 14u;
    bool affine = layer == 2u ? mode == 2u || mode == 4u : layer == 3u && (mode == 1u || mode == 2u);
    bool extended = layer == 2u ? mode == 5u : layer == 3u && mode >= 3u && mode <= 5u;
    bool bitmap = extended && (control & 128u) != 0u;
    uint charBase = ((control >> 2u) & 15u) * 16384u;
    uint screenBase = ((control >> 8u) & 31u) * (bitmap ? 16384u : 2048u);
    if (engine == 0u && !bitmap) {
        charBase += ((display >> 24u) & 7u) * 65536u;
        screenBase += ((display >> 27u) & 7u) * 65536u;
    }
    ivec2 p = ivec2(floor(texcoord));
    vec2 source = texcoord;
    int width, height;
    if (affine || extended) {
        uint base = layer == 2u ? 8u : 12u;
        uint ab = backgrounds[engine].registers[base], cd = backgrounds[engine].registers[base + 1u];
        int a = int(ab << 16u) >> 16, b = int(ab) >> 16;
        int c = int(cd << 16u) >> 16, d = int(cd) >> 16;
        int x = int(backgrounds[engine].registers[base + 2u] << 4u) >> 4;
        int y = int(backgrounds[engine].registers[base + 3u] << 4u) >> 4;
        source = (vec2(x, y) + vec2(a, c) * texcoord.x + vec2(b, d) * texcoord.y) / 256.0;
        p = ivec2((x + a * p.x + b * p.y) >> 8, (y + c * p.x + d * p.y) >> 8);
        width = bitmap ? (size == 0u ? 128 : size == 3u ? 512 : 256) : 128 << size;
        height = bitmap ? (size == 0u ? 128 : size >= 2u ? 512 : 256) : width;
        if ((control & 8192u) == 0u && (p.x < 0 || p.y < 0 || p.x >= width || p.y >= height)) return vec4(0);
    } else {
        uint scroll = backgrounds[engine].registers[4u + layer];
        p += ivec2(scroll & 511u, (scroll >> 16u) & 511u);
        width = (size & 1u) != 0u ? 512 : 256;
        height = (size & 2u) != 0u ? 512 : 256;
    }
    p &= ivec2(width - 1, height - 1);
    Picture picture = Picture(false, engine, layer, control, charBase, screenBase, affine, extended, ivec2(width, height));
    // Footage is a direct-colour bitmap while a film is shown, and the layers of a quad marked as footage
    bool repeat = (control & 8192u) != 0u;
    if ((attributes.z & 512u) != 0u) {
        // The callers of a call share their layers, each a cell of them: nothing is read from the next one's
        ivec2 cell = ivec2(128, (attributes.z & 1024u) != 0u ? 96 : 192), low = ivec2(floor(source)) / cell * cell;
        return filmPixel(picture, source, low, low + cell - 1, false);
    }
    if (filmFilter != 0u && bitmap && (control & 4u) != 0u) return filmPixel(picture, source, ivec2(0), picture.size - 1, repeat);
    return layerPixel(engine, layer, control, charBase, screenBase, affine, extended, p, width);
}
#endif
vec3 applyBrightness(vec3 color, uint engine, uint plane) {
    if (captureMode != 0u) return color;
    uint blend = backgrounds[engine].registers[20] & 65535u;
    if ((blend & (1u << plane)) != 0u) {
        float factor = float(min(backgrounds[engine].registers[21] & 31u, 16u)) / 16.0;
        uint effect = (blend >> 6u) & 3u;
        if (effect == 2u) color = mix(color, vec3(1), factor);
        if (effect == 3u) color *= 1.0 - factor;
    }
    uint brightness = backgrounds[engine].registers[27];
    float amount = float(min(brightness & 31u, 16u)) / 16.0;
    if ((brightness >> 14u) == 1u) return mix(color, vec3(1), amount);
    if ((brightness >> 14u) == 2u) return color * (1.0 - amount);
    return color;
}
#ifndef SCENE
float chance(float cell, float purpose) { return fract(sin(cell * 127.1 + purpose * 311.7) * 43758.5453); }
// One row of clouds, a cloud to a cell: heaps of round puffs with a flat foot. p is in the sky's pixels, right along
// the horizon and up from it. 0 is clear sky, 1 a cloud's shaded side, 2 its body and 3 its lit edge.
int cloudRow(vec2 p, float cellWidth, float foot, float size, float row) {
    int tone = 0;
    float cell = floor(p.x / cellWidth);
    for (float c = cell - 1.0; c <= cell + 1.0; c++) {
        if (chance(c, row) < 0.25) continue;
        float grown = size * mix(0.65, 1.15, chance(c, row + 1.0));
        vec2 at = p - vec2((c + mix(0.3, 0.7, chance(c, row + 2.0))) * cellWidth, foot + floor(size * 0.8 * chance(c, row + 3.0)));
        if (at.y < 0.0 || at.y > grown * 2.0 || abs(at.x) > grown * 3.2) continue;
        for (float i = 0.0; i < 7.0; i++) {
            // The middle puffs are the tallest
            float along = i / 3.0 - 1.0, radius = grown * (1.0 - 0.62 * abs(along)) * mix(0.75, 1.1, chance(c * 7.0 + i, row + 4.0));
            vec2 off = at - vec2(along * grown * 2.3, radius * 0.35);
            float away = length(off);
            if (away >= radius) continue;
            float light = dot(off, vec2(-0.45, 0.89)) / radius;
            int lit = light > 0.62 ? 3 : light > -0.05 ? 2 : 1;
            tone = max(tone, at.y < grown * 0.22 ? 1 : lit);
        }
    }
    return tone;
}
#endif
#ifndef SCENE
void main() {
    uint poly = attributes.z;
    if (worldMode == 2u) {
        // The sky is lighter toward the horizon
        float height = clamp((gl_FragCoord.y - sceneRect.y) / sceneRect.w, 0.0, 1.0);
        vec3 sky = mix(skyColor.rgb, mix(skyColor.rgb, vec3(1), 0.35), height * height);
        if (skyColor.a > 0.0) {
            // Out of doors: the sky pales down to the horizon (skyColor.a, as a share of the scene's height), and
            // under it the ground past the map lies in haze, a little darker the nearer it is
            // Where the field has fog the far ground goes into its colour, so the horizon is that colour too
            vec3 pale = fogColor.a > 0.0 ? fogColor.rgb : mix(skyColor.rgb, vec3(1), 0.45);
            if (height < skyColor.a) {
                float t = height / skyColor.a;
                sky = fogColor.a > 0.0 ? mix(mix(skyColor.rgb, pale, 0.45), pale, t) : mix(skyColor.rgb, pale, t * t * t);
                // In the game's own pixels, 216 to the scene's height
                float across = (gl_FragCoord.x - sceneRect.x) / sceneRect.w;
                vec2 at = floor(vec2(across + clouds.x, skyColor.a - height) * 216.0);
                // The sky as a cloud covers it: stars, the sun and the moon are behind the clouds
                vec3 bare = sky;
                if (clouds.y > 0.0 && heavens.w > 0.0) {
                    // Stars by night, fewer toward the horizon; then the sun or the moon
                    vec3 mixed = fract(mod(at, 1024.0).xyx * 0.1031);
                    mixed += dot(mixed, mixed.yzx + 33.33);
                    float star = fract((mixed.x + mixed.y) * mixed.z);
                    if (heavens.y >= 3.0 && star > 0.9935 && at.y > 6.0 + 40.0 * fract(star * 91.0))
                        sky = mix(sky, vec3(1), 0.35 + 0.6 * fract(star * 57.0));
                    // The sun is low and large at evening, and the moon a crescent
                    bool moon = heavens.y >= 3.0, low = heavens.y == 2.0;
                    float radius = low ? 9.0 : moon ? 6.0 : 7.0;
                    vec2 from = vec2(floor((across - sceneRect.z / sceneRect.w * 0.5 - heavens.x) * 216.0),
                                     at.y - (low ? 13.0 : heavens.y == 0.0 ? 24.0 : 44.0)) + 0.5;
                    float away = length(from);
                    vec3 body = moon ? vec3(0.93, 0.94, 0.86) : low ? vec3(1.0, 0.86, 0.55) : vec3(1.0, 0.97, 0.80);
                    if (away < radius && !(moon && length(from - vec2(3.0, 1.5)) < radius))
                        sky = body;
                    else if (!moon)
                        // Its glow, in three steps
                        sky = mix(sky, body, 0.14 * floor(clamp(1.0 - (away - radius) / 26.0, 0.0, 1.0) * 3.99));
                }
                if (clouds.y > 0.0) {
                    // The far row is lower, smaller and paler
                    int near = cloudRow(at, 150.0, 30.0, 15.0, 0.0), far = near != 0 ? 0 : cloudRow(at, 64.0, 7.0, 5.0, 9.0);
                    // White by day, and by night little lighter than the sky
                    float light = max(skyColor.r, max(skyColor.g, skyColor.b));
                    float tone = near != 0 ? float(near) / 3.0 : far != 0 ? 0.3 + float(far) * 0.1 : 0.0;
                    sky = mix(tone > 0.0 ? bare : sky, vec3(1), tone * light * 0.95 * clouds.y);
                }
                if (heavens.z > 0.0) {
                    // Hills along the horizon where the land goes on: a far ridge, and a nearer, darker and lower one
                    float far = 7.0 + 4.0 * sin(at.x * 0.021 + 1.0) + 2.0 * sin(at.x * 0.057) + sin(at.x * 0.13 + 2.0);
                    float near = 3.0 + 2.5 * sin(at.x * 0.034 + 4.0) + 1.5 * sin(at.x * 0.083 + 0.5);
                    float veil = fogColor.a > 0.0 ? 0.5 : 0.0;
                    if (at.y < floor(near * heavens.z))
                        sky = mix(pale * vec3(0.60, 0.74, 0.76), pale, veil);
                    else if (at.y < floor(far * heavens.z))
                        sky = mix(pale * vec3(0.78, 0.86, 0.94), pale, veil);
                }
            } else {
                float t = clamp((height - skyColor.a) / max(1.0 - skyColor.a, 0.001), 0.0, 1.0);
                sky = fogColor.a > 0.0 ? pale : mix(pale * 0.90, pale * 0.66, sqrt(t));
            }
        }
        outColor = vec4(applyBrightness(mix(sky, tintColor.rgb, tintColor.a), 0u, 0u), 1);
        return;
    }
    if ((poly & 10485760u) == 10485760u) {
        float edge = clamp(wipeProgress, 0.0, 1.0);
        bool covered = false;
        if (wipeType == 2u || wipeType == 3u) covered = texcoord.y < (wipeType == 2u ? edge : 1.0 - edge);
        if (wipeType == 4u || wipeType == 5u) covered = texcoord.y > (wipeType == 4u ? 1.0 - edge : edge);
        if (wipeType == 6u || wipeType == 7u) covered = texcoord.x < (wipeType == 6u ? edge : 1.0 - edge);
        if (wipeType == 10u || wipeType == 11u) covered = texcoord.x > (wipeType == 10u ? 1.0 - edge : edge);
        if (wipeType == 8u || wipeType == 9u) {
            vec2 offset = (texcoord - vec2(0.5)) * vec2(384, 216);
            covered = length(offset) > (wipeType == 8u ? 1.0 - edge : edge) * 288.0;
        }
        if (!covered) discard;
        outColor = vec4(0, 0, 0, 1);
        return;
    }
    if ((poly & 1073741824u) != 0u) {
        if (captureMode == 2u) discard;
        outColor = objectPixel(attributes.y, param, texcoord);
        if ((poly & 512u) != 0u) {
            // A sprite that is part of a call's picture (eyes, a mouth)
            ivec2 size = ivec2((param >> 8u) & 127u, (param >> 16u) & 127u);
            outColor = filmPixel(Picture(true, attributes.y, param, 0u, 0u, 0u, false, false, size), texcoord, ivec2(0), size - 1, false);
        } else if (spriteFilter != 0u && captureMode == 0u) {
            vec2 origin = floor(texcoord - 0.5) + 0.5, weight = fract(texcoord - 0.5);
            vec4 a = objectPixel(attributes.y, param, origin);
            vec4 b = objectPixel(attributes.y, param, origin + vec2(1, 0));
            vec4 c = objectPixel(attributes.y, param, origin + vec2(0, 1));
            vec4 d = objectPixel(attributes.y, param, origin + vec2(1, 1));
            a.rgb *= a.a; b.rgb *= b.a; c.rgb *= c.a; d.rgb *= d.a;
            outColor = mix(mix(a, b, weight.x), mix(c, d, weight.x), weight.y);
            if (outColor.a > 0) outColor.rgb /= outColor.a;
        }
        if (outColor.a == 0) discard;
        outColor.rgb = applyBrightness(outColor.rgb, attributes.y, 4u);
        return;
    }
    if ((poly & 2147483648u) != 0u) {
        if (captureMode == 2u) discard;
        outColor = backgroundPixel(attributes.y, param);
        if (outColor.a == 0) discard;
        outColor.rgb = applyBrightness(outColor.rgb, attributes.y, param == 4u ? 5u : param);
        return;
    }
    if ((poly & 4194304u) != 0u) {
        ivec2 pixel = clamp(ivec2((gl_FragCoord.xy - sceneRect.xy) / sceneRect.zw * vec2(256, 192)), ivec2(0), ivec2(255, 191));
        uint color = rearPixels[pixel.y * 256 + pixel.x].color;
        outColor = vec4(applyBrightness(rgb(color), 0u, 0u), float((color >> 16u) & 31u) / 31.0);
        return;
    }
    // The port's own pictures, and what of the game's stands among them
    if ((poly & (gl_FrontFacing ? 128u : 64u)) == 0u) discard;
    // A letter's row or column whose edge falls on the middle of a pixel is taken from the same side every time:
    // left to the interpolation it depended on where in the atlas the letter had been put
    // (by a fiftieth of a pixel, so that a plain panel, one texel drawn wide, keeps its last column)
    bool picture = (poly & 256u) != 0u;
    uiTexture = picture;
    vec2 pixelStep = abs(dFdx(texcoord)) + abs(dFdy(texcoord));
    vec4 tex = texel(ivec2(floor(picture ? texcoord + 0.02 * pixelStep : texcoord)));
    outColor = ((poly >> 4u) & 3u) == 1u ? vec4(mix(vertexColor.rgb, tex.rgb, tex.a), vertexColor.a) : tex * vertexColor;
    if (outColor.a <= 0) discard;
}
#else
void main() {
    uint poly = attributes.z;
    vec2 across = dFdx(texcoord), down = dFdy(texcoord);
    // A picture that faces the camera squarely (a character, a 2D piece) keeps every pixel of its drawing as it is
    bool facing = fwidth(gl_FragCoord.w) <= 1e-6 * gl_FragCoord.w;
#ifdef DISTANCE_DEPTH
    gl_FragDepth = gl_FragCoord.z;
#endif
    // Where the game swaps its buffers in W mode, the console depth tests by the distance from the camera and not by
    // the projected Z, which spends nearly all of its steps close to the camera: it does so on screens whose surfaces
    // lie close together further off, such as the first partner's case, where the button on each Poké Ball would
    // otherwise tear. The scene has only a thin slice of the depth buffer, shared with the 2D layers, so the distance
    // is spent by its logarithm, from 1/16 of a unit to the 4096 that the console's W reaches. The rear plane stays
    // at the back. A shader that sets its own depth has every pixel of what is hidden worked out in full, so this is a
    // build of its own, for those scenes only.
#ifdef DISTANCE_DEPTH
    if (sceneDepth.w != 0) {
        float octaves = 4.0 - log2(max(gl_FragCoord.w, 1.0 / 4096.0));
        gl_FragDepth = mix(sceneDepth.x, sceneDepth.y, clamp(octaves / 16.0, 0.0, 1.0));
    }
#endif
#ifndef SOLID
    if (sceneDepth.z != 0) {
        ivec2 pixel = clamp(ivec2((gl_FragCoord.xy - sceneRect.xy) / sceneRect.zw * vec2(256, 192)),
                           ivec2(0), ivec2(255, 191));
        RearPixel rear = rearPixels[pixel.y * 256 + pixel.x];
        float limit = mix(sceneDepth.x, sceneDepth.y, rear.depth);
        if (gl_FragCoord.z > limit) discard;
    }
    // The DS cull bits enable the back and front faces independently.
    if ((poly & (gl_FrontFacing ? 128u : 64u)) == 0u) discard;
    // With MSAA too, only the outer pixels of an outline are blended: what lies within it is in the depth buffer
    if (drawnPart == 1u && (format < 5u && (param & 536870912u) == 0u || facing)) discard;
#endif
    uint mode = (poly >> 4u) & 3u;
    vec4 tex;
    float cover = 1.0;
    if (format == 0u || mode == 1u || facing || captureMode != 0u) {
        tex = texel(ivec2(floor(texcoord)));
    } else {
#ifdef TEXTURE_DETAIL
        uint detailBlock = (attributes.y >> 16u) & 32767u;
        if (detailBlock != 0u) {
            tex = detailPixel(detailBlock, ivec2(8 << ((param >> 20u) & 7u), 8 << ((param >> 23u) & 7u)), param);
            // A shape cut out of its texture has a hard edge; only the formats with shades of alpha blend
            if (format != 1u && format != 6u) tex.a = step(0.5, tex.a);
        } else
#endif
        tex = sceneTexel(across, down, cover);
    }
#ifndef SOLID
    if (drawnPart == 1u) {
        if (cover >= 1.0) discard;
    } else if (cover < 1.0 && vertexColor.a > 0.999 && format != 1u && format != 6u) discard;
    tex.a *= cover;
#endif
    outColor = mode == 1u ? vec4(mix(vertexColor.rgb, tex.rgb, tex.a), vertexColor.a) : tex * vertexColor;
#ifndef SOLID
    if (outColor.a <= 0 || (drawnPart == 2u && outColor.a < 0.99)) discard;
#endif
    if (worldMode == 1u) {
        for (uint i = 0u; i < shadowCount; i++) {
            float reach = distance(worldPosition.xz, shadows[i].xz) / shadows[i].w;
            // Only the ground the Pokémon stands on, not a roof or a branch over it
            float level = 1.0 - smoothstep(0.5, 1.2, abs(worldPosition.y - shadows[i].y));
            float shade = (1.0 - smoothstep(1.0 - shadowStyle.x, 1.0, reach)) * level * shadowStyle.y;
            outColor.rgb *= 1.0 - shade;
        }
        if (fogColor.a > 0) {
            float distanceFromEye = 1.0 / gl_FragCoord.w;
            float fog = clamp((distanceFromEye - fogRange.x) / max(fogRange.y - fogRange.x, 0.001), 0.0, 1.0);
            outColor.rgb = mix(outColor.rgb, fogColor.rgb, fog * fogColor.a);
        }
        outColor.rgb = mix(outColor.rgb, tintColor.rgb, tintColor.a);
    }
    outColor.rgb = applyBrightness(outColor.rgb, 0u, 0u);
}
#endif
