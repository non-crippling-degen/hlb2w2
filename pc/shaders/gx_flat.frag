#version 450
#extension GL_GOOGLE_include_directive : require
// What lies flat on the picture: the console's sprites and background layers, the rear plane, the screen's wipes and
// the port's own pictures. The attributes are a vertex's texture, palette and polygon words; for the console's 2D
// pictures the first says which sprite or layer and the second which engine.
#include "gx_common.glsl"
layout(location=0) in vec2 texcoord;
layout(location=1) in vec4 vertexColor;
layout(location=2) flat in uvec3 attributes;
// Bits of the polygon word (pc/gx_backend.h). Three of them together with what else is set: see main
const uint UI_TEXTURE = 1u << 8, FOOTAGE = 1u << 9, FOOTAGE_HALF = 1u << 10, REAR_PLANE = 1u << 22;
const uint WIPE = 1u << 21 | 1u << 23, SPRITE = 1u << 30, LAYER = 1u << 31;

uint textureWord(uint at) { return texels[at & 131071u]; }
uint paletteWord(uint at) { return palettes[at]; }
const bool SHADES = true, BLOCKS = true, DIRECT = true;
#include "gx_texture.glsl"

// An engine's memory by the byte. The second engine has 128K of each kind, which its addresses go round in.
uint spriteByte(uint engine, uint at) {
    at &= engine == 0u ? 262143u : 131071u;
    return bitfieldExtract(engines[engine].sprites[at >> 2u], int(at & 3u) * 8, 8);
}
uint layerByte(uint engine, uint at) {
    at &= engine == 0u ? 524287u : 131071u;
    return bitfieldExtract(engines[engine].layers[at >> 2u], int(at & 3u) * 8, 8);
}
uint layerHalf(uint engine, uint at) { return layerByte(engine, at) | layerByte(engine, at + 1u) << 8u; }
// Of two half words in one, the first or the second
uint halfOf(uint word, uint which) { return bitfieldExtract(word, int(which & 1u) * 16, 16); }
int signedHalf(uint word, int bit) { return bitfieldExtract(int(word), bit, 16); }

// A sprite's texel. The descriptor has the sprite's number and its width and height.
vec4 spriteTexel(uint engine, uint descriptor, vec2 at) {
    uint entry = (descriptor & 127u) * 2u, looks = engines[engine].oam[entry], name = engines[engine].oam[entry + 1u];
    uint tile = name & 1023u, bank = bitfieldExtract(name, 12, 4), display = engines[engine].display;
    ivec2 size = ivec2(bitfieldExtract(descriptor, 8, 7), bitfieldExtract(descriptor, 16, 7)), p = ivec2(floor(at));
    if ((looks & 256u) != 0u) {
        // Turned about its middle by one of the 32 matrices, whose numbers stand between the sprites' own words. One of
        // double size has as much room again round it.
        uint matrix = bitfieldExtract(looks, 25, 5) * 8u + 1u;
        ivec2 from = p - ((looks & 512u) != 0u ? size : size / 2);
        ivec2 right = ivec2(signedHalf(engines[engine].oam[matrix], 16),
                            signedHalf(engines[engine].oam[matrix + 4u], 16));
        ivec2 down = ivec2(signedHalf(engines[engine].oam[matrix + 2u], 16),
                           signedHalf(engines[engine].oam[matrix + 6u], 16));
        p = ((right * from.x + down * from.y) >> 8) + size / 2;
    } else {
        if ((looks & 1u << 28) != 0u) p.x = size.x - 1 - p.x;
        if ((looks & 1u << 29) != 0u) p.y = size.y - 1 - p.y;
    }
    if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, size))) return vec4(0);
    uvec2 pixel = uvec2(p), cell = pixel / 8u;
    uint wide = uint(size.x);
    if ((looks >> 10u & 3u) == 3u) {
        // A bitmap, laid out by itself or as a piece of a picture 128 or 256 pixels wide; its bank is its opacity
        uint across = (display & 32u) != 0u ? 256u : 128u, tiles = across / 8u;
        uint first = (display & 64u) != 0u ? (tile << (7u + (display >> 22u & 1u))) + (pixel.y * wide + pixel.x) * 2u :
                     ((tile / tiles * 8u + pixel.y) * across + tile % tiles * 8u + pixel.x) * 2u;
        uint value = spriteByte(engine, first) | spriteByte(engine, first + 1u) << 8u;
        return vec4(rgb(value), value >> 15u != 0u && bank != 0u ? float(bank + 1u) / 16.0 : 0.0);
    }
    // Tiles, one after the other or as a piece of a sheet 32 tiles wide, of 256 colours or of 16
    bool full = (looks & 8192u) != 0u;
    uint bytes = full ? 64u : 32u, within = (pixel.y & 7u) * 8u + (pixel.x & 7u);
    uint first = (display & 16u) != 0u ? (tile << (5u + (display >> 20u & 3u))) +
                 (cell.y * (wide / 8u) + cell.x) * bytes :
                 (full ? tile & ~1u : tile) * 32u + cell.y * 1024u + cell.x * bytes;
    uint value = spriteByte(engine, first + (full ? within : within / 2u));
    if (!full) value = bitfieldExtract(value, int(within & 1u) * 4, 4);
    if (value == 0u) return vec4(0);
    if (full && (display & 1u << 31) != 0u) {
        value += bank * 256u;
        return vec4(rgb(halfOf(engines[engine].spritePalettes[value / 2u], value)), 1);
    }
    if (!full) value += bank * 16u;
    return vec4(rgb(halfOf(engines[engine].spritePalette[value / 2u], value)), 1);
}

