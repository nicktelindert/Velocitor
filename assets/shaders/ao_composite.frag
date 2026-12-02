#version 450

layout(set = 2, binding = 0) uniform sampler2D color_image;
layout(set = 2, binding = 1) uniform sampler2D depth_image;
layout(set = 2, binding = 2) uniform sampler2D normal_image;
layout(set = 2, binding = 3) uniform sampler2D ao_image;
layout(set = 3, binding = 0) uniform Projection {
    vec4 projection;
};
layout(location = 0) out vec4 color;

vec3 position(vec2 coord, float depth)
{
    return vec3((coord * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) * projection.xy, 1.0)
        * (0.001 / depth);
}

void main()
{
    ivec2 full_size = textureSize(depth_image, 0);
    ivec2 full_pixel = ivec2(gl_FragCoord.xy);
    vec2 uv = (vec2(full_pixel) + 0.5) / vec2(full_size);
    color = texelFetch(color_image, full_pixel, 0);
    float depth = texelFetch(depth_image, full_pixel, 0).r;
    vec4 normal = texelFetch(normal_image, full_pixel, 0);
    if (depth <= 0.0 || normal.w < 0.5 || normal.w > 1.5) return;
    vec3 center = position(uv, depth);
    if (center.z >= 64.0 / 17.0) return;
    vec2 size = vec2(textureSize(ao_image, 0));
    ivec2 pixel = full_pixel / 2;
    float sum = 0.0, weights = 0.0;
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
        ivec2 sample_pixel = pixel + ivec2(x, y);
        if (any(lessThan(sample_pixel, ivec2(0))) || any(greaterThanEqual(sample_pixel, ivec2(size)))) continue;
        ivec2 source_pixel = min(sample_pixel * 2 + 1, full_size - 1);
        vec2 coord = (vec2(source_pixel) + 0.5) / vec2(full_size);
        float sample_depth = texelFetch(depth_image, source_pixel, 0).r;
        vec4 sample_normal = texelFetch(normal_image, source_pixel, 0);
        if (sample_depth <= 0.0 || sample_normal.w < 0.5 || sample_normal.w > 1.5) continue;
        vec3 delta = position(coord, sample_depth) - center;
        float weight = exp(-float(x * x + y * y) * 0.6)
            * pow(max(0.0, dot(normal.xyz, sample_normal.xyz)), 16.0)
            * exp(-abs(dot(normal.xyz, delta)) / 0.015);
        if (abs(delta.z) > projection.z * 2.0) continue;
        sum += texelFetch(ao_image, sample_pixel, 0).r * weight;
        weights += weight;
    }
    color.rgb *= 1.0 - (weights > 0.0001 ? sum / weights : 0.0);
}
