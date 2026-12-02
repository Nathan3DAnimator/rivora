#version 450
// (N7) a Widget Component's picture: the vertex color times its texture (the font's atlas, an Image's), as ImGui draws
// (its backend's sets: the texture alone in set 0, the sampler in set 1)
layout(set = 0, binding = 0) uniform texture2D t_tex;
layout(set = 1, binding = 0) uniform sampler s_smp;
layout(location = 0) in vec4 v_col;
layout(location = 1) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
void main() { o_col = v_col * texture(sampler2D(t_tex, s_smp), v_uv); }