// What a picture's texels are read from: a background layer as its registers describe it, or a sprite (layer is then
// its descriptor)
struct Picture {
    bool sprite;
    uint engine, layer, control, tiles, map;
    // How a layer is made: text, turned as a whole, or turned with a text layer's tiles or a bitmap
    bool affine, extended, bitmap;
    ivec2 size;
};
Picture layerPicture(uint engine, uint layer) {
    uint display = engines[engine].display, mode = display & 7u;
    Picture of;
    of.sprite = false;
    of.engine = engine;
    of.layer = layer;
    of.control = halfOf(engines[engine].registers[2u + layer / 2u], layer);
    of.affine = layer == 2u ? mode == 2u || mode == 4u : layer == 3u && (mode == 1u || mode == 2u);
    of.extended = layer == 2u ? mode == 5u : layer == 3u && mode >= 3u && mode <= 5u;
    of.bitmap = of.extended && (of.control & 128u) != 0u;
    of.tiles = bitfieldExtract(of.control, 2, 4) * 16384u;
    of.map = bitfieldExtract(of.control, 8, 5) * (of.bitmap ? 16384u : 2048u);
    if (engine == 0u && !of.bitmap) {
        of.tiles += bitfieldExtract(display, 24, 3) * 65536u;
        of.map += bitfieldExtract(display, 27, 3) * 65536u;
    }
    uint size = of.control >> 14u;
    if (of.bitmap) of.size = size == 0u ? ivec2(128) : size == 1u ? ivec2(256) :
                                   size == 2u ? ivec2(256, 512) : ivec2(512);
    else if (of.affine || of.extended) of.size = ivec2(128 << size);
    else of.size = ivec2(256) << ivec2(size & 1u, size >> 1u);
    return of;
}
vec4 layerTexel(Picture of, ivec2 p) {
    uvec2 pixel = uvec2(p), cell = pixel / 8u, within = pixel & 7u;
    uint wide = uint(of.size.x), value, bank = 0u;
    // Bit 7 is 256 colours on a text layer and a bitmap on an extended one, whose tiles always have 256
    bool full = of.extended || of.affine || (of.control & 128u) != 0u;
    bool banked = full && !of.affine && !of.bitmap && (engines[of.engine].display & 1u << 30) != 0u;
    if (of.bitmap) {
        uint at = pixel.y * wide + pixel.x;
        if ((of.control & 4u) != 0u) {
            value = layerHalf(of.engine, of.map + at * 2u);
            return vec4(rgb(value), value >> 15u);
        }
        value = layerByte(of.engine, of.map + at);
    } else if (of.affine) {
        uint tile = layerByte(of.engine, of.map + cell.y * (wide / 8u) + cell.x);
        value = layerByte(of.engine, of.tiles + tile * 64u + within.y * 8u + within.x);
    } else {
        // A text layer's map is in blocks of 32 by 32 tiles, an extended one's in one piece
        uint at = of.extended ? cell.y * (wide / 8u) + cell.x :
                  (cell.y / 32u * (wide / 256u) + cell.x / 32u) * 1024u + (cell.y & 31u) * 32u + (cell.x & 31u);
        uint tile = layerHalf(of.engine, of.map + at * 2u);
        if ((tile & 1024u) != 0u) within.x = 7u - within.x;
        if ((tile & 2048u) != 0u) within.y = 7u - within.y;
        uint texel = within.y * 8u + within.x, first = of.tiles + (tile & 1023u) * (full ? 64u : 32u);
        value = layerByte(of.engine, first + (full ? texel : texel / 2u));
        if (!full) value = bitfieldExtract(value, int(texel & 1u) * 4, 4);
        bank = !full ? (tile >> 12u) * 16u : banked ? (tile >> 12u) * 256u : 0u;
    }
    if (value == 0u) return vec4(0);
    value += bank;
    if (!banked) return vec4(rgb(halfOf(engines[of.engine].palette[value / 2u], value)), 1);
    // Each layer has a slot of sixteen such palettes, and the first two can use those of the last two
    value += (of.layer + (of.layer < 2u && (of.control & 8192u) != 0u ? 2u : 0u)) * 4096u;
    return vec4(rgb(halfOf(engines[of.engine].layerPalettes[value / 2u], value)), 1);
}
vec4 pictureTexel(Picture of, ivec2 p) {
    if (of.sprite) return spriteTexel(of.engine, of.layer, vec2(p) + 0.5);
    vec4 texel = layerTexel(of, p);
    // In a call the caller (BG2) stands before a backdrop of the same kind (BG3): the two are filtered as the one
    // picture they make, or the filter would draw a rough edge round the caller
    if (texel.a == 0.0 && of.layer == 2u && (attributes.z & FOOTAGE) != 0u) {
        Picture behind = layerPicture(of.engine, 3u);
        behind.affine = behind.bitmap = false;
        behind.extended = true;
        behind.size = of.size;
        texel = layerTexel(behind, p);
        // Marked as not the layer's own: filmPixel draws nothing where only the backdrop is near
        texel.a *= 0.5;
    }
    return texel;
}
// A film's frames are footage of 256 by 192, shown many times that size. Each pixel of the window is made from the
// sixteen of the frame round it, by weights that keep edges sharp (Catmull-Rom's), and held between the four nearest
// so that no edge gets a halo. A pixel the frame doesn't have counts for nothing. The picture is then sharpened: what
// it has over a soft copy of itself, made from the same sixteen (a B-spline's weights), is added to it again. A call's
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

