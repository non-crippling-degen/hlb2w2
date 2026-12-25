#version 450
layout(location=0) in vec4 clip;
layout(location=1) in vec2 uv;
layout(location=2) in vec4 color;
layout(location=3) in uvec3 material;
// world is the identity except for a battle's map, whose vertices are in battle space
layout(set=1,binding=0) uniform ProjectionScale { vec4 scale; mat4 world; };
layout(location=0) out vec2 texcoord;
layout(location=1) out vec4 vertexColor;
layout(location=2) flat out uvec3 attributes;
layout(location=3) out vec3 worldPosition;
void main() {
    // SDL's GPU API already normalizes Vulkan's viewport orientation.
    vec4 position = world * clip;
    gl_Position = vec4(position.x * scale.x, position.y, (position.z + position.w) * 0.5, position.w);
    worldPosition = clip.xyz;
    texcoord = uv;
    vertexColor = color;
    attributes = material;
}
