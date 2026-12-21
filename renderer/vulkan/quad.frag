#version 450
layout(location=0) in vec4 diffuse;
layout(location=1) in vec2 coords;
layout(location=0) out vec4 result;
layout(binding=0) uniform sampler2D image;
layout(push_constant) uniform Settings { vec2 logicalSize; uint colorOp; uint alphaOp; };
vec4 combine(uint op, vec4 texel) {
    return op == 0 ? diffuse : (op == 1 ? texel : diffuse * texel);
}
void main() {
    vec4 texel = texture(image, coords);
    result = combine(colorOp, texel);
    result.a = combine(alphaOp, texel).a;
    if (result.a < 16.0 / 255.0) discard;
}