// The matrix and the starting point of a layer that can be turned: 8.8 and 20.8 fixed-point numbers
struct Turn { ivec2 right, down, start; };
Turn layerTurn(uint engine, uint layer) {
    uint at = layer == 2u ? 8u : 12u, first = engines[engine].registers[at],
         second = engines[engine].registers[at + 1u];
    return Turn(ivec2(signedHalf(first, 0), signedHalf(second, 0)),
                ivec2(signedHalf(first, 16), signedHalf(second, 16)),
                bitfieldExtract(ivec2(engines[engine].registers[at + 2u], engines[engine].registers[at + 3u]), 0, 28));
}
// The field as the port captured it, larger than the console's own capture, which BG2 shows. The console's picture is
// the canvas's middle, enlarged by an eighth.
vec4 capturedPixel() {
    Turn turn = layerTurn(0u, 2u);
    vec2 from = (texcoord - vec2(48, 0)) / 1.125;
    vec2 at = (vec2(turn.start) + vec2(turn.right) * from.x + vec2(turn.down) * from.y) * (1.125 / 256.0) + vec2(48, 0);
    // The capture has the canvas in its middle and what the window showed round it
    ivec2 size = ivec2(captureSize.xy), p = ivec2(floor(at + vec2(size - ivec2(384, 216)) * 0.5));
    if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, size))) return vec4(0);
    // Divided here: half a fade lies midway between two shades, and unpackUnorm4x8 would have it rounded down
    uint pixel = widePixels[p.y * size.x + p.x];
    return vec4(vec3(uvec3(pixel, pixel >> 8u, pixel >> 16u) & 255u) / 255.0, vertexColor.a);
}
vec4 layerPixel(uint engine, uint layer) {
    if (wideCaptureActive != 0u && engine == 0u && layer == 2u) return capturedPixel();
    // Behind all layers there is one colour
    if (layer == 4u) return vec4(rgb(engines[engine].palette[0]), 1);
    Picture of = layerPicture(engine, layer);
    ivec2 p = ivec2(floor(texcoord));
    vec2 source = texcoord;
    bool repeat = (of.control & 8192u) != 0u;
    if (of.affine || of.extended) {
        Turn turn = layerTurn(engine, layer);
        source = (vec2(turn.start) + vec2(turn.right) * texcoord.x + vec2(turn.down) * texcoord.y) / 256.0;
        p = (turn.start + turn.right * p.x + turn.down * p.y) >> 8;
        if (!repeat && (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, of.size)))) return vec4(0);
    } else {
        uint scroll = engines[engine].registers[4u + layer];
        p += ivec2(scroll & 511u, bitfieldExtract(scroll, 16, 9));
    }
    // Footage is a direct-colour bitmap while a film is shown, and the layers of a quad marked as footage
    if ((attributes.z & FOOTAGE) != 0u) {
        // The callers of a call share their layers, each a cell of them: nothing is read from the next one's
        ivec2 cell = ivec2(128, (attributes.z & FOOTAGE_HALF) != 0u ? 96 : 192),
              low = ivec2(floor(source)) / cell * cell;
        return filmPixel(of, source, low, low + cell - 1, false);
    }
    if (filmFilter != 0u && of.bitmap && (of.control & 4u) != 0u)
        return filmPixel(of, source, ivec2(0), of.size - 1, repeat);
    return layerTexel(of, p & (of.size - 1));
}

