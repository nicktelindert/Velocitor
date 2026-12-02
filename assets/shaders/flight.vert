#version 450

layout(location = 0) in vec4 position;
layout(location = 1) in vec3 texcoord;
layout(location = 2) in vec4 color;
layout(location = 3) in vec3 depth_plane;
layout(location = 4) in vec4 view_position;

layout(location = 0) out vec2 uv;
layout(location = 1) noperspective out vec2 affine_uv;
layout(location = 2) out vec4 tint;
layout(location = 3) flat out float affine;
layout(location = 4) flat out vec3 plane;
layout(location = 5) out vec3 view;
layout(location = 6) flat out float ao_receiver;

void main()
{
    gl_Position = position;
    uv = texcoord.xy;
    affine_uv = texcoord.xy;
    tint = color;
    affine = texcoord.z;
    plane = depth_plane;
    view = view_position.xyz;
    ao_receiver = view_position.w;
}
