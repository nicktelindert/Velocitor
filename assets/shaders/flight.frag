#version 450

layout(set = 2, binding = 0) uniform sampler2D image;
layout(location = 0) in vec2 uv;
layout(location = 1) noperspective in vec2 affine_uv;
layout(location = 2) in vec4 tint;
layout(location = 3) flat in float affine;
layout(location = 4) flat in vec3 plane;
layout(location = 5) in vec3 view;
layout(location = 6) flat in float ao_receiver;
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 normal;
/* The window-space depth as a colour output: the AO and fog passes sample
   this instead of the depth texture, which cannot be sampled when the
   scene targets are multisample. */
layout(location = 2) out float depth_out;

void main()
{
    vec3 n = cross(dFdx(view), dFdy(view));
    float magnitude = length(n);
    n = magnitude > 1e-20 ? n / magnitude : vec3(0.0, 0.0, -1.0);
    if (dot(n, view) > 0.0) n = -n;
    normal = vec4(n, ao_receiver);
    color = texture(image, affine > 0.5 ? affine_uv : uv) * tint;
    if (color.a == 0.0) discard;
    float depth = any(notEqual(plane, vec3(0.0)))
        ? dot(plane, vec3(gl_FragCoord.xy, 1.0)) : gl_FragCoord.z;
    gl_FragDepth = depth;
    depth_out = depth;
}
