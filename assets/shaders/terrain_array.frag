#version 450

layout(early_fragment_tests) in;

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
    vec4 light_meta;   /* x: active dynamic light count, y: smooth lighting enabled, z: 2D model PBR mask, w: time (s) */
    PointLight lights[16];
    vec4 shadow_row0;
    vec4 shadow_row1;
    vec4 shadow_row2;
    vec4 shadow_meta;  /* x: shadow quality (0=off,1=med,2=high), y: 1/res, z: strength, w: rt_mode */
} scene;

layout(location = 0) in vec3 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) in vec3 view;
layout(location = 3) in vec3 smooth_normal;
layout(location = 4) in float sun_vis;
layout(location = 5) in vec3 world_pos;
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 normal;
/* The window-space depth as a colour output; see flight.frag. */
layout(location = 2) out float depth_out;
layout(location = 3) out vec4 material_out;

bool build_tbn(vec3 dp1, vec3 dp2, vec2 duv1, vec2 duv2, vec3 n_geo, vec3 n_base,
               float sign_det, out vec3 T, out vec3 B)
{
    vec3 dp2perp = cross(dp2, n_geo);
    vec3 dp1perp = cross(n_geo, dp1);
    T = (dp2perp * duv1.x + dp1perp * duv2.x) * sign_det;
    B = (dp2perp * duv1.y + dp1perp * duv2.y) * sign_det;
    float max_len2 = max(dot(T, T), dot(B, B));
    if (max_len2 < 1e-20) return false;
    float invmax = inversesqrt(max_len2);
    T *= invmax;
    B *= invmax;
    /* Re-orthogonalize tangent axes onto the smooth normal plane. */
    T = normalize(T - n_base * dot(T, n_base));
    B = normalize(B - n_base * dot(B, n_base));
    return true;
}

float sample_rel_height(vec2 p, float layer, vec2 duv1, vec2 duv2, float local_mean, int pom_mode)
{
    float h = textureGrad(height_map, vec3(p, layer), duv1, duv2).r;
    if (pom_mode == 1) {
        /* Machined Alien steel plates are dead-flat at the top (1.0); only genuine recessed
           hatches, vents, and panel grooves (h < 0.52) carve downward into the hull. */
        return smoothstep(0.10, 0.52, h);
    }
    if (pom_mode == 2) {
        /* Mine craters: sample a wide blurred mip (lod 3.5) so tiny bright pebbles never
           extrude into spiky stalagmites — only the smooth wide circular crater bowls
           recess cleanly downward while the rocky ground between craters stays level. */
        float lum = dot(textureLod(image, vec3(p, layer), 3.5).rgb, vec3(0.299, 0.587, 0.114));
        return smoothstep(0.10, 0.24, lum);
    }
    return clamp(0.5 + (h - local_mean) * 1.6, 0.0, 1.0);
}

vec2 parallax_uv(vec2 base_uv, float layer, vec2 duv1, vec2 duv2,
                 vec3 V, vec3 T, vec3 B, vec3 n, float view_z,
                 float local_mean, float border_fade, float pom_strength,
                 int pom_mode, out float out_rel_h)
{
    bool deep = (pom_mode != 0);
    float dist_fade = smoothstep(deep ? 24.0 : 14.0, 2.5, view_z);
    if (dist_fade < 0.01) {
        out_rel_h = sample_rel_height(base_uv, layer, duv1, duv2, local_mean, pom_mode);
        return base_uv;
    }
    float NdotV = dot(V, n);
    float angle_fade = (pom_mode == 1) ? smoothstep(0.18, 0.56, NdotV) : smoothstep(0.32, 0.72, NdotV);
    float scale = pom_strength * dist_fade * angle_fade * border_fade;
    float start_h = sample_rel_height(base_uv, layer, duv1, duv2, local_mean, pom_mode);
    if (scale < 0.0005) {
        out_rel_h = start_h;
        return base_uv;
    }
    vec2 v_dir = vec2(dot(V, T), dot(V, B)) / max(NdotV, deep ? 0.48 : 0.62);
    float edge = min(min(base_uv.x, 1.0 - base_uv.x), min(base_uv.y, 1.0 - base_uv.y));
    float max_allowed = min(pom_strength, max(edge - 0.004, 0.0) * 0.78);
    vec2 max_shift = -v_dir * scale;
    float shift_len = length(max_shift);
    if (shift_len > max_allowed && shift_len > 1e-6)
        max_shift *= (max_allowed / shift_len);
    if (max_allowed < 0.0005) {
        out_rel_h = start_h;
        return base_uv;
    }

    int steps = deep ? int(mix(8.0, 18.0, dist_fade)) : int(mix(4.0, 8.0, dist_fade));
    float layer_step = 1.0 / float(steps);
    vec2 uv_step = max_shift * layer_step;
    vec2 cur_uv = base_uv;
    float cur_depth = 0.0;
    float cur_h = 1.0 - start_h;
    vec2 prev_uv = cur_uv;
    float prev_depth = 0.0;
    float prev_diff = cur_h - cur_depth;

    for (int i = 0; i < 18; ++i) {
        if (i >= steps || cur_depth >= cur_h) break;
        prev_uv = cur_uv;
        prev_depth = cur_depth;
        prev_diff = cur_h - cur_depth;
        cur_uv += uv_step;
        cur_depth += layer_step;
        cur_h = 1.0 - sample_rel_height(cur_uv, layer, duv1, duv2, local_mean, pom_mode);
    }
    vec2 final_uv;
    if (deep && cur_depth >= cur_h) {
        /* 3-step binary refinement eliminates horizontal slicing on steep recessed walls/craters. */
        vec2 lo_uv = prev_uv;
        vec2 hi_uv = cur_uv;
        float lo_d = prev_depth;
        float hi_d = cur_depth;
        for (int b = 0; b < 3; ++b) {
            vec2 mid_uv = 0.5 * (lo_uv + hi_uv);
            float mid_d = 0.5 * (lo_d + hi_d);
            float mid_h = 1.0 - sample_rel_height(mid_uv, layer, duv1, duv2, local_mean, pom_mode);
            if (mid_d >= mid_h) {
                hi_uv = mid_uv;
                hi_d = mid_d;
            } else {
                lo_uv = mid_uv;
                lo_d = mid_d;
            }
        }
        final_uv = 0.5 * (lo_uv + hi_uv);
    } else {
        float after_diff = cur_h - cur_depth;
        float denom = prev_diff - after_diff;
        float weight = denom > 1e-5 ? clamp(prev_diff / denom, 0.0, 1.0) : 0.0;
        final_uv = mix(prev_uv, cur_uv, weight);
    }
    out_rel_h = sample_rel_height(final_uv, layer, duv1, duv2, local_mean, pom_mode);
    return final_uv;
}

