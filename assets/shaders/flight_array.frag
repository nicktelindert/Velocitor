#version 450

layout(set = 2, binding = 0) uniform sampler2DArray image;
layout(set = 2, binding = 1) uniform sampler2DArray normal_map;
layout(set = 2, binding = 2) uniform sampler2DArray roughness_map;
layout(set = 2, binding = 3) uniform sampler2DArray height_map;
layout(set = 2, binding = 4) uniform sampler2D shadow_map;

struct PointLight {
    vec4 pos_radius;
    vec4 color_intensity;
};

layout(set = 3, binding = 0) uniform SceneLighting {
    vec4 sun_view;     /* xyz: unit sun dir in view space, w: sunlight weight */
    vec4 up_view;      /* xyz: unit world-up in view space, w: 1 outdoor, 0 cave */
    vec4 sky_color;    /* rgb: sky tint, w: normal Y sign (+1 OpenGL, -1 DirectX) */
    vec4 ground_color; /* rgb: ground tint, w: map bitmask (1=N, 2=R, 4=H) */
    vec4 light_meta;   /* x: active dynamic light count, y: smooth lighting enabled */
    PointLight lights[16];
    vec4 shadow_row0;
    vec4 shadow_row1;
    vec4 shadow_row2;
    vec4 shadow_meta;
} scene;

layout(location = 0) in vec2 uv;
layout(location = 1) noperspective in vec2 affine_uv;
layout(location = 2) in vec4 tint;
layout(location = 3) flat in float layer;
layout(location = 4) flat in vec3 plane;
layout(location = 5) in vec3 view;
layout(location = 6) flat in float ao_receiver;
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 normal;
layout(location = 2) out float depth_out;
layout(location = 3) out vec4 material_out;

bool build_tbn(vec3 dp1, vec3 dp2, vec2 duv1, vec2 duv2, vec3 n, float sign_det,
               out vec3 T, out vec3 B)
{
    vec3 dp2perp = cross(dp2, n);
    vec3 dp1perp = cross(n, dp1);
    T = (dp2perp * duv1.x + dp1perp * duv2.x) * sign_det;
    B = (dp2perp * duv1.y + dp1perp * duv2.y) * sign_det;
    float max_len2 = max(dot(T, T), dot(B, B));
    if (max_len2 < 1e-20) return false;
    float invmax = inversesqrt(max_len2);
    T *= invmax;
    B *= invmax;
    return true;
}

float sample_rel_height(vec2 p, float tex_layer, vec2 duv1, vec2 duv2, float local_mean)
{
    float h = textureGrad(height_map, vec3(p, tex_layer), duv1, duv2).r;
    return clamp(0.5 + (h - local_mean) * 2.5, 0.0, 1.0);
}

vec2 parallax_uv(vec2 base_uv, float tex_layer, vec2 duv1, vec2 duv2,
                 vec3 V, vec3 T, vec3 B, vec3 n, float view_z,
                 float local_mean, float border_fade, out float out_rel_h)
{
    float NdotV = dot(V, n);
    float dist_fade = smoothstep(22.0, 3.0, view_z);
    float scale = 0.068 * dist_fade * smoothstep(0.15, 0.45, NdotV) * border_fade;
    float start_h = sample_rel_height(base_uv, tex_layer, duv1, duv2, local_mean);
    if (scale < 0.0005) {
        out_rel_h = start_h;
        return base_uv;
    }
    vec2 v_dir = vec2(dot(V, T), dot(V, B)) / max(NdotV, 0.30);
    float edge = min(min(base_uv.x, 1.0 - base_uv.x), min(base_uv.y, 1.0 - base_uv.y));
    float max_allowed = min(0.072, max(edge - 0.004, 0.0) * 0.78);
    vec2 max_shift = -v_dir * scale;
    float shift_len = length(max_shift);
    if (shift_len > max_allowed && shift_len > 1e-6)
        max_shift *= (max_allowed / shift_len);
    if (max_allowed < 0.0005) {
        out_rel_h = start_h;
        return base_uv;
    }

    int steps = int(mix(6.0, 12.0, dist_fade));
    float layer_step = 1.0 / float(steps);
    vec2 uv_step = max_shift * layer_step;
    vec2 cur_uv = base_uv;
    float cur_depth = 0.0;
    float cur_h = 1.0 - start_h;
    vec2 prev_uv = cur_uv;
    float prev_diff = cur_h - cur_depth;

    for (int i = 0; i < 12; ++i) {
        if (i >= steps || cur_depth >= cur_h) break;
        prev_uv = cur_uv;
        prev_diff = cur_h - cur_depth;
        cur_uv += uv_step;
        cur_depth += layer_step;
        cur_h = 1.0 - sample_rel_height(cur_uv, tex_layer, duv1, duv2, local_mean);
    }
    float after_diff = cur_h - cur_depth;
    float denom = prev_diff - after_diff;
    float weight = denom > 1e-5 ? clamp(prev_diff / denom, 0.0, 1.0) : 0.0;
    vec2 final_uv = mix(prev_uv, cur_uv, weight);
    out_rel_h = sample_rel_height(final_uv, tex_layer, duv1, duv2, local_mean);
    return final_uv;
}

