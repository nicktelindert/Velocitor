#version 450

/* Cloud deck fragment shader: draws inside the scene pass before fog so
   distant clouds blend naturally into the horizon haze, while pipeline
   colour write masks keep the normal and depth-colour targets untouched. */

layout(set = 2, binding = 0) uniform sampler2D image;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) in vec3 view;
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 normal;
layout(location = 2) out float depth_out;
layout(location = 3) out vec4 material_out;

void main()
{
    color = texture(image, uv) * tint;
    if (color.a == 0.0) discard;
    normal = vec4(0.0, 0.0, -1.0, 1.0);
    material_out = vec4(0.5, 0.5, 0.0, 1.0);
    float depth = 0.001 / view.z;
    gl_FragDepth = depth;
    depth_out = depth;
}
