#version 450

layout(set = 2, binding = 0) uniform sampler2D color_image;
layout(set = 2, binding = 1) uniform sampler2D depth_image;
layout(set = 2, binding = 2) uniform sampler2D normal_image;
layout(set = 3, binding = 0) uniform Atmosphere {
    vec4 projection;
    vec4 camera_density;
    vec4 right_height;
    vec4 up_falloff;
    vec4 forward_haze;
    vec4 color_distance;
    vec4 sky_variation;
    vec4 sun;
    vec4 cloud_mist; /* rgb: horizon/cloud color, a: cloud-layer immersion [0..1] */
};
layout(location = 0) out vec4 color;

float density(vec3 point)
{
    float height = exp(clamp(-(point.y - right_height.w) * up_falloff.w, -12.0, 0.0));
    // Integer spatial frequencies are periodic over the 256-tile world; no moving noise.
    vec3 phase = point * (6.28318530718 / 256.0);
    float variation = (sin(phase.x * 47.0 + phase.z * 31.0 + point.y * 1.7)
                     + sin(phase.x * 83.0 - phase.z * 59.0 - point.y * 2.3)) * 0.5;
    return camera_density.w * (forward_haze.w + height) * (1.0 + sky_variation.w * variation);
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(depth_image, 0);
    color = texelFetch(color_image, pixel, 0);
    float depth = texelFetch(depth_image, pixel, 0).r;
    /* Only pure portal pixels skip the outdoor fog: with MSAA the resolved
       flag at geometry edges lands between the portal and outdoor values,
       and a hard threshold there speckles the silhouettes. */
    if (depth > 0.0 && texelFetch(normal_image, pixel, 0).w <= 0.0) return;
    if (camera_density.w == 0.0 && cloud_mist.a <= 0.0) return;
    vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
    vec3 view = vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) * projection.xy, 1.0);
    vec3 ray = normalize(view);
    vec3 world_ray = right_height.xyz * ray.x + up_falloff.xyz * ray.y + forward_haze.xyz * ray.z;
    if (camera_density.w > 0.0) {
        float sky_fog_scale = (projection.w > 0.5 && depth <= 0.0)
            ? (1.0 - smoothstep(0.0, 0.18, abs(world_ray.y))) * 0.85
            : 1.0;
        if (sky_fog_scale > 0.001) {
            float distance = depth > 0.0 ? min(length(view) * (0.001 / depth), color_distance.w)
                                        : color_distance.w * sky_fog_scale;
            int steps = depth > 0.0
                ? clamp(int(ceil(distance * 0.65)), 8, 32)
                : clamp(int(ceil(distance * 0.35)), 8, 16);
            float step_length = distance / float(steps);
            float cosine = dot(world_ray, sun.xyz);
            const float g = 0.35;
            float phase = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * cosine, 1.5);
            vec3 sunlight = vec3(1.0, 0.94, 0.84) * sun.w * phase;
            vec3 scattering = vec3(0.0);
            float transmittance = 1.0;
            for (int i = 0; i < 32; ++i) {
                if (i >= steps || transmittance < 0.005) break;
                vec3 point = camera_density.xyz + world_ray * ((float(i) + 0.5) * step_length);
                float extinction = density(point);
                float segment = exp(-extinction * step_length);
                float sky = 0.85 + 0.15 * smoothstep(right_height.w - 1.0, right_height.w + 3.0, point.y);
                vec3 source = color_distance.rgb * (sky_variation.rgb * sky + sunlight);
                scattering += transmittance * (1.0 - segment) * source;
                transmittance *= segment;
            }
            color.rgb = color.rgb * transmittance + scattering;
            color.a = color.a + (1.0 - color.a) * (1.0 - transmittance);
        }
    }
    if (cloud_mist.a > 0.0) {
        float mist_dist = depth > 0.0 ? length(view) * (0.001 / depth) : 64.0;
        float mist_alpha = cloud_mist.a * (1.0 - exp(-mist_dist * (1.8 + 4.2 * cloud_mist.a)));
        color.rgb = mix(color.rgb, cloud_mist.rgb, mist_alpha);
        color.a = max(color.a, mist_alpha);
    }
}