float height_self_shadow(vec2 sample_uv, float layer, vec2 duv1, vec2 duv2,
                         float start_h, float local_mean, float border_fade,
                         vec3 L, vec3 T, vec3 B, vec3 n, float view_z,
                         int pom_mode)
{
    bool deep = (pom_mode != 0);
    float fade = smoothstep(deep ? 22.0 : 12.0, 3.0, view_z) * border_fade;
    if (fade < 0.01) return 1.0;
    float NdotL = dot(L, n);
    if (NdotL <= 0.08) return 1.0;
    float edge = min(min(sample_uv.x, 1.0 - sample_uv.x), min(sample_uv.y, 1.0 - sample_uv.y));
    float max_lim = (pom_mode == 2) ? 0.042 : (deep ? 0.060 : 0.055);
    float max_allowed = min(max_lim, max(edge - 0.004, 0.0) * 0.78);
    if (max_allowed < 0.0005) return 1.0;
    vec2 l_dir = vec2(dot(L, T), dot(L, B)) / max(NdotL, 0.40);
    vec2 max_step = l_dir * (((pom_mode == 2) ? 0.040 : (deep ? 0.058 : 0.052)) * fade);
    float step_len = length(max_step);
    if (step_len > max_allowed && step_len > 1e-6)
        max_step *= (max_allowed / step_len);

    int taps = deep ? 5 : 3;
    float inv_taps = 1.0 / float(taps);
    float ray_slope = (pom_mode == 2) ? 0.38 : (deep ? 0.45 : 0.55);
    float shadow = 0.0;
    for (int i = 1; i <= 5; ++i) {
        if (i > taps) break;
        float t = float(i) * inv_taps;
        vec2 suv = sample_uv + max_step * t;
        float h = sample_rel_height(suv, layer, duv1, duv2, local_mean, pom_mode);
        float ray_h = start_h + t * ray_slope;
        shadow = max(shadow, clamp((h - ray_h) * (deep ? 4.2 : 3.2), 0.0, 1.0));
    }
    return 1.0 - shadow * ((pom_mode == 2) ? 0.84 : (deep ? 0.75 : 0.55)) * fade;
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

/* Soft filmic highlight shoulder: leaves [0..0.78] untouched to keep original
   midtones faithful, and smoothly rolls off bright flashes/specular above it. */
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
    if (scene.shadow_meta.x > 1.5 && view_pos.z < 7.5) {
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

/* World-space micro-facet sparkle for sunlit snow crystals.
   Uses crisp circular cell glints with view-dependent micro-facets so tiny
   ice crystals twinkle naturally as the ship flies over sunlit snow. */
float micro_facet_sparkle(vec2 xz, vec3 H_ts, float scale, float power, float threshold)
{
    vec2 g = xz * scale;
    vec2 cell = floor(g);
    vec2 f = fract(g) - 0.5;
    float dot_mask = smoothstep(0.42, 0.08, length(f));
    vec2 h = fract(sin(vec2(
        dot(cell, vec2(127.1, 311.7)),
        dot(cell, vec2(269.5, 183.3))
    )) * 43758.5453);
    vec3 fn = normalize(vec3((h.x - 0.5) * 1.45, (h.y - 0.5) * 1.45, 0.78));
    float spec = pow(max(dot(H_ts, fn), 0.0), power);
    return smoothstep(threshold, 0.96, spec) * dot_mask;
}

vec3 rock_vnoise(vec2 p);

/* Smooth rolling sand-dune undulation derived from a low-frequency mip (lod 3.5)
   of the original desert texture: bright patches swell smoothly into sunlit dune
   crests, dark patches dip into soft shadowed troughs (zero noisy mud bumps). */
vec3 sand_dune_undulation(vec2 uv_p, float layer)
{
    const float eps = 0.042;
    const vec3 luma = vec3(0.299, 0.587, 0.114);
    float hc = dot(textureLod(image, vec3(uv_p, layer), 3.5).rgb, luma);
    float hx1 = dot(textureLod(image, vec3(clamp(uv_p + vec2(eps, 0.0), 0.01, 0.99), layer), 3.5).rgb, luma);
    float hx0 = dot(textureLod(image, vec3(clamp(uv_p - vec2(eps, 0.0), 0.01, 0.99), layer), 3.5).rgb, luma);
    float hy1 = dot(textureLod(image, vec3(clamp(uv_p + vec2(0.0, eps), 0.01, 0.99), layer), 3.5).rgb, luma);
    float hy0 = dot(textureLod(image, vec3(clamp(uv_p - vec2(0.0, eps), 0.01, 0.99), layer), 3.5).rgb, luma);
    float h_mean = 0.25 * (hx1 + hx0 + hy1 + hy0);
    /* Broad, smooth rolling dune slope gradient + pronounced dune swell height. */
    vec2 grad = vec2(hx1 - hx0, hy1 - hy0) * 9.5;
    float swell = clamp((hc - h_mean) * 8.5, -1.0, 1.0);
    return vec3(grad, swell);
}

/* World-space wind-carved desert sand ripples + fine dry sand micro-grain.
   Asymmetric wave profile (steeper lee face, gentler windward slope) with organic
   value-noise warp so ripples curve naturally across dunes.
   Returns xy = normal gradient (dh/dx, dh/dz), z = signed ripple height [-1, 1]. */
vec3 sand_surface_eval(vec2 xz)
{
    float warp = (rock_vnoise(xz * 0.55).x - 0.5) * 3.8
               + (rock_vnoise(xz * 1.35 + vec2(4.1, 2.7)).x - 0.5) * 1.4;
    float p1 = xz.x * 10.5 + xz.y * 4.4 + warp;
    float p2 = xz.x * 16.5 - xz.y * 5.8 - warp * 0.7;
    /* Asymmetric desert ripple profile: sin(p) + 0.30*sin(2p) -> steeper leeward edge. */
    float h1 = (sin(p1) + 0.30 * sin(2.0 * p1)) * 0.77;
    float d1 = (cos(p1) + 0.60 * cos(2.0 * p1)) * 0.72;
    float h2 = sin(p2) * 0.23;
    float d2 = cos(p2) * 0.22;
    vec2 grad = vec2(d1 * 0.92 + d2 * 0.85, d1 * 0.39 - d2 * 0.30);
    return vec3(grad, clamp(h1 + h2, -1.0, 1.0));
}

/* World-space thick, fluffy powder-snow pillows + fine soft snow grain
   (isotropic rotated value noise so snow feels deep, soft and scoopable, not ridged crust).
   Returns xy = normal gradient (dh/dx, dh/dz), z = signed pillow height [-1, 1]. */
vec3 snow_surface_eval(vec2 xz)
{
    const mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    /* Broad plush snowdrifts + medium soft snow pillows + fine powdery grain. */
    vec3 n1 = rock_vnoise(xz * 2.8 + vec2(3.1, 8.7));
    vec3 n2 = rock_vnoise(rot * (xz * 7.4 + vec2(11.3, 5.2)));
    vec3 n3 = rock_vnoise(rot * (rot * (xz * 22.0 + vec2(6.8, 17.4))));

    /* Smooth rounded pillow profile (soft domes, gentle depressions). */
    float p1 = smoothstep(0.08, 0.92, n1.x);
    float p2 = smoothstep(0.12, 0.88, n2.x);
    float h = (p1 * 0.56 + p2 * 0.30 + n3.x * 0.14) * 2.0 - 1.0;

    vec2 g2 = transpose(rot) * n2.yz;
    vec2 g3 = transpose(rot) * (transpose(rot) * n3.yz);
    vec2 grad = n1.yz * 0.62 + g2 * 0.34 + g3 * 0.16;
    return vec3(grad, h);
}

/* World-space soft tundra-moss cushion tufts + dense velvety micro-fuzz.
   Returns xy = normal gradient (dh/dx, dh/dz), z = signed cushion height [-1, 1]. */
vec3 moss_surface_eval(vec2 xz)
{
    float w1 = sin(xz.x * 1.4 + xz.y * 1.1) * 0.65 + cos(xz.x * 0.8 - xz.y * 1.7) * 0.45;
    /* Soft rounded cushions + fine velvety fuzz tufts (isotropic, never stripes). */
    float p1x = xz.x * 9.5 + w1 * 1.4;
    float p1y = xz.y * 9.5 - w1 * 1.2;
    float p2x = xz.x * 21.0 - xz.y * 12.5 + w1 * 0.9;
    float p2y = xz.x * 12.5 + xz.y * 21.0;
    float p3  = xz.x * 46.0 + xz.y * 39.0 + sin(xz.x * 31.0 - xz.y * 33.0) * 1.2;
    float p4  = xz.x * 78.0 - xz.y * 67.0;

    float c1 = sin(p1x) * sin(p1y);
    float c2 = sin(p2x) * sin(p2y);
    float c3 = sin(p3);
    float c4 = sin(p4);
    float h = c1 * 0.44 + c2 * 0.28 + c3 * 0.18 + c4 * 0.10;

    float gx = cos(p1x) * sin(p1y) * 0.44
             + (cos(p2x) * sin(p2y) * 0.86 + sin(p2x) * cos(p2y) * 0.51) * 0.28
             + cos(p3) * 0.18 * 0.76 + cos(p4) * 0.10 * 0.76;
    float gz = sin(p1x) * cos(p1y) * 0.44
             + (-cos(p2x) * sin(p2y) * 0.51 + sin(p2x) * cos(p2y) * 0.86) * 0.28
             + cos(p3) * 0.18 * 0.65 - cos(p4) * 0.10 * 0.65;
    return vec3(gx, gz, h);
}

float rock_hash(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453123);
}

/* Smooth 2D value noise returning (value, d/dx, d/dy) analytically. */
vec3 rock_vnoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    vec2 du = 6.0 * f * (1.0 - f);
    float a = rock_hash(i);
    float b = rock_hash(i + vec2(1.0, 0.0));
    float c = rock_hash(i + vec2(0.0, 1.0));
    float d = rock_hash(i + vec2(1.0, 1.0));
    float k0 = a;
    float k1 = b - a;
    float k2 = c - a;
    float k3 = a - b - c + d;
    float val = k0 + k1 * u.x + k2 * u.y + k3 * u.x * u.y;
    vec2 grad = du * vec2(k1 + k3 * u.y, k2 + k3 * u.x);
    return vec3(val, grad);
}

