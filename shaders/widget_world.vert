#version 450
// (N7) a Widget Component's picture (widget_world.c): ImGui's vertices (px) into the RGBA8 target
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_col;
layout(push_constant) uniform PC { vec2 scale; vec2 translate; } pc;
layout(location = 0) out vec4 v_col;
layout(location = 1) out vec2 v_uv;
void main() {
    v_col = a_col;
    v_uv = a_uv;
    gl_Position = vec4(a_pos * pc.scale + pc.translate, 0.0, 1.0);
}
