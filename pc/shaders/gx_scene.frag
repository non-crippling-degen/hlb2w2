#version 450
#extension GL_GOOGLE_include_directive : require
// The scene's polygons: what the geometry engine drew, and a battle's map. The builds are named in pc/gx_pipelines.c:
//   SOLID           opaque and without holes. Nothing in it can leave a pixel out or move it, so that the GPU knows
//                   before the shader runs which pixels are hidden by what lies in front.
//   CUT_OUT         opaque, of a texture that can have holes
//   DISTANCE_DEPTH  whatever is drawn where the game asks for depth that goes by the distance
//   TEXTURE_DETAIL  reads the enlarged copies of scenery's textures
// and one with none of them, for what blends.
#include "gx_common.glsl"
#include "gx_world.glsl"
#ifdef TEXTURE_DETAIL
// Enlarged copies of scenery's textures, each followed by its smaller versions (pc/texture_detail.c)
layout(set=2,binding=6,std430) readonly buffer DetailMemory { uint detailTexels[]; };
#endif
layout(location=0) in vec2 texcoord;
layout(location=1) in vec4 vertexColor;
layout(location=2) flat in uvec3 attributes;
layout(location=3) in vec3 worldPosition;

// The field's fences, drawn anew, lie past the game's own textures and palettes (pc/field_fences.c)
bool redrawn = (attributes.z & 256u) != 0u;
uint textureWord(uint at) { return texels[redrawn ? at + 131072u : at & 131071u]; }
uint paletteWord(uint at) { return palettes[redrawn ? at + 24576u : at]; }
// What PcGxLook_Of in pc/gx_pipelines.c gives each build
#ifdef SOLID
const bool SHADES = false, BLOCKS = false, DIRECT = false;
#elif defined(CUT_OUT)
const bool SHADES = false, BLOCKS = true, DIRECT = true;
#else
const bool SHADES = true, BLOCKS = true, DIRECT = true;
#endif
#include "gx_texture.glsl"

// How far the texture moves in one pixel to the right and one down. This is asked before any pixel is left out: beside
// one that is, there is no answer.
vec2 across = dFdx(texcoord), down = dFdy(texcoord);
// A picture that faces the camera squarely (a character, a 2D piece) keeps every pixel of its drawing as it is
bool facing = fwidth(gl_FragCoord.w) <= 1e-6 * gl_FragCoord.w;

// A texture on a surface seen at a slant. Its texels stay the flat squares they are, and only the pixel that a border
// between two of them crosses is mixed from both: taken from one side, such borders ran in steps and crawled as the
// camera moved. A cut-out's outline (a fence, leaves) goes round the squares of its texels, so that no corner of one is
// cut off, and cover is how much of the pixel lies over the opaque ones. Opacity that comes in grades passes evenly
// from one texel to the next where they are of one colour (shadows, light), and only there: a drawing in several keeps
// its squares, and so does a step from solid to nothing.
vec4 sceneTexel(out float cover) {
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
        vec3 colour = valueColour(texelValue(texelColumn(far.x ? last.x : corner.x),
                                             texelRow(far.y ? last.y : corner.y)));
        if (share > 0.0)
            colour = mix(colour, valueColour(texelValue(texelColumn(beside.x ? last.x : corner.x),
                                                        texelRow(beside.y ? last.y : corner.y))), share);
        return vec4(colour, 1);
    }
#ifndef SOLID
    // In the order of the texels: the corner and the next to the right, then the two below them
    vec4 area = vec4((1.0 - weight.x) * (1.0 - weight.y), weight.x * (1.0 - weight.y), (1.0 - weight.x) * weight.y,
                     weight.x * weight.y);
    vec4 even = vec4((1.0 - part.x) * (1.0 - part.y), part.x * (1.0 - part.y), (1.0 - part.x) * part.y,
                     part.x * part.y);
    int left = texelColumn(corner.x), right = texelColumn(last.x), top = texelRow(corner.y), bottom = texelRow(last.y);
    uvec4 values;
    if (format == 5u) {
        values = uvec4(texelValue(left, top), texelValue(right, top), texelValue(left, bottom),
                       texelValue(right, bottom));
    } else {
        // As texelValue does it, for the four at once
        uvec4 bit = (uvec4(top, top, bottom, bottom) * uint(textureSize.x) + uvec4(left, right, left, right)) *
                    texelBits;
        uvec4 at = base + (bit >> 5u);
        values = (uvec4(textureWord(at.x), textureWord(at.y), textureWord(at.z),
                        textureWord(at.w)) >> (bit & 31u)) & texelMask;
    }
    // And as valueAlpha does it: a texel is nothing where these bits of its value are as they are in clear
    uint clear = format == 5u ? 3u : 0u, bits = format == 5u ? 4294836227u : format == 7u ? 32768u : texelMask;
    vec4 each = SHADES && format == 1u ? vec4(values >> 5u) / 7.0 : SHADES && format == 6u ? vec4(values >> 3u) / 31.0 :
                vec4(notEqual((values ^ clear) & bits, uvec4(0)));
    vec4 alpha = each;
    uint own = (far.x ? 1u : 0u) + (far.y ? 2u : 0u), next = (beside.x ? 1u : 0u) + (beside.y ? 2u : 0u);
