#version 450

layout(location = 0) in vec4 position;
layout(location = 1) in vec3 texcoord;
layout(location = 2) in vec4 color;
layout(location = 3) in vec3 depth_plane;
layout(location = 4) in vec4 view_position;

layout(set = 1, binding = 0) uniform ShadowMatrix {
    vec4 row0;
    vec4 row1;
    vec4 row2;
} sh;

layout(location = 0) out vec2 uv;

void main()
{
    /* Only lit solid 3D geometry casts shadows; skip portals (0) and unlit/glowing
       billboards/effects (2). */
    if (view_position.w < 0.5 || view_position.w > 1.5) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        uv = vec2(0.0);
        return;
    }
    vec3 v = view_position.xyz;
    float x = dot(v, sh.row0.xyz) + sh.row0.w;
    float y = dot(v, sh.row1.xyz) + sh.row1.w;
    float z = dot(v, sh.row2.xyz) + sh.row2.w;
    gl_Position = vec4(x, y, z, 1.0);
    uv = texcoord.xy;
}
