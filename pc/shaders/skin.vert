#version 450
// A piece of the interface's pictures. Both rectangles are x, y, width, height in shares: of what is drawn into, from
// its top left corner, and of the atlas.
layout(set=1,binding=0) uniform Piece { vec4 shown, taken; };
layout(location=0) out vec2 texel;
void main() {
    // Two triangles of four corners: 0 1 3, 0 3 2
    const int corners[6] = int[6](0, 1, 3, 0, 3, 2);
    vec2 corner = vec2(corners[gl_VertexIndex] & 1, corners[gl_VertexIndex] >> 1);
    vec2 at = shown.xy + corner * shown.zw;
    gl_Position = vec4(at.x * 2.0 - 1.0, 1.0 - at.y * 2.0, 0, 1);
    texel = taken.xy + corner * taken.zw;
}