/* Organic isotropic mountain rock fBM (zero parallel stripes or tiling lines).
   Returns xy = normal gradient (dh/dx, dh/dz), z = signed ridge/crevice height [-1, 1]. */
vec3 rock_surface_eval(vec2 xz, float slope)
{
    /* Rotate each octave by an irrational angle so no axis-aligned lines can form. */
    const mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    vec2 p1 = xz * 4.5;
    vec3 n1 = rock_vnoise(p1);
    vec2 p2 = rot * (xz * 10.7 + vec2(13.4, 7.1));
    vec3 n2 = rock_vnoise(p2);
    vec2 p3 = rot * (rot * (xz * 23.3 + vec2(4.2, 19.8)));
    vec3 n3 = rock_vnoise(p3);

    float h = (n1.x * 0.52 + n2.x * 0.31 + n3.x * 0.17) * 2.0 - 1.0;
    vec2 g2 = transpose(rot) * n2.yz;
    vec2 g3 = transpose(rot) * (transpose(rot) * n3.yz);
    vec2 grad = (n1.yz * 0.52 + g2 * 0.31 + g3 * 0.17) * (0.85 + slope * 0.55);
    return vec3(grad, h);
}

/* World-space Canyon wind-eroded sandstone strata driven by world_y:
   smooth, sweeping sedimentary bands rather than lumpy rubble.
   Returns x = vertical ledge slope (along world_up), y = band shade [-1, 1],
   z = warm/ochre sediment tint selector [0, 1]. */
vec3 canyon_strata_eval(vec3 wpos)
{
    /* Broad, sweeping geological curves so sandstone layers flow smoothly. */
    float undul = (rock_vnoise(wpos.xz * 0.28).x - 0.5) * 1.15
                + (rock_vnoise(wpos.xz * 0.85 + vec2(7.3, 2.9)).x - 0.5) * 0.25;
    float y = wpos.y + undul;
    /* Smooth wind-carved sandstone beds (broad + medium, no noisy high-freq rubble). */
    float b1 = sin(y * 2.4 + sin(y * 0.9) * 0.8);
    float b2 = sin(y * 6.2 + 1.5);
    float shade = b1 * 0.65 + b2 * 0.35;
    float dy = cos(y * 2.4 + sin(y * 0.9) * 0.8) * 0.55
             + cos(y * 6.2 + 1.5) * 0.32;
    float tint_sel = clamp(0.5 + 0.5 * sin(y * 1.5 + 0.6), 0.0, 1.0);
    return vec3(dy, shade, tint_sel);
}

/* World-space steppe / plateau grass with dense tufted blades and rolling wind waves.
   Returns xy = normal gradient, z = blade/wind height [-1, 1]. */
vec3 grass_surface_eval(vec2 xz, float time)
{
    const mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    /* Slow rolling wind gust waves travelling across the green canyon plateaus. */
    float w_warp = (rock_vnoise(xz * 0.35).x - 0.5) * 2.4;
    float gust = sin(xz.x * 0.72 + xz.y * 0.46 - time * 1.55 + w_warp);
    float gust2 = sin(xz.x * 1.45 - xz.y * 0.85 - time * 2.20 - w_warp * 0.6);
    float wind = gust * 0.68 + gust2 * 0.32;

    /* Dense tufted grass clumps + crisp fine blades (stretched slightly with wind). */
    vec3 c1 = rock_vnoise(vec2(xz.x * 12.0 + wind * 0.22, xz.y * 16.0));
    vec3 b1 = rock_vnoise(vec2(xz.x * 28.0 + wind * 0.30, xz.y * 52.0));
    vec3 b2 = rock_vnoise(rot * vec2(xz.x * 46.0 - wind * 0.20, xz.y * 74.0));
    vec2 grad = c1.yz * 0.32 + b1.yz * 0.40 + (transpose(rot) * b2.yz) * 0.28;
    grad += vec2(0.38, 0.24) * wind;
    float blade_h = (c1.x * 0.35 + b1.x * 0.40 + b2.x * 0.25) * 2.0 - 1.0;
    return vec3(grad, clamp(blade_h * 0.72 + wind * 0.42, -1.0, 1.0));
}

/* World-space brushed spacecraft hull steel micro-grain (anisotropic fine milling
   lines + subtle machined plate sheen, zero rock/stone lumpiness).
   Returns xy = brushed normal gradient, z = subtle machined tonal variation [-1, 1]. */
vec3 steel_hull_eval(vec2 xz)
{
    /* Fine brushed steel streaks along two orthogonal hull axes. */
    vec3 b1 = rock_vnoise(vec2(xz.x * 16.0, xz.y * 92.0));
    vec3 b2 = rock_vnoise(vec2(xz.x * 84.0, xz.y * 18.0 + 7.3));
    float val = (b1.x * 0.65 + b2.x * 0.35) * 2.0 - 1.0;
    vec2 grad = b1.yz * vec2(0.18, 0.55) + b2.yz * vec2(0.35, 0.12);
    return vec3(grad, val);
}

/* Periodic (16-tile) multi-wave water ripple gradient (dh/dx, dh/dz) and crest height. */
vec2 water_ripple_grad(vec2 p, float t, out float crest)
{
    const float k_scale = 6.28318530718 / 16.0;
    vec2 k1 = vec2(5.0, 3.0) * k_scale;
    vec2 k2 = vec2(-4.0, 7.0) * k_scale;
    vec2 k3 = vec2(11.0, -9.0) * k_scale;
    vec2 k4 = vec2(-13.0, -7.0) * k_scale;
    float p1 = dot(p, k1) + t * 1.55;
    float p2 = dot(p, k2) - t * 2.05;
    float p3 = dot(p, k3) + t * 2.85;
    float p4 = dot(p, k4) - t * 3.45;
    crest = sin(p1) * 0.40 + sin(p2) * 0.30 + sin(p3) * 0.18 + sin(p4) * 0.12;
    vec2 g = normalize(k1) * (cos(p1) * 0.185)
           + normalize(k2) * (cos(p2) * 0.145)
           + normalize(k3) * (cos(p3) * 0.095)
           + normalize(k4) * (cos(p4) * 0.068);
    return g;
}

/* Slow, viscous periodic (16-tile) lava convection gradient and travelling heat wave. */
void lava_flow_eval(vec2 p, float t, out vec2 grad, out float pulse)
{
    const float k_scale = 6.28318530718 / 16.0;
    vec2 k1 = vec2(4.0, 3.0) * k_scale;
    vec2 k2 = vec2(-3.0, 5.0) * k_scale;
    vec2 k3 = vec2(7.0, -6.0) * k_scale;
    float p1 = dot(p, k1) + t * 0.95;
    float p2 = dot(p, k2) - t * 1.25;
    float p3 = dot(p, k3) + t * 1.75;
    grad = normalize(k1) * (cos(p1) * 0.16)
         + normalize(k2) * (cos(p2) * 0.13)
         + normalize(k3) * (cos(p3) * 0.09);
    float w = sin(p1) * 0.50 + sin(p2) * 0.35 + sin(p3) * 0.15;
    pulse = clamp(0.5 + 0.5 * w, 0.0, 1.0);
}

/* Cellular boiling lava bubbles: small round domes swell smoothly on flat molten pools,
   glow fiery orange-yellow at peak, then pop. Returns xy = dome normal, z = bubble heat [0, 1]. */