// A sprite's texel with its colour weighed by its opacity, so that a clear one lends no colour to its neighbours
vec4 weighed(vec2 at) {
    vec4 texel = spriteTexel(attributes.y, attributes.x, at);
    return vec4(texel.rgb * texel.a, texel.a);
}
vec4 spritePixel() {
    if ((attributes.z & FOOTAGE) != 0u) {
        // A sprite that is part of a call's picture (eyes, a mouth)
        Picture of;
        of.sprite = true;
        of.engine = attributes.y;
        of.layer = attributes.x;
        of.size = ivec2(bitfieldExtract(attributes.x, 8, 7), bitfieldExtract(attributes.x, 16, 7));
        return filmPixel(of, texcoord, ivec2(0), of.size - 1, false);
    }
    if (spriteFilter == 0u || captureMode != 0u) return spriteTexel(attributes.y, attributes.x, texcoord);
    vec2 corner = floor(texcoord - 0.5) + 0.5, part = fract(texcoord - 0.5);
    vec4 mixed = mix(mix(weighed(corner), weighed(corner + vec2(1, 0)), part.x),
                     mix(weighed(corner + vec2(0, 1)), weighed(corner + vec2(1, 1)), part.x), part.y);
    return mixed.a > 0.0 ? vec4(mixed.rgb / mixed.a, mixed.a) : mixed;
}
// Whether a wipe has closed over this pixel. Of each pair of the game's wipes the even one closes and the odd one
// opens.
bool wiped() {
    float reach = clamp(wipeProgress, 0.0, 1.0), edge = (wipeType & 1u) == 0u ? reach : 1.0 - reach;
    switch (wipeType >> 1u) {
    case 1u: return texcoord.y < edge;
    case 2u: return texcoord.y > 1.0 - edge;
    case 3u: return texcoord.x < edge;
    // Closing in on the middle, from as far off as the corners
    case 4u: return length((texcoord - 0.5) * vec2(384, 216)) > (1.0 - edge) * 288.0;
    case 5u: return texcoord.x > 1.0 - edge;
    }
    return false;
}
// A texel on the polygon's colour; as a decal the texture lies over it. The pictures below are never decals, but with
// the product alone the compiler rounds it another way, and some of their colours come out a step off.
vec4 shaded(vec4 tex) {
    return (attributes.z >> 4u & 3u) == 1u ? vec4(mix(vertexColor.rgb, tex.rgb, tex.a), vertexColor.a) :
           tex * vertexColor;
}
// The port's own pictures (Emit in pc/ui_draw.c): in direct colour, never repeated, and seen from both sides. They fill
// the menus, several over one another, so they have a way of their own that asks nothing else, and are read from memory
// of their own, so that drawing them never touches the game's textures.
vec4 picturePixel() {
    // A letter's row or column whose edge falls on the middle of a pixel is taken from the same side every time:
    // left to the interpolation it depended on where in the atlas the letter had been put
    // (by a fiftieth of a pixel, so that a plain panel, one texel drawn wide, keeps its last column)
    vec2 pixelStep = abs(dFdx(texcoord)) + abs(dFdy(texcoord));
    ivec2 at = clamp(ivec2(floor(texcoord + 0.02 * pixelStep)), ivec2(0), textureSize - 1);
    uint place = uint(at.y * textureSize.x + at.x);
    uint value = uiTexels[(base + (place >> 1u)) & 131071u] >> ((place & 1u) * 16u);
    return shaded(vec4(rgb(value), (value >> 15u) & 1u));
}
// What of the game's polygons stands among them
vec4 polygonPixel() {
    if ((attributes.z & (gl_FrontFacing ? 128u : 64u)) == 0u) return vec4(0);
    return shaded(texel(ivec2(floor(texcoord))));
}
void main() {
    bool wipe = (attributes.z & WIPE) == WIPE;
    if ((attributes.z & UI_TEXTURE) != 0u && !wipe) {
        outColor = picturePixel();
    } else if (wipe) {
        outColor = vec4(0, 0, 0, wiped() ? 1 : 0);
    } else if ((attributes.z & (SPRITE | LAYER)) != 0u) {
        // The 3D layer by itself has none of them
        if (captureMode == 2u) discard;
        bool sprite = (attributes.z & SPRITE) != 0u;
        outColor = sprite ? spritePixel() : layerPixel(attributes.y, attributes.x);
        outColor.rgb = shown(outColor.rgb, attributes.y, sprite ? 4u : attributes.x == 4u ? 5u : attributes.x);
    } else if ((attributes.z & REAR_PLANE) != 0u) {
        uint rear = rearHere().color;
        outColor = vec4(shown(rgb(rear), 0u, 0u), float(rear >> 16u & 31u) / 31.0);
        return;
    } else {
        outColor = polygonPixel();
    }
    if (outColor.a <= 0.0) discard;
}
