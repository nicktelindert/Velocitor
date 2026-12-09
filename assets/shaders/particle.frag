#version 450

/* The particle variant of the flight fragment shader: the particles draw
   inside the multisample scene pass, but they are transparent effects, not
   geometry. The normal and depth outputs stay neutral (the portal flag of
   zero makes the AO and fog passes skip these pixels), which matches the
   old draw-after-fog behaviour. */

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
layout(location = 2) out float depth_out;

void main()
{
    color = texture(image, affine > 0.5 ? affine_uv : uv) * tint;
    if (color.a == 0.0) discard;
    normal = vec4(0.0, 0.0, -1.0, 0.0);
    depth_out = gl_FragCoord.z;
}
