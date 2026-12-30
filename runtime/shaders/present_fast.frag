#version 450
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC {
    vec4 map;
    vec4 bound;
    vec4 opts;
    vec4 grade;
    vec4 xform;
} pc;
void main() {
    out_color = vec4(texture(src, v_uv * pc.map.xy + pc.map.zw).rgb, 1.0);
}
