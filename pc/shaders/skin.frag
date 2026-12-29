#version 450
layout(set=2,binding=0) uniform sampler2D atlas;
layout(location=0) in vec2 texel;
layout(location=0) out vec4 shade;
void main() {
    shade = texture(atlas, texel);
}
