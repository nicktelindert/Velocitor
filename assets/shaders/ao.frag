#version 450

layout(set = 2, binding = 0) uniform sampler2D depth_image;
layout(set = 2, binding = 1) uniform sampler2D normal_image;
layout(set = 3, binding = 0) uniform Projection {
    vec4 projection;
};
layout(location = 0) out float occlusion;

vec3 position(vec2 coord, float depth)
{
    return vec3((coord * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) * projection.xy, 1.0)
        * (0.001 / depth);
}

void main()
{
    occlusion = 0.0;
    ivec2 size = textureSize(depth_image, 0);
    // Both passes use exact full-resolution texel centers, never half-grid UV boundaries.
    ivec2 pixel = min(ivec2(gl_FragCoord.xy) * 2 + 1, size - 1);
    vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
    float depth = texelFetch(depth_image, pixel, 0).r;
    vec4 normal = texelFetch(normal_image, pixel, 0);
    if (depth <= 0.0 || normal.w < 0.5 || normal.w > 1.5) return;
    vec3 center = position(uv, depth);
    float fade = 1.0 - smoothstep(1.0, 64.0 / 17.0, center.z);
    if (fade <= 0.0) return;
    float radius = projection.z;
    vec2 screen_radius = min(vec2(0.08), vec2(radius) / (2.0 * projection.xy * center.z));
    float sum = 0.0;
    for (int direction = 0; direction < 8; ++direction) {
        float angle = (float(direction) + 0.5) * 0.7853981634;
        vec2 ray = vec2(cos(angle), sin(angle)) * screen_radius;
        for (int step = 1; step <= 2; ++step) {
            vec2 coord = uv + ray * (float(step) * 0.5);
            if (any(lessThanEqual(coord, vec2(0.0))) || any(greaterThanEqual(coord, vec2(1.0)))) continue;
            ivec2 sample_pixel = ivec2(coord * vec2(size));
            coord = (vec2(sample_pixel) + 0.5) / vec2(size);
            float sample_depth = texelFetch(depth_image, sample_pixel, 0).r;
            float mask = texelFetch(normal_image, sample_pixel, 0).w;
            if (sample_depth <= 0.0 || mask < 0.5 || mask > 1.5) continue;
            vec3 delta = position(coord, sample_depth) - center;
            float distance = length(delta);
            if (distance < 0.0001 || distance >= radius) continue;
            float horizon = max(0.0, (dot(normal.xyz, delta) - projection.w) / distance);
            sum += horizon * (1.0 - smoothstep(radius * 0.5, radius, distance));
        }
    }
    occlusion = min(0.38, sum * (2.4 / 16.0)) * fade;
}