float height_self_shadow(vec2 sample_uv, float tex_layer, vec2 duv1, vec2 duv2,
                         float start_h, float local_mean, float border_fade,
                         vec3 L, vec3 T, vec3 B, vec3 n, float view_z)
{
    float NdotL = dot(L, n);
    float fade = smoothstep(22.0, 4.0, view_z) * border_fade;
    if (NdotL <= 0.08 || fade < 0.01) return 1.0;
    float edge = min(min(sample_uv.x, 1.0 - sample_uv.x), min(sample_uv.y, 1.0 - sample_uv.y));
    float max_allowed = min(0.055, max(edge - 0.004, 0.0) * 0.75);
    if (max_allowed < 0.0005) return 1.0;
    vec2 l_dir = vec2(dot(L, T), dot(L, B)) / max(NdotL, 0.40);
    vec2 max_step = l_dir * (0.052 * fade);
    float step_len = length(max_step);
    if (step_len > max_allowed && step_len > 1e-6)
        max_step *= (max_allowed / step_len);

    float shadow = 0.0;
    for (int i = 1; i <= 4; ++i) {
        float t = float(i) * 0.25;
        vec2 suv = sample_uv + max_step * t;
        float h = sample_rel_height(suv, tex_layer, duv1, duv2, local_mean);
        float ray_h = start_h + t * 0.55;
        shadow = max(shadow, clamp((h - ray_h) * 3.2, 0.0, 1.0));
    }
    return 1.0 - shadow * 0.55 * fade;
}

float ggx_specular(vec3 N, vec3 V, vec3 L, float roughness)
{
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return 0.0;
    float NdotV = max(dot(N, V), 0.001);
    vec3 H = normalize(L + V);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);
    float a = roughness * roughness;
    float a2 = a * a;
    float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    float D = a2 / (3.14159265 * denom * denom + 1e-6);
    float k = (roughness + 1.0);
    k = (k * k) * 0.125;
    float G = (NdotV / (NdotV * (1.0 - k) + k)) * (NdotL / (NdotL * (1.0 - k) + k));
    float F = 0.04 + 0.96 * pow(1.0 - VdotH, 5.0);
    return (D * G * F) / (4.0 * NdotV * NdotL + 1e-4) * NdotL;
}

vec3 eval_dynamic_lights(vec3 lin_albedo, vec3 N, vec3 V, float roughness, vec3 view_pos)
{
    int count = int(scene.light_meta.x + 0.5);
    vec3 accum = vec3(0.0);
    for (int i = 0; i < 16; ++i) {
        if (i >= count) break;
        vec3 to_l = scene.lights[i].pos_radius.xyz - view_pos;
        float r = scene.lights[i].pos_radius.w;
        float d2 = dot(to_l, to_l);
        if (d2 >= r * r) continue;
        float d = sqrt(max(d2, 1e-5));
        float w = max(1.0 - d / r, 0.0);
        float atten = (w * w) / (1.0 + d2 * 0.30) * scene.lights[i].color_intensity.w;
        vec3 L = to_l / d;
        float ndl = max(dot(N, L), 0.0);
        if (ndl <= 0.0) continue;
        float spec = ggx_specular(N, V, L, roughness) * 1.65;
        accum += scene.lights[i].color_intensity.rgb * atten * (lin_albedo * ndl * 0.95 + vec3(spec));
    }
    return accum;
}

