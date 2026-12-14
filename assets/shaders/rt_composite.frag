#version 450

/* Hybrid Raytracing Bilateral Upsample & Physical Composite Pass:
   Combines full-res scene color with bilateral-filtered SSR/Heightfield
   reflections and 1-bounce GI using physical PBR roughness & Fresnel. */

layout(set = 2, binding = 0) uniform sampler2D color_image;
layout(set = 2, binding = 1) uniform sampler2D depth_image;
layout(set = 2, binding = 2) uniform sampler2D normal_image;
layout(set = 2, binding = 3) uniform sampler2D material_image;
layout(set = 2, binding = 4) uniform sampler2D refl_image;
layout(set = 2, binding = 5) uniform sampler2D gi_image;

layout(set = 3, binding = 0) uniform CompositeParams {
    vec4 proj_info; /* xy: w/(2*f), h/(2*f), z: quality (1=med, 2=high), w: space (0=out, 1=cave, 2=tunnel) */
    vec4 params;    /* x: max_dist, y: gi_gain, z: refl_gain, w: reserved */
} u;

layout(location = 0) out vec4 color;

vec3 reconstruct_view(vec2 uv, float depth)
{
    return vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) * u.proj_info.xy, 1.0)
        * (0.001 / depth);
}

vec3 srgb_to_hdr(vec3 srgb)
{
    vec3 y = pow(clamp(srgb, vec3(0.0), vec3(1.0)), vec3(2.2));
    vec3 over = clamp(y - vec3(0.78), vec3(0.0), vec3(0.215));
    vec3 lin_over = over / max(vec3(1.0) - over * 2.2, vec3(0.04));
    return min(y, vec3(0.78)) + lin_over;
}

vec3 tonemap_srgb(vec3 linear_col)
{
    vec3 excess = max(linear_col - vec3(0.78), vec3(0.0));
    vec3 mapped = min(linear_col, vec3(0.78)) + excess / (vec3(1.0) + excess * 2.2);
    return pow(clamp(mapped, vec3(0.0), vec3(1.0)), vec3(1.0 / 2.2));
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 full_size = textureSize(depth_image, 0);
    ivec2 rt_size = textureSize(refl_image, 0);
    vec4 base_srgb = texelFetch(color_image, pixel, 0);
    color = base_srgb;

    float depth = texelFetch(depth_image, pixel, 0).r;
    vec4 geo = texelFetch(normal_image, pixel, 0);
    if (depth <= 0.0 || geo.w < 0.5 || geo.w > 1.5) return;

    vec2 uv = (vec2(pixel) + 0.5) / vec2(full_size);
    vec3 view_pos = reconstruct_view(uv, depth);
    float dist_fade = smoothstep(u.params.x, u.params.x * 0.45, view_pos.z);
    if (dist_fade <= 0.001) return;

    vec3 N_geo = length(geo.xyz) > 1e-4 ? normalize(geo.xyz) : vec3(0.0, 0.0, -1.0);
    vec4 mat = texelFetch(material_image, pixel, 0);
    vec3 raw_pbr = mat.xyz * 2.0 - 1.0;
    vec3 N_pbr = length(raw_pbr) > 0.15 ? normalize(raw_pbr) : N_geo;
    if (dot(N_pbr, N_geo) < 0.05) N_pbr = N_geo;
    float roughness = clamp(mat.w, 0.14, 1.0);

    bool full_res_rt = (rt_size.x == full_size.x && rt_size.y == full_size.y);
    ivec2 rt_center = full_res_rt ? pixel : min(pixel / 2, rt_size - 1);

    /* Cross-bilateral 3x3 filter: preserves crisp geometric silhouettes while
       eliminating any half-res aliasing or ray jitter in GI and rough reflections. */
    vec3 refl_sum = vec3(0.0);
    vec3 gi_sum = vec3(0.0);
    float w_refl_sum = 0.0;
    float w_gi_sum = 0.0;
    float z_sigma = max(0.28, view_pos.z * 0.065);
    bool sharp_mirror = full_res_rt && roughness < 0.24;

    for (int oy = -1; oy <= 1; ++oy) {
        for (int ox = -1; ox <= 1; ++ox) {
            ivec2 tp = clamp(rt_center + ivec2(ox, oy), ivec2(0), rt_size - 1);
            ivec2 fp = full_res_rt ? tp : min(tp * 2 + 1, full_size - 1);
            float td = texelFetch(depth_image, fp, 0).r;
            vec4 tgeo = texelFetch(normal_image, fp, 0);
            if (td <= 0.0 || tgeo.w < 0.5 || tgeo.w > 1.5) continue;
            float tz = 0.001 / td;
            vec3 tn = length(tgeo.xyz) > 1e-4 ? normalize(tgeo.xyz) : N_geo;
            float wz = exp(-abs(tz - view_pos.z) / z_sigma);
            float wn = pow(max(dot(tn, N_geo), 0.0), 6.0);
            float spatial = (ox == 0 && oy == 0) ? 1.5 : ((ox == 0 || oy == 0) ? 1.0 : 0.65);
            float w = wz * wn * spatial;
            if (w <= 1e-4) continue;
            vec4 r_tap = texelFetch(refl_image, tp, 0);
            vec4 g_tap = texelFetch(gi_image, tp, 0);
            if (r_tap.a > 0.5) {
                float rw = (sharp_mirror && (ox != 0 || oy != 0)) ? (w * 0.12) : w;
                refl_sum += r_tap.rgb * rw;
                w_refl_sum += rw;
            }
            if (g_tap.a > 0.5) {
                gi_sum += g_tap.rgb * w;
                w_gi_sum += w;
            }
        }
    }

    vec3 refl_lin = w_refl_sum > 1e-4 ? (refl_sum / w_refl_sum) : vec3(0.0);
    vec3 gi_lin = w_gi_sum > 1e-4 ? (gi_sum / w_gi_sum) : vec3(0.0);

    vec3 base_lin = srgb_to_hdr(base_srgb.rgb);
    vec3 V = normalize(-view_pos);
    float NdotV = max(dot(N_pbr, V), 0.0);
    /* Smooth metal/ice/hulls get higher clearcoat/metallic F0 while matte dirt/sand
       stays strictly dielectric (0.04) so rough ground never looks like plastic. */
    float f0 = mix(0.24, 0.04, smoothstep(0.18, 0.72, roughness));
    float fresnel = f0 + (1.0 - f0) * pow(1.0 - NdotV, 5.0);
    float smoothness = 1.0 - roughness;
    float refl_k = fresnel * (smoothness * smoothness)
                 * mix(0.55, 1.15, smoothstep(0.55, 0.16, roughness))
                 * u.params.z * dist_fade;
    refl_k = clamp(refl_k, 0.0, 0.76);

    /* Energy-conserving reflection blend + subtle specular Fresnel glint. */
    vec3 lit_lin = mix(base_lin, refl_lin, refl_k) + refl_lin * (refl_k * 0.24);

    /* 1-bounce indirect diffuse fill modulated by surface reflectance estimate. */
    vec3 surf_tint = clamp(base_lin * 1.25 + vec3(0.08), vec3(0.08), vec3(0.88));
    lit_lin += surf_tint * gi_lin * (u.params.y * dist_fade);

    color = vec4(tonemap_srgb(lit_lin), base_srgb.a);
}
