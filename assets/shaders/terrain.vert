#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 texcoord;
layout(location = 2) in vec4 color;
layout(location = 3) in vec4 normal_shadow;

layout(set = 1, binding = 0) uniform Camera {
    vec4 eye_near;
    vec4 yaw_pitch;
    vec4 roll_projection;
    vec4 dimensions;
} camera;

layout(location = 0) out vec3 uv;
layout(location = 1) out vec4 tint;
layout(location = 2) out vec3 view;
layout(location = 3) out vec3 smooth_normal;
layout(location = 4) out float sun_vis;
layout(location = 5) out vec2 world_xz;

void main()
{
    vec3 delta = position - camera.eye_near.xyz;
    delta.xz -= floor((delta.xz + 128.0) / 256.0) * 256.0;
    float forward = delta.x * camera.yaw_pitch.x + delta.z * camera.yaw_pitch.y;
    float right = delta.x * camera.yaw_pitch.y - delta.z * camera.yaw_pitch.x;
    float up = delta.y * camera.yaw_pitch.w - forward * camera.yaw_pitch.z;
    view = vec3(right * camera.roll_projection.y + up * camera.roll_projection.x,
                up * camera.roll_projection.y - right * camera.roll_projection.x,
                delta.y * camera.yaw_pitch.z + forward * camera.yaw_pitch.w);
    gl_Position = vec4(2.0 * camera.roll_projection.z * view.x / camera.dimensions.x,
                       2.0 * camera.roll_projection.z * view.y / camera.dimensions.y,
                       view.z - camera.eye_near.w, view.z);
    float nf = normal_shadow.x * camera.yaw_pitch.x + normal_shadow.z * camera.yaw_pitch.y;
    float nr = normal_shadow.x * camera.yaw_pitch.y - normal_shadow.z * camera.yaw_pitch.x;
    float nu = normal_shadow.y * camera.yaw_pitch.w - nf * camera.yaw_pitch.z;
    smooth_normal = vec3(nr * camera.roll_projection.y + nu * camera.roll_projection.x,
                         nu * camera.roll_projection.y - nr * camera.roll_projection.x,
                         normal_shadow.y * camera.yaw_pitch.z + nf * camera.yaw_pitch.w);
    sun_vis = normal_shadow.w;
    world_xz = position.xz;
    uv = texcoord;
    tint = color;
}
