#version 450
// A PcGxVertex as it is: the console's texture, palette and polygon words go to the fragment shader untouched
layout(location=0) in vec4 vertexPosition;
layout(location=1) in vec2 vertexTexel;
layout(location=2) in vec4 vertexTint;
layout(location=3) in uvec3 vertexWords;
// Out of clip space into clip space for what the geometry engine drew, out of the battle's space for its map
layout(set=1,binding=0) uniform Projection {
    mat4 projection;
    // How far a surface of the map is brought nearer for each one that it lies on, as a share of its distance (x)
    vec4 lift;
};
layout(location=0) out vec2 texcoord;
layout(location=1) out vec4 vertexColor;
layout(location=2) flat out uvec3 attributes;
layout(location=3) out vec3 worldPosition;
// What gx_texture.glsl needs of the words at every texel, worked out once for a corner and not for each pixel: where
// the texture and its palette begin, the bits of a texel and the format; and its width and height
layout(location=4) flat out uvec4 textureLayout;
layout(location=5) flat out ivec2 textureSize;
void main() {
    gl_Position = projection * vertexPosition;
    gl_Position.z -= lift.x * float(vertexWords.z >> 24u & 63u);
    // The console's depth runs from -w to w, the GPU's from 0 to w
    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;
    worldPosition = vertexPosition.xyz;
    texcoord = vertexTexel;
    vertexColor = vertexTint;
    attributes = vertexWords;
    uint param = vertexWords.x, format = (param >> 26u) & 7u;
    // The upper half of the palette's word is texture_detail.c's
    textureLayout = uvec4((param & 65535u) * 2u, (vertexWords.y & 65535u) * (format == 2u ? 8u : 16u),
                          format == 2u ? 2u : format == 3u ? 4u : format == 7u ? 16u : 8u, format);
    textureSize = ivec2(8 << ((param >> 20u) & 7u), 8 << ((param >> 23u) & 7u));
}