#ifndef CUT_OUT
    if (format == 1u || format == 6u) {
        if (endX) alpha = far.x ? alpha.yyww : alpha.xxzz;
        if (endY) alpha = far.y ? alpha.zwzw : alpha.xyxy;
        float most = max(max(alpha.x, alpha.y), max(alpha.z, alpha.w)),
              least = min(min(alpha.x, alpha.y), min(alpha.z, alpha.w));
        // Nothing here comes out more opaque than the most opaque of the four
        if (most <= 0.0 || (drawnPart == 2u && most < 0.9)) return vec4(0);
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
                      (a.rgb * a.a * even.x + b.rgb * b.a * even.y + c.rgb * c.a * even.z + d.rgb * d.a * even.w) /
                          max(dot(each, even), 1e-5);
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
    return mix(mix(unpackUnorm4x8(detailTexels[start + uint(y0 + x0)]),
                   unpackUnorm4x8(detailTexels[start + uint(y0 + x1)]), weight.x),
               mix(unpackUnorm4x8(detailTexels[start + uint(y1 + x0)]),
                   unpackUnorm4x8(detailTexels[start + uint(y1 + x1)]), weight.x), weight.y);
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
        if (level > float(first)) near = mix(near, detailVersion(block * 1024u, first + 1, at, size, param),
                                             level - float(first));
        sum += near;
    }
    return sum / float(samples);
}
#endif

// The polygon's texture at this pixel, and how much of the pixel its texels cover
vec4 surface(out float cover) {
    cover = 1.0;
#ifndef SOLID
    // With MSAA too, only the outer pixels of an outline are blended: what lies within it is in the depth buffer
    if (drawnPart == 1u && (format < 5u && (param & 536870912u) == 0u || facing)) discard;
#endif
    if (format == 0u || (attributes.z >> 4u & 3u) == 1u || facing || captureMode != 0u)
        return texel(ivec2(floor(texcoord)));
#ifdef TEXTURE_DETAIL
    uint block = attributes.y >> 16u & 32767u;
    if (block != 0u) {
        vec4 tex = detailPixel(block, textureSize, param);
        // A shape cut out of its texture has a hard edge; only the formats with shades of alpha blend
        if (format != 1u && format != 6u) tex.a = step(0.5, tex.a);
        return tex;
    }
#endif
    return sceneTexel(cover);
}
// What a battle's map has over the field: the Pokémon's shadows, the field's fog and a move's colour over it all
vec3 onMap(vec3 colour) {
    if (all(lessThan(abs(worldPosition - shadowMiddle.xyz), shadowReach.xyz))) {
        for (uint i = 0u; i < uint(shadowStyle.z); i++) {
            float reach = distance(worldPosition.xz, shadows[i].xz) / shadows[i].w;
            // Only the ground the Pokémon stands on, not a roof or a branch over it
            float level = 1.0 - smoothstep(0.5, 1.2, abs(worldPosition.y - shadows[i].y));
            colour *= 1.0 - (1.0 - smoothstep(1.0 - shadowStyle.x, 1.0, reach)) * level * shadowStyle.y;
        }
    }
    if (fogColor.a > 0.0) {
        float fog = clamp((1.0 / gl_FragCoord.w - fogRange.x) / max(fogRange.y - fogRange.x, 0.001), 0.0, 1.0);
        colour = mix(colour, fogColor.rgb, fog * fogColor.a);
    }
    return mix(colour, tintColor.rgb, tintColor.a);
}
void main() {
#ifdef DISTANCE_DEPTH
    // Where the game swaps its buffers in W mode, the console depth tests by the distance from the camera and not by
    // the projected Z, which spends nearly all of its steps close to the camera: it does so on screens whose surfaces
    // lie close together further off, such as the first partner's case, where the button on each Poké Ball would
    // otherwise tear. The scene has only a thin slice of the depth buffer, shared with the 2D layers, so the distance
    // is spent by its logarithm, from 1/16 of a unit to the 4096 that the console's W reaches. The rear plane stays
    // at the back. A shader that sets its own depth has every pixel of what is hidden worked out in full, so this is a
    // build of its own, for those scenes only.
    float octaves = 4.0 - log2(max(gl_FragCoord.w, 1.0 / 4096.0));
    gl_FragDepth = mix(depths.x, depths.y, clamp(octaves / 16.0, 0.0, 1.0));
#endif
#ifndef SOLID
    if (depths.z != 0.0 && gl_FragCoord.z > mix(depths.x, depths.y, rearHere().depth)) discard;
    // The console draws a polygon's front, its back or both, as two bits of it say
    if ((attributes.z & (gl_FrontFacing ? 128u : 64u)) == 0u) discard;
#endif
    float cover;
    vec4 tex = surface(cover);
#ifndef SOLID
    if (drawnPart == 1u) {
        if (cover >= 1.0) discard;
    } else if (cover < 1.0 && vertexColor.a > 0.999 && format != 1u && format != 6u) discard;
    tex.a *= cover;
#endif
    // As a decal the texture lies on the polygon's colour
    bool decal = (attributes.z >> 4u & 3u) == 1u;
    outColor = decal ? vec4(mix(vertexColor.rgb, tex.rgb, tex.a), vertexColor.a) : tex * vertexColor;
#ifndef SOLID
    if (outColor.a <= 0.0 || (drawnPart == 2u && outColor.a < 0.99)) discard;
#endif
    if (worldMode != 0u) outColor.rgb = onMap(outColor.rgb);
    outColor.rgb = shown(outColor.rgb, 0u, 0u);
}
