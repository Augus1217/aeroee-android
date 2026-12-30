#version 450
layout(location = 0) out vec2 v_uv;
layout(push_constant) uniform PC {
    vec4 map;
    vec4 bound;
    vec4 opts;
    vec4 grade;
    vec4 xform;
} pc;
void main() {
    v_uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vec2 p = v_uv * 2.0 - 1.0;
    int rot = int(pc.xform.x + 0.5);
    if (rot == 1)      p = vec2(-p.y,  p.x); /* ROTATE_90 */
    else if (rot == 2) p = vec2(-p.x, -p.y); /* ROTATE_180 */
    else if (rot == 3) p = vec2( p.y, -p.x); /* ROTATE_270 */
    gl_Position = vec4(p, 0.0, 1.0);
}