vec3 tonemap_srgb(vec3 linear_col)
{
    vec3 excess = max(linear_col - vec3(0.78), vec3(0.0));
    vec3 mapped = min(linear_col, vec3(0.78)) + excess / (vec3(1.0) + excess * 2.2);
    return pow(clamp(mapped, vec3(0.0), vec3(1.0)), vec3(1.0 / 2.2));
}

float eval_sun_shadow(vec3 view_pos, vec3 n_geo, vec3 L)
{
    if (scene.shadow_meta.x < 0.5) return 1.0;
    float ndl = max(dot(n_geo, L), 0.0);
    vec3 p = view_pos + n_geo * (0.025 + 0.045 * (1.0 - ndl));
    float nx = dot(p, scene.shadow_row0.xyz) + scene.shadow_row0.w;
    float ny = dot(p, scene.shadow_row1.xyz) + scene.shadow_row1.w;
    float nz = dot(p, scene.shadow_row2.xyz) + scene.shadow_row2.w;
    vec2 suv = vec2(nx * 0.5 + 0.5, 0.5 - ny * 0.5);
    if (any(lessThanEqual(suv, vec2(0.002))) || any(greaterThanEqual(suv, vec2(0.998)))
        || nz <= 0.0 || nz >= 1.0)
        return 1.0;
    float edge = max(abs(nx), abs(ny));
    float fade = 1.0 - smoothstep(0.80, 0.98, edge);
    if (fade <= 0.0) return 1.0;
    float bias = 0.0014 + 0.0018 * (1.0 - ndl);
    float texel = scene.shadow_meta.y;
    float lit = 0.0;
    if (scene.shadow_meta.x > 1.5) {
        for (int oy = -1; oy <= 1; ++oy) {
            for (int ox = -1; ox <= 1; ++ox) {
                float d = texture(shadow_map, suv + vec2(ox, oy) * (texel * 1.15)).r;
                lit += (nz - bias <= d) ? 1.0 : 0.0;
            }
        }
        lit *= (1.0 / 9.0);
    } else {
        const vec2 offs[4] = vec2[4](
            vec2(-0.65, -0.35), vec2(0.35, -0.65),
            vec2(0.65,  0.35),  vec2(-0.35, 0.65)
        );
        for (int k = 0; k < 4; ++k) {
            float d = texture(shadow_map, suv + offs[k] * (texel * 1.25)).r;
            lit += (nz - bias <= d) ? 1.0 : 0.0;
        }
        lit *= 0.25;
    }
    return mix(1.0, mix(1.0 - scene.shadow_meta.z, 1.0, lit), fade);
}

