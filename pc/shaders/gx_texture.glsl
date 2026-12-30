// A polygon's texture, read as the console reads it. Whoever includes this says first where its words come from,
// textureWord and paletteWord, and which kinds of texture it can meet: SHADES of alpha (formats 1 and 6), BLOCKS
// (compressed, 5) and DIRECT colour (7).
layout(location=4) flat in uvec4 textureLayout;
layout(location=5) flat in ivec2 textureSize;
vec3 palette(uint address) {
    // Past the end of the palettes' memory: a colour no picture has
    return address < 98304u ? rgb(paletteWord(address >> 2u) >> ((address & 2u) * 8u)) : vec3(1, 0, 1);
}
int coordinate(int at, int size, bool repeat, bool mirror) {
    int within = at & (size - 1);
    // Every other copy of a mirrored texture runs backwards
    if (mirror && (at & size) != 0) within ^= size - 1;
    return repeat ? within : clamp(at, 0, size - 1);
}
// The polygon's texture, whose fields every texel needs: base is where it begins, in words
uint param = attributes.x, base = textureLayout.x, palbase = textureLayout.y, format = textureLayout.w;
uint texelBits = textureLayout.z, texelMask = (1u << texelBits) - 1u;
// Where a texel of it is, repeated or held at the sides as the polygon asks
int texelColumn(int x) { return coordinate(x, textureSize.x, (param & 65536u) != 0u, (param & 262144u) != 0u); }
int texelRow(int y) { return coordinate(y, textureSize.y, (param & 131072u) != 0u, (param & 524288u) != 0u); }
// What the texture's memory holds for a texel, in one or two reads: its colour's index with, above it, how opaque it is
// or its block's control word; or, without a palette, the colour itself
uint texelValue(int column, int row) {
    uint x = uint(column), y = uint(row), width = uint(textureSize.x);
    if (BLOCKS && format == 5u) {
        uint at = base + (y >> 2u) * (width >> 2u) + (x >> 2u);
        uint control = textureWord(32768u + ((at & 32767u) >> 1u) + ((at & 65536u) >> 2u)) >> ((at & 1u) * 16u);
        return ((textureWord(at) >> ((y & 3u) * 8u + (x & 3u) * 2u)) & 3u) | ((control & 65535u) << 2u);
    }
    uint bit = (y * width + x) * texelBits;
    return (textureWord(base + (bit >> 5u)) >> (bit & 31u)) & texelMask;
}
float valueAlpha(uint value) {
    if (SHADES && format == 1u) return float(value >> 5u) / 7.0;
    if (SHADES && format == 6u) return float(value >> 3u) / 31.0;
    if (BLOCKS && format == 5u) return (value & 3u) == 3u && value >> 17u == 0u ? 0.0 : 1.0;
    if (DIRECT && format == 7u) return float(value >> 15u);
    return value == 0u && (param & 536870912u) != 0u ? 0.0 : 1.0;
}
vec3 valueColour(uint value) {
    if (DIRECT && format == 7u) return rgb(value);
    if (BLOCKS && format == 5u) {
        uint index = value & 3u, mode = value >> 16u, colors = palbase + ((value >> 2u) & 16383u) * 4u;
        if (index < 2u || (mode & 1u) == 0u || (mode == 1u && index == 3u)) return palette(colors + index * 2u);
        vec3 c0 = palette(colors), c1 = palette(colors + 2u);
        return mode == 1u ? (c0 + c1) * 0.5 : index == 2u ? (c0 * 5 + c1 * 3) / 8 : (c0 * 3 + c1 * 5) / 8;
    }
    return palette(palbase + (SHADES && format == 1u ? value & 31u : SHADES && format == 6u ? value & 7u : value) * 2u);
}
vec4 texel(ivec2 at) {
    if (format == 0u) return vec4(1);
    uint value = texelValue(texelColumn(at.x), texelRow(at.y));
    return vec4(valueColour(value), valueAlpha(value));
}
