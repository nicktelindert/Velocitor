#version 450

/* Post-fog particle fragment shader: projectile tracers and explosion
   billboards draw into the 1x scene target after AO and atmospheric fog
   (before FSR1 EASU+RCAS), depth-testing against the resolved depth_color
   texture so both native and MSAA modes produce identical, unfogged shots
   without corrupting scene normals or AO/fog depth. */

layout(set = 2, binding = 0) uniform sampler2D image;
layout(set = 2, binding = 1) uniform sampler2D depth_image;
layout(location = 0) in vec2 uv;
layout(location = 1) noperspective in vec2 affine_uv;
layout(location = 2) in vec4 tint;
layout(location = 3) flat in float affine;
layout(location = 4) flat in vec3 plane;
layout(location = 5) in vec3 view;
layout(location = 6) flat in float ao_receiver;
layout(location = 0) out vec4 color;

void main()
{
    float frag_depth = any(notEqual(plane, vec3(0.0)))
        ? dot(plane, vec3(gl_FragCoord.xy, 1.0)) : gl_FragCoord.z;
    float scene_depth = texelFetch(depth_image, ivec2(gl_FragCoord.xy), 0).r;
    if (frag_depth < scene_depth) discard;
    color = texture(image, affine > 0.5 ? affine_uv : uv) * tint;
    if (color.a == 0.0) discard;
}
