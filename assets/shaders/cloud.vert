#version 450

layout(location = 0) in vec2 cell_offset;
layout(location = 1) in vec2 corner;

layout(set = 1, binding = 0) uniform Camera {
    vec4 eye_near;
    vec4 yaw_pitch;
    vec4 roll_projection;
    vec4 dimensions;
} camera;

layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 tint;
layout(location = 2) out vec3 view;

void main()
{
    const float altitude = 10.0;
    const float near_fade = 24.0;
    const float far_fade = 64.0;
    vec2 base = floor(camera.eye_near.xz) + cell_offset;
    vec2 centre = base + 0.5;
    float dist = length(centre - camera.eye_near.xz);
    float fade = clamp(1.0 - (dist - near_fade) / (far_fade - near_fade), 0.0, 1.0);
    float alpha = floor(255.0 * fade) / 255.0;
    if (alpha <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        uv = vec2(0.0);
        tint = vec4(0.0);
        view = vec3(0.0, 0.0, 1.0);
        return;
    }
    vec2 wrapped = base - floor(base / 256.0) * 256.0;
    uv = vec2((wrapped.x + corner.x) / 512.0, (wrapped.y + 1.0 - corner.y) / 512.0);
    tint = vec4(1.0, 1.0, 1.0, alpha);

    vec3 world_pos = vec3(base.x + corner.x, altitude, base.y + corner.y);
    vec3 delta = world_pos - camera.eye_near.xyz;
    float forward = delta.x * camera.yaw_pitch.x + delta.z * camera.yaw_pitch.y;
    float right = delta.x * camera.yaw_pitch.y - delta.z * camera.yaw_pitch.x;
    float up = delta.y * camera.yaw_pitch.w - forward * camera.yaw_pitch.z;
    view = vec3(right * camera.roll_projection.y + up * camera.roll_projection.x,
                up * camera.roll_projection.y - right * camera.roll_projection.x,
                delta.y * camera.yaw_pitch.z + forward * camera.yaw_pitch.w);
    gl_Position = vec4(2.0 * camera.roll_projection.z * view.x / camera.dimensions.x,
                       2.0 * camera.roll_projection.z * view.y / camera.dimensions.y,
                       view.z - camera.eye_near.w, view.z);
}