vec3 lava_bubbles_eval(vec2 p, float t)
{
    vec2 total_grad = vec2(0.0);
    float total_heat = 0.0;
    for (int layer = 0; layer < 2; ++layer) {
        float sc = (layer == 0) ? 5.5 : 10.5;
        vec2 gp = p * sc + vec2(float(layer) * 13.7, float(layer) * 7.3);
        vec2 cell = floor(gp);
        vec2 f = fract(gp) - 0.5;
        vec2 h = fract(sin(vec2(
            dot(cell, vec2(127.1, 311.7)),
            dot(cell, vec2(269.5, 183.3))
        )) * 43758.5453);
        vec2 center = (h - 0.5) * 0.44;
        vec2 d = f - center;
        float r = length(d);
        /* Periodic bubble life cycle: swell (0..0.72), peak/burst (0.72..0.92), fade. */
        float speed = (layer == 0) ? (0.45 + h.x * 0.35) : (0.70 + h.y * 0.45);
        float phase = fract(t * speed + h.x * 6.2831 + h.y * 3.17);
        float swell = smoothstep(0.08, 0.68, phase) * smoothstep(0.95, 0.78, phase);
        float radius = (0.09 + 0.13 * h.y) * (0.35 + 0.65 * smoothstep(0.08, 0.72, phase));
        float nr = r / max(radius, 0.001);
        if (nr < 1.0 && swell > 0.001) {
            float dome = sqrt(max(1.0 - nr * nr, 0.0));
            float burst = smoothstep(0.68, 0.86, phase) * smoothstep(0.96, 0.84, phase);
            float ring = smoothstep(0.50, 0.88, nr) * smoothstep(1.0, 0.88, nr) * burst;
            vec2 dir = (r > 1e-4) ? (d / r) : vec2(0.0);
            float w = (layer == 0) ? 1.0 : 0.70;
            total_grad += dir * (nr * swell * 1.15 * w);
            total_heat = max(total_heat, clamp((dome * 0.60 * swell + ring * 1.10) * w, 0.0, 1.0));
        }
    }
    return vec3(total_grad, total_heat);
}