void main()
{
    vec3 dp1 = dFdx(view);
    vec3 dp2 = dFdy(view);
    vec3 raw_n = cross(dp1, dp2);
    float magnitude = length(raw_n);
    vec3 n = magnitude > 1e-20 ? raw_n / magnitude : vec3(0.0, 0.0, -1.0);
    float sign_det = 1.0;
    if (dot(n, view) > 0.0) {
        n = -n;
        sign_det = -1.0;
    }
    normal = vec4(n, ao_receiver);

    int flags = int(scene.ground_color.w + 0.5);
    int dyn_count = int(scene.light_meta.x + 0.5);
    vec3 mat_n = n;
    float mat_r = (ao_receiver >= 0.5 && ao_receiver <= 1.5) ? 0.78 : 1.0;
    if (flags == 0 && dyn_count == 0 && scene.shadow_meta.x < 0.5) {
        color = texture(image, vec3(uv, layer)) * tint;
        if (color.a == 0.0) discard;
    } else {
        vec2 duv1 = dFdx(uv);
        vec2 duv2 = dFdy(uv);
        vec3 T, B;
        bool has_tbn = (flags & 5) != 0 && build_tbn(dp1, dp2, duv1, duv2, n, sign_det, T, B);
        bool has_height = (flags & 4) != 0 && has_tbn;
        float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
        float border_fade = smoothstep(0.01, 0.14, edge);
        vec2 sample_uv = uv;
        float local_mean = 0.5;
        float rel_h = 0.5;
        vec3 V = normalize(-view);
        if (has_height) {
            local_mean = mix(0.5, textureLod(height_map, vec3(uv, layer), 5.0).r, 0.45);
            sample_uv = parallax_uv(uv, layer, duv1, duv2, V,
                                    T, B, n, view.z, local_mean, border_fade, rel_h);
        }
        vec4 tex = textureGrad(image, vec3(sample_uv, layer), duv1, duv2);
        if (tex.a == 0.0) discard;
        vec3 N = n;
        if ((flags & 1) != 0 && has_tbn) {
            vec3 ts = textureGrad(normal_map, vec3(sample_uv, layer), duv1, duv2).xyz * 2.0 - 1.0;
            ts.xy *= 1.85;
            ts.z = max(ts.z, 0.08);
            ts = normalize(ts);
            N = normalize(T * ts.x + B * (-ts.y * scene.sky_color.w) + n * ts.z);
        }
        float roughness = 0.82;
        if ((flags & 2) != 0) {
            float raw_r = textureGrad(roughness_map, vec3(sample_uv, layer), duv1, duv2).r;
            roughness = mix(0.12, 0.96, smoothstep(0.10, 0.70, raw_r));
        }
        mat_n = N;
        mat_r = (ao_receiver >= 0.5 && ao_receiver <= 1.5) ? roughness : 1.0;
        float shadow = 1.0;
        if (has_height) {
            vec3 L_sh = scene.up_view.w > 0.5
                ? normalize(scene.sun_view.xyz)
                : normalize(-view + vec3(0.0, 0.20, 0.0));
            shadow = height_self_shadow(sample_uv, layer, duv1, duv2, rel_h,
                                        local_mean, border_fade, L_sh, T, B, n, view.z);
        }
        if (scene.up_view.w > 0.5 && scene.shadow_meta.x > 0.5) {
            shadow *= eval_sun_shadow(view, n, normalize(scene.sun_view.xyz));
        }
        float cavity = has_height ? clamp(0.70 + rel_h * 0.56, 0.70, 1.15) : 1.0;
        vec3 lin_albedo = pow(max(tex.rgb, vec3(0.0)), vec3(2.2));
        vec3 tint_lin = pow(max(tint.rgb, vec3(0.0)), vec3(2.2));
        vec3 lit_lin;

        if (scene.up_view.w > 0.5) {
            vec3 L = normalize(scene.sun_view.xyz);
            vec3 U = normalize(scene.up_view.xyz);
            float key_w = max(scene.sun_view.w, 0.58);
            float sky_g = 0.5 + 0.5 * dot(n, U);
            float sky_p = 0.5 + 0.5 * dot(N, U);
            vec3 lit_geo = mix(mix(scene.ground_color.rgb, scene.sky_color.rgb, sky_g),
                               vec3(max(dot(n, L), 0.0)), key_w);
            vec3 lit_pbr = mix(mix(scene.ground_color.rgb, scene.sky_color.rgb, sky_p),
                               vec3(max(dot(N, L), 0.0) * shadow), key_w);
            vec3 relief = clamp(lit_pbr / max(lit_geo, vec3(0.08)), vec3(0.30), vec3(1.85));
            lit_lin = lin_albedo * tint_lin * pow(relief, vec3(2.2)) * cavity;
            float spec = ggx_specular(N, V, L, roughness) * (scene.sun_view.w * 2.2) * shadow;
            float gloss = 1.0 - roughness;
            float fresnel = 0.04 + 0.96 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
            vec3 sky_lin = pow(max(scene.sky_color.rgb, vec3(0.0)), vec3(2.2));
            vec3 env_spec = sky_lin * fresnel * (gloss * gloss * gloss) * 0.40
                          * (0.35 + 0.65 * sky_p) * cavity;
            lit_lin += vec3(1.0, 0.96, 0.88) * spec + env_spec;
        } else {
            vec3 L = normalize(-view + vec3(0.0, 0.20, 0.0));
            float relief = mix(1.0, clamp(max(dot(N, L), 0.0) * shadow / max(dot(n, L), 0.14), 0.30, 1.85), 0.75);
            lit_lin = lin_albedo * tint_lin * pow(vec3(relief), vec3(2.2)) * cavity;
        }
        if (dyn_count > 0) {
            lit_lin += eval_dynamic_lights(lin_albedo, N, V, roughness, view);
        }
        color = vec4(tonemap_srgb(lit_lin), tex.a * tint.a);
    }

    material_out = vec4(mat_n * 0.5 + 0.5, mat_r);
    float depth = any(notEqual(plane, vec3(0.0)))
        ? dot(plane, vec3(gl_FragCoord.xy, 1.0)) : gl_FragCoord.z;
    gl_FragDepth = depth;
    depth_out = depth;
}
