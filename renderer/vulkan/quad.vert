#version 450
layout(location=0) in vec4 screen;
layout(location=1) in vec4 bgra;
layout(location=2) in vec2 uv;
layout(location=0) out vec4 diffuse;
layout(location=1) out vec2 coords;
layout(push_constant) uniform Settings { vec2 logicalSize; uint colorOp; uint alphaOp; };
void main() {
    vec2 ndc = (screen.xy + 0.5) / logicalSize * 2.0 - 1.0;
    gl_Position = vec4(ndc, screen.z, 1.0) / screen.w;
    diffuse = bgra.bgra;
    coords = uv;
}