void main()
{
    vec3 dp1 = dFdx(view);
    vec3 dp2 = dFdy(view);
    vec3 raw_n = cross(dp1, dp2);
    float magnitude = length(raw_n);
    vec3 n_geo = magnitude > 1e-20 ? raw_n / magnitude : vec3(0.0, 0.0, -1.0);
    float sign_det = 1.0;
    if (dot(n_geo, view) > 0.0) {
        n_geo = -n_geo;
        sign_det = -1.0;
    }

    float sn_len = length(smooth_normal);
    bool has_smooth = sn_len > 0.1;
    vec3 n_base = has_smooth ? (smooth_normal / sn_len) : n_geo;
    if (has_smooth && dot(n_base, view) > 0.0) n_base = -n_base;
    normal = vec4(n_base, 1.0);

    int flags = int(scene.ground_color.w + 0.5);
    int dyn_count = int(scene.light_meta.x + 0.5);
    bool is_water = (sun_vis > 1.5 && sun_vis < 3.5);
    bool is_lava = (sun_vis > 3.5);
    float anim_time = scene.light_meta.w;
    bool enhanced = flags != 0 || scene.light_meta.y > 0.5 || dyn_count > 0
                 || scene.shadow_meta.x > 0.5 || is_water || is_lava;
    vec3 mat_n = n_base;
    float mat_r = 0.82;
    if (!enhanced) {
        color = texture(image, uv) * tint;
    } else {
        vec2 duv1 = dFdx(uv.xy);
        vec2 duv2 = dFdy(uv.xy);
        vec3 T, B;
        bool has_tbn = ((flags & 5) != 0 || is_water || is_lava)
            && build_tbn(dp1, dp2, duv1, duv2, n_geo, n_base, sign_det, T, B);
        bool has_height = (flags & 4) != 0 && has_tbn;
        float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
        float border_fade = smoothstep(0.01, 0.14, edge);
        vec2 sample_uv = uv.xy;
        float local_mean = 0.5;
        float rel_h = 0.5;
        vec3 V = normalize(-view);

        vec2 world_xz = world_pos.xz;
        float water_mask = 0.0;
        vec2 water_grad = vec2(0.0);
        float water_fade = 0.0;
        float water_crest = 0.0;
        vec2 lava_grad = vec2(0.0);
        float lava_pulse = 0.0;
        float lava_molten = 0.0;
        float lava_bubble_heat = 0.0;
        float lava_fade_v = 0.0;
        if (is_water) {
            vec4 base_w = textureGrad(image, vec3(uv.xy, uv.z), duv1, duv2);
            float teal = min(base_w.g, base_w.b) - base_w.r;
            float blue_ratio = base_w.b - base_w.g * 0.65;
            water_mask = smoothstep(0.03, 0.11, teal) * smoothstep(0.0, 0.06, blue_ratio);
            if (water_mask > 0.5) has_height = false;
        }
        bool is_alien_hull = (flags & 8) != 0;
        bool is_desert_level = (flags & 16) != 0;
        bool is_mine_crater = (flags & 32) != 0;
        int pom_mode = is_alien_hull ? 1 : (is_mine_crater ? 2 : 0);
        if (has_height) {
            local_mean = mix(0.5, textureLod(height_map, vec3(uv.xy, uv.z), 5.0).r, 0.45);
            /* Deeper POM on Alien hulls (0.048), smooth warp-free crater bowls on Mine (0.028),
               milder on natural terrain (0.016). */
            float pom_strength = (pom_mode == 2) ? 0.028 : ((pom_mode == 1) ? 0.048 : 0.016);
            sample_uv = parallax_uv(uv.xy, uv.z, duv1, duv2, V,
                                    T, B, n_base, view.z, local_mean, border_fade,
                                    pom_strength, pom_mode, rel_h);
        }
        if (is_water && water_mask > 0.001) {
            water_fade = smoothstep(56.0, 4.0, view.z) * water_mask;
            water_grad = water_ripple_grad(world_xz, anim_time, water_crest);
            vec2 uv_off = vec2(water_grad.y, water_grad.x) * (0.20 * water_fade * border_fade);
            sample_uv = clamp(sample_uv + uv_off, vec2(0.002), vec2(0.998));
        } else if (is_lava) {
            lava_fade_v = smoothstep(54.0, 3.0, view.z);
            float lava_slope = (scene.up_view.w > 0.5)
                ? clamp(1.0 - max(dot(n_base, normalize(scene.up_view.xyz)), 0.0), 0.0, 1.0)
                : 0.0;
            /* Bubbles only form on flat/gently-sloped lava pools, never stretched on steep mountain walls. */
            float flat_pool = smoothstep(0.36, 0.10, lava_slope);
            lava_flow_eval(world_xz, anim_time, lava_grad, lava_pulse);
            vec3 bub = (flat_pool > 0.01) ? lava_bubbles_eval(world_xz, anim_time) : vec3(0.0);
            vec4 base_lava = textureGrad(image, vec3(sample_uv, uv.z), duv1, duv2);
            /* Smoothly match only genuinely hot glowing magma veins/pools (avoid brightening dark red crust). */
            float red_dom = base_lava.r - base_lava.b;
            float magma_energy = base_lava.r * 0.75 + base_lava.g * 0.45;
            lava_molten = smoothstep(0.36, 0.68, magma_energy)
                        * smoothstep(0.24, 0.46, red_dom)
                        * smoothstep(0.26, 0.08, base_lava.b);
            /* Viscous convection flow + subtle rising thermal heat-shimmer distortion. */
            vec2 shimmer = vec2(
                sin(world_xz.y * 14.0 - anim_time * 6.5 + world_xz.x * 5.0),
                cos(world_xz.x * 16.0 - anim_time * 7.2 - world_xz.y * 4.0)
            ) * 0.012;
            vec2 uv_off = (vec2(lava_grad.y, lava_grad.x) * 0.09 + shimmer) * (lava_molten * lava_fade_v * border_fade);
            sample_uv = clamp(sample_uv + uv_off, vec2(0.002), vec2(0.998));
            lava_grad = (lava_grad * 0.85 + bub.xy * (0.65 * flat_pool)) * lava_molten * lava_fade_v;
            lava_bubble_heat = bub.z * flat_pool * lava_molten * lava_fade_v;
        }
        vec4 tex = textureGrad(image, vec3(sample_uv, uv.z), duv1, duv2);
        /* Per-pixel live material masks for snow (Arctic) and sand (Desert),
           active only on outdoor terrain and automatically excluding water/lava,
           grey metal bunkers, green moss/grass, and dark rock. */
        float snow_mask = 0.0;
        float sand_mask = 0.0;
        float moss_mask = 0.0;
        float grass_mask = 0.0;
        float rock_mask = 0.0;
        float canyon_cliff_mask = 0.0;
        float hull_metal_mask = 0.0;
        float terrain_slope = 0.0;
        if (scene.up_view.w > 0.5)
            terrain_slope = clamp(1.0 - max(dot(n_base, normalize(scene.up_view.xyz)), 0.0), 0.0, 1.0);
        if (has_smooth && !is_lava && scene.up_view.w > 0.5) {
            float dry = is_water ? (1.0 - water_mask) : 1.0;
            float lum = dot(tex.rgb, vec3(0.299, 0.587, 0.114));
            float sat = max(tex.r, max(tex.g, tex.b)) - min(tex.r, min(tex.g, tex.b));
            if (is_alien_hull) {
                /* Alien spacecraft hull plating (APANEL*): exclusively machined steel —
                   never trigger natural snow/rock/sand/moss/grass shaders on Alien. */
                hull_metal_mask = smoothstep(0.28, 0.08, sat) * smoothstep(0.02, 0.08, lum) * dry;
            } else if (is_mine_crater) {
                /* Mine asteroid moon (GBUBBLE / MINETEX): cratered volcanic/mineral rock —
                   never treat greenish sulphur-rock crater rims as grass or moss. */
                rock_mask = smoothstep(0.68, 0.42, lum)
                          * smoothstep(0.03, 0.10, lum)
                          * smoothstep(0.32, 0.12, sat) * dry;
            } else {
                vec3 sky_check = pow(max(scene.sky_color.rgb, vec3(0.0)), vec3(2.2));
                float is_cold_sky = smoothstep(0.03, 0.14, sky_check.b - sky_check.r);
                /* Only cold Arctic ground (neutral/cool ground_color) uses tundra moss;
                   warm sandy/earthy levels like Canyon and Bughunt use spiky grass! */
                float is_arctic_moss = is_cold_sky
                                     * smoothstep(0.07, 0.01, scene.ground_color.r - scene.ground_color.b);
                snow_mask = smoothstep(0.68, 0.84, lum)
                          * smoothstep(0.15, 0.05, sat)
                          * smoothstep(-0.015, 0.025, tex.b - tex.r) * dry;
                float warm_earth = smoothstep(0.06, 0.16, tex.r - tex.b)
                                 * smoothstep(0.015, 0.08, tex.r - tex.g)
                                 * smoothstep(0.22, 0.36, lum)
                                 * smoothstep(0.86, 0.70, lum)
                                 * smoothstep(0.55, 0.35, sat) * dry;
                /* On Desert levels, BOTH flat floors and steep dune slopes are loose rolling sand;
                   on Canyon/other levels, flat warm earth is sand and steep walls are sandstone cliffs. */
                if (is_desert_level) {
                    sand_mask = warm_earth;
                    canyon_cliff_mask = 0.0;
                } else {
                    sand_mask = warm_earth * smoothstep(0.38, 0.14, terrain_slope);
                    canyon_cliff_mask = warm_earth * smoothstep(0.12, 0.36, terrain_slope);
                }

                float green_dom = tex.g - max(tex.r, tex.b);
                float green_veg = smoothstep(0.008, 0.052, green_dom)
                                * smoothstep(0.05, 0.14, lum)
                                * smoothstep(0.68, 0.44, lum) * dry;
                moss_mask = green_veg * is_arctic_moss;
                grass_mask = green_veg * (1.0 - is_arctic_moss);

                rock_mask = smoothstep(0.64, 0.42, lum)
                          * smoothstep(0.04, 0.12, lum)
                          * smoothstep(0.26, 0.10, sat)
                          * (1.0 - snow_mask) * (1.0 - green_veg)
                          * (1.0 - sand_mask) * (1.0 - canyon_cliff_mask) * dry;
            }
        }
        float detail_fade = smoothstep(32.0, 2.5, view.z);
        float snow_crest = 0.0;
        float sand_crest = 0.0;
        float sand_grain = 0.0;
        float sand_swell = 0.0;
        float moss_crest = 0.0;
        float grass_wind = 0.0;
        float rock_crest = 0.0;
        vec3 canyon_strata = vec3(0.0);
        float canyon_grain = 0.0;
        float steel_brush = 0.0;

        vec3 N = n_base;
        if ((flags & 1) != 0 && has_tbn) {
            vec3 ts = textureGrad(normal_map, vec3(sample_uv, uv.z), duv1, duv2).xyz * 2.0 - 1.0;
            /* Keep normal map near 1:1 physical strength on natural terrain,
               softer on sandstone cliffs, and sleek/flat on machined spacecraft steel plates. */
            float n_gain = mix(1.05, 0.20, water_mask);
            n_gain = mix(n_gain, 0.90, canyon_cliff_mask);
            n_gain = mix(n_gain, 0.42, sand_mask);
            n_gain = mix(n_gain, 0.72, hull_metal_mask);
            ts.xy *= n_gain;
            ts.z = max(ts.z, 0.08);
            ts = normalize(ts);
            N = normalize(T * ts.x + B * (-ts.y * scene.sky_color.w) + n_base * ts.z);
        }
        if (is_water && has_tbn && water_fade > 0.001) {
            N = normalize(N - B * (water_grad.x * water_fade * 1.35) - T * (water_grad.y * water_fade * 1.35));
        } else if (is_lava && has_tbn && lava_molten > 0.001) {
            N = normalize(N - B * lava_grad.x - T * lava_grad.y);
        } else if (has_tbn && detail_fade > 0.001) {
            if (snow_mask > 0.01) {
                vec3 sn = snow_surface_eval(world_xz);
                snow_crest = sn.z * snow_mask * detail_fade;
                vec2 sg = sn.xy * (0.68 * snow_mask * detail_fade);
                N = normalize(N - T * sg.x - B * sg.y);
            }
            if (sand_mask > 0.01) {
                /* Higher, smoother rolling dune undulations following the original desert patterns. */
                vec3 dune = sand_dune_undulation(sample_uv, uv.z);
                float dune_fade = smoothstep(52.0, 4.0, view.z) * border_fade * sand_mask;
                sand_swell = dune.z * dune_fade;
                vec2 dune_g = dune.xy * (1.30 * dune_fade);

                /* 3D-projected sand coordinates (mixes world_xz + world_y) so wind ripples and
                   fine loose sand grains stay crisp and unstretched even on steep dune slopes. */
                vec2 sand_p = vec2(world_xz.x + world_pos.y * 0.52, world_xz.y - world_pos.y * 0.48);
                vec3 sd = sand_surface_eval(sand_p);
                sand_crest = sd.z * sand_mask * detail_fade;
                vec2 dg = sd.xy * (0.82 * sand_mask * detail_fade);
                /* Multi-scale ultra-fine loose powdery sand grains, anti-aliased by fwidth. */
                float px_w = max(length(fwidth(sand_p)), 1e-5);
                float f_mid  = smoothstep(0.055, 0.012, px_w) * smoothstep(30.0, 2.0, view.z);
                float f_fine = smoothstep(0.026, 0.006, px_w) * smoothstep(18.0, 1.5, view.z);
                float f_xfine = smoothstep(0.013, 0.003, px_w) * smoothstep(10.0, 1.0, view.z);
                const mat2 srot = mat2(0.80, -0.60, 0.60, 0.80);
                vec3 g1 = rock_vnoise(sand_p * 68.0);
                vec3 g2 = rock_vnoise(srot * (sand_p * 145.0 + vec2(3.1, 7.4)));
                vec3 g3 = rock_vnoise(srot * (srot * (sand_p * 290.0 + vec2(9.7, 2.3))));
                float g_val = (g1.x - 0.5) * 0.45 * f_mid
                            + (g2.x - 0.5) * 0.55 * f_fine
                            + (g3.x - 0.5) * 0.50 * f_xfine;
                sand_grain = g_val * 2.0 * sand_mask;
                vec2 gg = (g1.yz * (0.34 * f_mid)
                         + (transpose(srot) * g2.yz) * (0.42 * f_fine)
                         + (transpose(srot) * (transpose(srot) * g3.yz)) * (0.36 * f_xfine))
                        * sand_mask;
                N = normalize(N - T * (dune_g.x + dg.x + gg.x) - B * (dune_g.y + dg.y + gg.y));
            }
            if (moss_mask > 0.01) {
                vec3 ms = moss_surface_eval(world_xz);
                moss_crest = ms.z * moss_mask * detail_fade;
                vec2 mg = ms.xy * (0.56 * moss_mask * detail_fade);
                N = normalize(N - T * mg.x - B * mg.y);
            }
            if (grass_mask > 0.01) {
                vec3 gr = grass_surface_eval(world_xz, anim_time);
                grass_wind = gr.z * grass_mask * detail_fade;
                vec2 gg = gr.xy * (1.15 * grass_mask * detail_fade);
                N = normalize(N - T * gg.x - B * gg.y);
            }
            if (rock_mask > 0.01) {
                vec3 rk = rock_surface_eval(world_xz, terrain_slope);
                rock_crest = rk.z * rock_mask * detail_fade;
                vec2 rg = rk.xy * ((0.44 + 0.30 * terrain_slope) * rock_mask * detail_fade);
                if (is_mine_crater) {
                    /* Carve smooth, wide crater bowl rim slopes from the blurred crater field so
                       sunlit inner rims catch light and opposite crater walls drop into shadow. */
                    float cr_fade = smoothstep(46.0, 2.5, view.z) * border_fade * rock_mask;
                    const float ceps = 0.032;
                    float hx1 = sample_rel_height(clamp(sample_uv + vec2(ceps, 0.0), 0.01, 0.99), uv.z, duv1, duv2, local_mean, 2);
                    float hx0 = sample_rel_height(clamp(sample_uv - vec2(ceps, 0.0), 0.01, 0.99), uv.z, duv1, duv2, local_mean, 2);
                    float hy1 = sample_rel_height(clamp(sample_uv + vec2(0.0, ceps), 0.01, 0.99), uv.z, duv1, duv2, local_mean, 2);
                    float hy0 = sample_rel_height(clamp(sample_uv - vec2(0.0, ceps), 0.01, 0.99), uv.z, duv1, duv2, local_mean, 2);
                    rg += vec2(hx1 - hx0, hy1 - hy0) * (2.60 * cr_fade);
                }
                N = normalize(N - T * rg.x - B * rg.y);
            }
            if (hull_metal_mask > 0.01) {
                float brush_fade = smoothstep(22.0, 1.8, view.z);
                vec3 st = steel_hull_eval(world_xz);
                steel_brush = st.z * hull_metal_mask * brush_fade;
                vec2 sg = st.xy * (0.06 * hull_metal_mask * brush_fade);
                N = normalize(N - T * sg.x - B * sg.y);
            }
            if (canyon_cliff_mask > 0.01) {
                canyon_strata = canyon_strata_eval(world_pos);
                vec3 U_up = normalize(scene.up_view.xyz);
                /* Smooth horizontal sandstone ledges + crisp 3D-projected sand grain
                   (mixes world_xz and world_y so grain stays round even on vertical walls). */
                float ledge = canyon_strata.x * (0.48 * canyon_cliff_mask * detail_fade);
                float grain_fade = smoothstep(20.0, 1.5, view.z);
                const mat2 grot = mat2(0.80, -0.60, 0.60, 0.80);
                vec2 ga = vec2(world_xz.x + world_pos.y * 0.73, world_xz.y - world_pos.y * 0.68) * 36.0;
                vec2 gb = grot * vec2(world_xz.x - world_pos.y * 0.64, world_xz.y + world_pos.y * 0.77) * 78.0;
                vec3 gn1 = rock_vnoise(ga);
                vec3 gn2 = rock_vnoise(gb);
                canyon_grain = ((gn1.x * 0.58 + gn2.x * 0.42) - 0.5) * 2.0 * canyon_cliff_mask * grain_fade;
                vec2 grain_grad = (gn1.yz * 0.58 + (transpose(grot) * gn2.yz) * 0.42)
                                * (0.30 * canyon_cliff_mask * grain_fade);
                N = normalize(N + U_up * ledge - T * grain_grad.x - B * grain_grad.y);
            }
        }
        float roughness = 0.82;
        if ((flags & 2) != 0) {
            float raw_r = textureGrad(roughness_map, vec3(sample_uv, uv.z), duv1, duv2).r;
            roughness = mix(0.32, 0.96, smoothstep(0.05, 0.95, raw_r));
        }
        if (moss_mask > 0.01 || grass_mask > 0.01) {
            /* Keep tundra moss and plateau grass genuinely matte (never shiny plastic). */
            float veg = max(moss_mask, grass_mask);
            roughness = mix(roughness, 0.96, veg * 0.95);
        }
        if (snow_mask > 0.01) {
            /* Fresh powdery snow is soft and matte (sparkle comes from micro-facets, not wet gloss). */
            roughness = mix(roughness, max(roughness, 0.88), snow_mask * 0.85);
        }
        if (canyon_cliff_mask > 0.01 || sand_mask > 0.01) {
            /* Wind-eroded sandstone and dry desert sand are dry and matte. */
            float dry = max(canyon_cliff_mask, sand_mask);
            roughness = mix(roughness, max(roughness, 0.90), dry * 0.85);
        }
        if (hull_metal_mask > 0.01) {
            /* Sleek satin gunmetal hull plates (0.44..0.52), rougher inside
               recessed vents/seams (0.84) — smooth machined steel, never wet gloss. */
            float hull_lum = dot(tex.rgb, vec3(0.299, 0.587, 0.114));
            float seam_ao = smoothstep(0.14, 0.36, hull_lum);
            float steel_r = mix(0.84, 0.44, seam_ao) - steel_brush * 0.03;
            roughness = mix(roughness, clamp(steel_r, 0.38, 0.86), hull_metal_mask * 0.95);
        }
        if (is_mine_crater && rock_mask > 0.01) {
            /* Coarse asteroid/lunar crater rock is bone-dry and ultra-matte (zero gloss). */
            roughness = mix(roughness, 0.96, rock_mask * 0.95);
        }
        if (is_water && water_mask > 0.001) {
            roughness = mix(roughness, 0.15, 0.90 * water_mask);
        } else if (is_lava) {
            /* Keep volcanic rock matte (0.88) and molten magma satin-viscous (0.58) so white
               sunlight specular never washes dark-red lava into glossy pink. */
            roughness = mix(0.88, 0.58, lava_molten);
        }
        mat_n = N;
        mat_r = roughness;
        float height_shadow = 1.0;
        if (has_height) {
            vec3 L_sh = scene.up_view.w > 0.5
                ? normalize(scene.sun_view.xyz)
                : normalize(-view + vec3(0.0, 0.20, 0.0));
            height_shadow = height_self_shadow(sample_uv, uv.z, duv1, duv2, rel_h,
                                               local_mean, border_fade, L_sh, T, B, n_base, view.z,
                                               pom_mode);
        }
        float vis_decoded = sun_vis - (is_lava ? 4.0 : (is_water ? 2.0 : 0.0));
        float mountain_vis = has_smooth ? clamp(vis_decoded, 0.0, 1.0) : 1.0;
        float dyn_shadow = (scene.up_view.w > 0.5)
            ? eval_sun_shadow(view, n_base, normalize(scene.sun_view.xyz))
            : 1.0;
        float sun_shadow = min(mountain_vis, dyn_shadow) * height_shadow;
        float cavity = has_height
            ? ((pom_mode == 2) ? clamp(0.42 + rel_h * 0.74, 0.42, 1.16)
                               : (is_alien_hull ? clamp(0.38 + rel_h * 0.82, 0.38, 1.18)
                                                : clamp(0.84 + rel_h * 0.28, 0.84, 1.10)))
            : 1.0;
        /* Soften height cavity pockets on smooth Canyon sandstone walls and wind-swept sand. */
        cavity = mix(cavity, 1.0, max(canyon_cliff_mask * 0.65, sand_mask * 0.55));

        vec3 lin_albedo = pow(max(tex.rgb, vec3(0.0)), vec3(2.2));
        vec3 lit_lin;
        if (scene.up_view.w > 0.5) {
            vec3 L = normalize(scene.sun_view.xyz);
            vec3 U = normalize(scene.up_view.xyz);
            vec3 sky_lin = pow(max(scene.sky_color.rgb, vec3(0.0)), vec3(2.2));
            vec3 ground_lin = pow(max(scene.ground_color.rgb, vec3(0.0)), vec3(2.2));
            float sky_p = 0.5 + 0.5 * dot(N, U);
            if (has_smooth) {
                /* True smooth per-pixel outdoor lighting with mountain + dynamic shadows. */
                vec3 amb_lin = mix(ground_lin, sky_lin, sky_p) * 0.46;
                float ndl = max(dot(N, L), 0.0);
                vec3 sun_lin = vec3(1.0, 0.96, 0.88) * (ndl * sun_shadow * 0.82);
                lit_lin = lin_albedo * (amb_lin + sun_lin) * cavity;
            } else {
                /* Synthetic/flat vertices without vertex normals keep tint base. */
                float sky_g = 0.5 + 0.5 * dot(n_geo, U);
                float key_w = max(scene.sun_view.w, 0.58);
                vec3 lit_geo = mix(mix(scene.ground_color.rgb, scene.sky_color.rgb, sky_g),
                                   vec3(max(dot(n_geo, L), 0.0)), key_w);
                vec3 lit_pbr = mix(mix(scene.ground_color.rgb, scene.sky_color.rgb, sky_p),
                                   vec3(max(dot(N, L), 0.0) * sun_shadow), key_w);
                vec3 relief = clamp(lit_pbr / max(lit_geo, vec3(0.08)), vec3(0.30), vec3(1.85));
                vec3 tint_lin = pow(max(tint.rgb, vec3(0.0)), vec3(2.2));
                lit_lin = lin_albedo * tint_lin * pow(relief, vec3(2.2)) * cavity;
            }
            float sun_scale = scene.sun_view.w * 2.2;
            float spec_damp = 1.0 - max(max(grass_mask, moss_mask) * 0.88,
                                        max(max(sand_mask * 0.80, lava_molten * 0.85),
                                            (is_mine_crater ? rock_mask * 0.90 : 0.0)));
            float spec = ggx_specular(N, V, L, roughness) * sun_scale * sun_shadow * spec_damp;
            float gloss = 1.0 - roughness;
            float ndv_f = max(dot(N, V), 0.0);
            float fresnel = 0.04 + 0.96 * pow(1.0 - ndv_f, 5.0);
            vec3 env_spec = sky_lin * fresnel * (gloss * gloss * gloss) * 0.40
                          * (0.35 + 0.65 * sky_p) * cavity * spec_damp;
            if (hull_metal_mask > 0.01) {
                /* Sleek brushed gunmetal steel plates: solid darker metallic base,
                   controlled satin specular, and subtle cool steel Fresnel (no white glare). */
                float hull_lum = dot(tex.rgb, vec3(0.299, 0.587, 0.114));
                float panel_depth = smoothstep(0.12, 0.42, hull_lum);
                vec3 steel_tint = mix(vec3(1.0), vec3(0.82, 0.88, 0.96), hull_metal_mask * 0.70);
                lit_lin *= steel_tint * mix(1.0, 0.36 + 0.46 * panel_depth + steel_brush * 0.05, hull_metal_mask);
                vec3 metal_f0 = mix(vec3(0.58, 0.64, 0.72), lin_albedo * 1.15 + 0.16, 0.45);
                float metal_fres = 0.28 + 0.72 * pow(1.0 - ndv_f, 3.8);
                vec3 metal_spec = metal_f0 * (spec * 0.85 * (0.30 + 0.70 * panel_depth));
                vec3 hull_env = vec3(0.26, 0.33, 0.44) * metal_fres * (gloss * gloss)
                              * (0.20 + 0.80 * panel_depth) * 0.24;
                lit_lin += (metal_spec + hull_env) * hull_metal_mask;
            }
            lit_lin += (vec3(1.0, 0.96, 0.88) * spec + env_spec) * (1.0 - hull_metal_mask);

            /* Live snow shading: thick fluffy powder pillows, deep blue-white subsurface scatter,
               velvety powder rim, and sunlit ice-crystal sparkle. */
            if (snow_mask > 0.01) {
                float ndl_s = max(dot(N, L), 0.0);
                /* Strong soft diffuse wrap mimics light scattering deep inside fresh snow. */
                float wrap_s = max((dot(N, L) + 0.65) / 1.65, 0.0);
                float trough = clamp(-snow_crest, 0.0, 1.0);
                float crest = clamp(snow_crest, 0.0, 1.0);

                /* Soft rounded pillow shading: bright fluffy tops, cool powdery blue hollows. */
                lit_lin *= 1.0 + crest * 0.14 - trough * 0.12;
                lit_lin += vec3(0.50, 0.76, 1.08) * (trough * 0.13);

                /* Creamy-white forward scatter + cool ice-blue subsurface fill in shadows. */
                float shade_amt = 1.0 - ndl_s * sun_shadow;
                lit_lin += lin_albedo * vec3(0.95, 0.98, 1.02) * (0.12 * wrap_s * snow_mask * sun_shadow);
                lit_lin += lin_albedo * vec3(0.62, 0.84, 1.10) * (0.16 * shade_amt * snow_mask);

                /* Airy, fluffy powder rim glow around snow cushions at grazing angles. */
                float snow_rim = pow(1.0 - max(dot(N, V), 0.0), 2.1) * (0.35 + 0.65 * wrap_s);
                lit_lin += vec3(0.90, 0.96, 1.02) * (snow_rim * 0.30 * snow_mask * (0.40 + 0.60 * sun_shadow));

                /* Two-layer sunlit ice-crystal sparkle. */
                float sp_fade = smoothstep(26.0, 2.0, view.z);
                if (sp_fade > 0.001 && has_tbn && sun_shadow > 0.05) {
                    vec3 H = normalize(L + V);
                    vec3 H_ts = normalize(vec3(dot(H, T), dot(H, B), max(dot(H, N), 0.05)));
                    float sp_mid = micro_facet_sparkle(world_xz, H_ts, 58.0, 34.0, 0.42);
                    float sp_near = micro_facet_sparkle(world_xz + vec2(3.7, 1.9), H_ts, 112.0, 46.0, 0.48)
                                  * smoothstep(14.0, 2.0, view.z);
                    float sp = sp_mid + sp_near * 0.85;
                    lit_lin += vec3(0.88, 0.96, 1.0) * (sp * 2.15 * snow_mask * sp_fade * sun_shadow * (0.30 + 0.70 * ndl_s));
                }
            }
            if (sand_mask > 0.01) {
                /* Loose, shifting desert sand layer sitting on top of the desert floor:
                   1. Wind-drifted sand pools soften hard underlying dark patches.
                   2. Animated creeping sand streaks blow along the exact wind vector (0.95, 0.31)
                      in sync with the airborne desert dust particles.
                   3. Crisp 3-scale loose sand grain + bold wind ripples + dry powdery grazing scatter. */
                float wrap_d = max((dot(N, L) + 0.48) / 1.48, 0.0);
                float s_crest = clamp(sand_crest, 0.0, 1.0);
                float s_trough = clamp(-sand_crest, 0.0, 1.0);
                float g_hi = clamp(sand_grain, 0.0, 1.0);
                float g_lo = clamp(-sand_grain, 0.0, 1.0);

                /* Broad drifted sand patches pooling loose dusty sand over hollows & slopes,
                   staying faithful to the original desert texture's own terracotta-sand hue. */
                float drift_pool = smoothstep(0.25, 0.78, rock_vnoise(world_xz * 0.70 + vec2(2.3, 6.1)).x);
                float base_l = dot(lin_albedo, vec3(0.299, 0.587, 0.114));
                float dark_fill = smoothstep(0.22, 0.04, base_l);
                vec3 sand_hue = mix(lin_albedo * 1.30 + vec3(0.03, 0.02, 0.01), vec3(0.46, 0.32, 0.22), 0.35);
                vec3 dust_albedo = sand_hue * (0.44 + 0.66 * wrap_d * (0.35 + 0.65 * sun_shadow));
                float dust_veil = clamp(0.14 + dark_fill * 0.16 + drift_pool * 0.14 + s_trough * 0.06, 0.0, 0.40) * sand_mask;
                lit_lin = mix(lit_lin, dust_albedo, dust_veil);

                lit_lin *= 1.0 + sand_swell * 0.28 + s_crest * 0.24 - s_trough * 0.24
                         + g_hi * 0.40 - g_lo * 0.26;

                /* Animated loose sand sheets & ribbons sweeping across flats and up dune slopes
                   along the exact wind vector (0.95, 0.31), in sync with airborne desert dust. */
                float creep_fade = smoothstep(is_desert_level ? 48.0 : 28.0, 2.0, view.z) * sand_mask;
                if (creep_fade > 0.001) {
                    vec2 wp = vec2(world_xz.x + world_pos.y * 0.45, world_xz.y - world_pos.y * 0.45);
                    vec2 w_uv = vec2(dot(wp, vec2(0.95, 0.31)), dot(wp, vec2(-0.31, 0.95)));
                    float c1 = rock_vnoise(vec2(w_uv.x * 0.65 - anim_time * 3.1, w_uv.y * 3.2)).x;
                    float c2 = rock_vnoise(vec2(w_uv.x * 1.90 - anim_time * 4.6 + 4.7, w_uv.y * 8.5)).x;
                    float c3 = rock_vnoise(vec2(w_uv.x * 4.20 - anim_time * 6.4 + 9.1, w_uv.y * 16.0)).x;
                    float broad = smoothstep(0.45, 0.80, c1 * 0.65 + c2 * 0.35);
                    float wisps = smoothstep(0.52, 0.85, c2 * 0.50 + c3 * 0.50);
                    float streak = clamp(broad * 0.72 + wisps * 0.55, 0.0, 1.0);
                    float strength = is_desert_level ? 0.50 : 0.26;
                    vec3 creep_hue = mix(lin_albedo * 1.48 + vec3(0.05, 0.035, 0.02), vec3(0.58, 0.42, 0.29), 0.35);
                    vec3 creep_col = creep_hue * (0.48 + 0.64 * wrap_d * (0.40 + 0.60 * sun_shadow));
                    lit_lin = mix(lit_lin, creep_col, streak * strength * creep_fade);
                    lit_lin += creep_hue * (wisps * strength * 0.22 * creep_fade * (0.40 + 0.60 * sun_shadow));
                }

                /* Warm dusty forward scatter + chalky powdery grazing sheen (real loose dust). */
                lit_lin += lin_albedo * vec3(1.05, 0.92, 0.74) * (g_hi * 0.16 + 0.10 * wrap_d * sun_shadow * sand_mask);
                float dust_rim = pow(1.0 - max(dot(N, V), 0.0), 1.80) * (0.35 + 0.65 * wrap_d);
                vec3 rim_hue = mix(lin_albedo * 1.35 + vec3(0.04, 0.03, 0.02), vec3(0.55, 0.41, 0.28), 0.40);
                lit_lin += rim_hue * (dust_rim * 0.34 * sand_mask * (0.45 + 0.55 * sun_shadow));
            }
            if (moss_mask > 0.01) {
                /* Tundra moss: plush cushioned micro-AO, soft diffuse wrap, and rich velvet fuzz sheen. */
                float ndl_m = max(dot(N, L), 0.0);
                float wrap_m = max((dot(N, L) + 0.45) / 1.45, 0.0);
                float m_trough = clamp(-moss_crest, 0.0, 1.0);
                float m_crest = clamp(moss_crest, 0.0, 1.0);
                lit_lin *= 1.0 + m_crest * 0.16 - m_trough * 0.22;
                lit_lin += lin_albedo * vec3(0.85, 1.08, 0.72) * (0.09 * wrap_m * moss_mask * (0.35 + 0.65 * sun_shadow));
                lit_lin += vec3(0.14, 0.22, 0.06) * (m_crest * 0.14 * (0.35 + 0.65 * ndl_m * sun_shadow));
                float velvet = pow(1.0 - max(dot(N, V), 0.0), 1.65) * (0.35 + 0.65 * wrap_m);
                vec3 fuzz_col = mix(lin_albedo * 1.25, vec3(0.36, 0.48, 0.22), 0.50);
                lit_lin += fuzz_col * (velvet * 0.56 * moss_mask * (0.35 + 0.65 * sun_shadow));
            }
            if (grass_mask > 0.01) {
                /* Wind-swept Canyon plateau grass: deep root AO, crisp sunlit blades,
                   and rolling wind waves (matte foliage, zero wet slope glint). */
                float ndl_g = max(dot(N, L), 0.0);
                float g_crest = clamp(grass_wind, 0.0, 1.0);
                float g_trough = clamp(-grass_wind, 0.0, 1.0);
                lit_lin *= 1.0 + g_crest * 0.28 - g_trough * 0.30;
                /* Warm sunlit olive-green tips on wind-swept grass tufts. */
                lit_lin += vec3(0.16, 0.26, 0.06) * (g_crest * 0.22 * (0.35 + 0.65 * ndl_g * sun_shadow));
            }
            if (canyon_cliff_mask > 0.01) {
                /* Smooth wind-carved sandstone bands + crisp sandy micro-grain:
                   warm terracotta/ochre stratification and soft dusty diffuse wrap. */
                float band = canyon_strata.y * canyon_cliff_mask * detail_fade;
                float c_crest = clamp(band, 0.0, 1.0);
                float c_trough = clamp(-band, 0.0, 1.0);
                vec3 band_tint = mix(vec3(1.12, 0.87, 0.72), vec3(0.98, 0.92, 0.78), canyon_strata.z);
                lit_lin *= mix(vec3(1.0), band_tint, canyon_cliff_mask * detail_fade * 0.32);
                lit_lin *= 1.0 + c_crest * 0.12 - c_trough * 0.16 + canyon_grain * 0.16;
                float wrap_c = max((dot(N, L) + 0.35) / 1.35, 0.0);
                lit_lin += lin_albedo * vec3(1.0, 0.84, 0.66) * (0.06 * wrap_c * sun_shadow * canyon_cliff_mask);
            }
            if (rock_mask > 0.01) {
                /* Stratified dark mountain rock: crevice AO, crisp mineral ledges, and
                   subtle cold-sky frost dusting on upward-facing facets (Arctic cliffs). */
                float r_trough = clamp(-rock_crest, 0.0, 1.0);
                float r_crest = clamp(rock_crest, 0.0, 1.0);
                lit_lin *= 1.0 + r_crest * 0.14 - r_trough * 0.24;
                float cold_sky = smoothstep(-0.02, 0.12, sky_lin.b - sky_lin.r);
                float up_facing = smoothstep(0.45, 0.88, dot(N, U));
                float frost = cold_sky * up_facing * smoothstep(0.05, 0.75, r_crest) * rock_mask;
                lit_lin = mix(lit_lin, vec3(0.76, 0.84, 0.94) * (0.38 + 0.55 * max(dot(N, L), 0.0) * sun_shadow), frost * 0.32);
            }
        } else {
            vec3 tint_lin = pow(max(tint.rgb, vec3(0.0)), vec3(2.2));
            lit_lin = lin_albedo * tint_lin * cavity;
        }
        if (is_water && water_fade > 0.001) {
            /* Richer wave crest/trough contrast and sunlit sparkle on moving ripples. */
            lit_lin *= 1.0 + 0.14 * water_crest * water_fade;
            float crest_sheen = smoothstep(0.08, 0.78, water_crest) * 0.16 * water_fade;
            lit_lin += mix(lin_albedo, vec3(0.62, 0.86, 0.94), 0.55) * crest_sheen;
        } else if (is_lava && lava_molten > 0.001) {
            /* Cohesive molten magma emission anchored to the texture's own volcanic red/orange
               palette (smooth ramp, zero tile-edge brightness cliffs). */
            float heat_wave = lava_pulse * 2.0 - 1.0;
            float hot_peak = smoothstep(0.52, 1.0, lava_pulse);
            lit_lin *= 1.0 + lava_molten * (0.28 * heat_wave);
            vec3 bubble_glow = mix(lin_albedo * vec3(1.4, 0.9, 0.4), vec3(1.15, 0.48, 0.06), 0.35);
            lit_lin += (lin_albedo * (0.16 + 0.72 * hot_peak) + bubble_glow * (0.55 * lava_bubble_heat)) * lava_molten;
        }
        if (dyn_count > 0) {
            lit_lin += eval_dynamic_lights(lin_albedo, N, V, roughness, view);
        }
        color = vec4(tonemap_srgb(lit_lin), tex.a * tint.a);
    }

    material_out = vec4(mat_n * 0.5 + 0.5, mat_r);
    depth_out = gl_FragCoord.z;
}
