#version 450

layout(set = 2, binding = 0) uniform sampler2D image;
layout(location = 0) in vec3 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) in vec3 view;
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 normal;
/* The window-space depth as a colour output; see flight.frag. */
layout(location = 2) out float depth_out;
layout(location = 3) out vec4 material_out;

void main()
{
    vec3 n = cross(dFdx(view), dFdy(view));
    float magnitude = length(n);
    n = magnitude > 1e-20 ? n / magnitude : vec3(0.0, 0.0, -1.0);
    if (dot(n, view) > 0.0) n = -n;
    normal = vec4(n, 1.0);
    material_out = vec4(n * 0.5 + 0.5, 0.82);
    color = texture(image, uv.xy) * tint;
    if (color.a == 0.0) discard;
    float depth = 0.001 / view.z;
    gl_FragDepth = depth;
    depth_out = depth;
}
