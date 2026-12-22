#version 450

/* 3D Volumetric Sky & Cloud Shader (Blueprint-Driven):
   Uses the original level sky texture (sky_tex) as a macro coverage & color
   blueprint to drive real 3D volumetric raymarched clouds with cumulus height
   profiles, Beer-Lambert sunlight scattering, silver-lining forward scattering,
   and an atmospheric sky dome visible through cloud gaps.
   - Space levels (star_only): full-sphere anti-aliased 3D starfield.
   - Below clouds (cam_y < cloud_y): volumetric 3D cloud deck overhead with
     lit sunward edges, shadowed undersides, and sky/sun peeking through gaps.
   - Above clouds (cam_y >= cloud_y): volumetric 3D cloud sea below and clear
     atmospheric sky dome + solar disc/corona (+ stars on dark-zenith levels)
     overhead. */

layout(set = 2, binding = 0) uniform sampler2D sky_tex;
layout(set = 2, binding = 1) uniform sampler2D depth_image;

layout(set = 3, binding = 0) uniform SkyParams {
    vec4 proj_size;    /* xy: w/(2*f), h/(2*f), zw: viewport width, height */
    vec4 cam_cloud;    /* xyz: world camera pos, w: cloud deck altitude (8.0) */
    vec4 cam_right;    /* xyz: world right, w: tile scale (world tiles per repeat) */
    vec4 cam_up;       /* xyz: world up, w: sun weight [0..1] */
    vec4 cam_fwd;      /* xyz: world forward, w: flags (bit0=star_only, bit1=draw_stars) */
    vec4 sun_world;    /* xyz: unit world sun dir, w: cloud_mist [0..1] */
    vec4 zenith_col;   /* rgb: palette[240] sRGB 0..1, w: elapsed time (s) for cloud drift */
    vec4 horizon_col;  /* rgb: palette[255] sRGB 0..1, w: unused */
} sky;

layout(location = 0) out vec4 color;
layout(location = 1) out vec4 normal;
layout(location = 2) out float depth_out;
layout(location = 3) out vec4 material_out;

float hash13(vec3 p)
{
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}

vec3 hash33(vec3 p)
{
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.xxy + p.yxx) * p.zyx);
}

/* Deterministic interleaved gradient noise to remove raymarch banding cleanly. */
float ign(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

/* Smooth 3D value noise with bit-exact power-of-two XZ periodicity (mask = period - 1)
   so there are never float mod() seams or jumps across the 256-tile toroidal world wrap. */
float vnoise3_periodic(vec3 p, int period_mask, float seed)
{
    vec3 fl = floor(p);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);

    ivec2 xz0 = ivec2(fl.xz) & period_mask;
    ivec2 xz1 = (xz0 + 1) & period_mask;
    float y0 = fl.y;
    float y1 = y0 + 1.0;

    float n000 = hash13(vec3(float(xz0.x), y0, float(xz0.y)) + seed);
    float n100 = hash13(vec3(float(xz1.x), y0, float(xz0.y)) + seed);
    float n010 = hash13(vec3(float(xz0.x), y1, float(xz0.y)) + seed);
    float n110 = hash13(vec3(float(xz1.x), y1, float(xz0.y)) + seed);
    float n001 = hash13(vec3(float(xz0.x), y0, float(xz1.y)) + seed);
    float n101 = hash13(vec3(float(xz1.x), y0, float(xz1.y)) + seed);
    float n011 = hash13(vec3(float(xz0.x), y1, float(xz1.y)) + seed);
    float n111 = hash13(vec3(float(xz1.x), y1, float(xz1.y)) + seed);

    float nx00 = mix(n000, n100, u.x);
    float nx10 = mix(n010, n110, u.x);
    float nx01 = mix(n001, n101, u.x);
    float nx11 = mix(n011, n111, u.x);

    return mix(mix(nx00, nx10, u.y), mix(nx01, nx11, u.y), u.z);
}

/* 4-octave 3D fBM with exact power-of-two XZ periodicity (64 -> 128 -> 256 -> 512)
   and distance-based octave band-limiting so clouds stay locked across map wraps. */
float cloud_fbm3(vec3 p, float detail_lod)
{
    float v = 0.0;
    float amp = 0.52;
    int mask = 63;
    float seed = 0.0;
    for (int i = 0; i < 4; ++i) {
        float w = (i >= 2) ? detail_lod : 1.0;
        vec3 sp = (i == 1 || i == 3) ? vec3(p.z, p.y, p.x) : p;
        v += amp * mix(0.5, vnoise3_periodic(sp, mask, seed), w);
        p.xz *= 2.0;
        p.y = p.y * 2.08 + 5.7;
        mask = (mask << 1) | 1;
        seed += 19.37;
        amp *= 0.48;
    }
    return v;
}

/* Henyey-Greenstein phase function for realistic forward-scattered silver linings. */
float hg_phase(float cos_theta, float g)
{
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(max(1.0 + g2 - 2.0 * g * cos_theta, 0.05), 1.5));
}

/* Crisp, shimmer-free 3D directional starfield projected onto a cube sphere. */
vec3 eval_stars(vec3 dir)
{
    vec3 ad = abs(dir);
    float face = 0.0;
    vec2 fuv;
    if (ad.x >= ad.y && ad.x >= ad.z) {
        face = dir.x >= 0.0 ? 0.0 : 1.0;
        fuv = dir.yz / max(ad.x, 1e-5);
    } else if (ad.y >= ad.x && ad.y >= ad.z) {
        face = dir.y >= 0.0 ? 2.0 : 3.0;
        fuv = dir.xz / max(ad.y, 1e-5);
    } else {
        face = dir.z >= 0.0 ? 4.0 : 5.0;
        fuv = dir.xy / max(ad.z, 1e-5);
    }
    vec3 total = vec3(0.0);
    for (int layer = 0; layer < 2; ++layer) {
        float grid = layer == 0 ? 72.0 : 128.0;
        vec2 g = (fuv * 0.5 + 0.5) * grid;
        vec2 cell = floor(g);
        vec2 frac = fract(g);
        float px = max(length(fwidth(g)), 0.025);
        vec3 rnd = hash33(vec3(cell, face * 7.0 + float(layer) * 53.0));
        float prob = layer == 0 ? 0.018 : 0.026;
        if (rnd.x < prob) {
            vec2 center = vec2(0.2 + 0.6 * rnd.y, 0.2 + 0.6 * rnd.z);
            float d = length(frac - center);
            float radius = (layer == 0 ? 0.95 : 0.68) * px;
            float star = 1.0 - smoothstep(radius * 0.25, radius, d);
            float bright = mix(0.45, 1.0, hash13(vec3(cell, face + 19.0 + float(layer) * 37.0)));
            float temp = hash13(vec3(cell, face + 91.0));
            vec3 tint = mix(vec3(0.84, 0.90, 1.0), vec3(1.0, 0.94, 0.84), temp);
            total += tint * (star * bright * (layer == 0 ? 1.0 : 0.72));
        }
    }
    return min(total, vec3(1.0));
}

/* Atmospheric sky dome behind the clouds (horizon -> zenith + sun + stars). */
vec3 eval_sky_dome(vec3 dir, vec3 horizon, vec3 zenith, vec3 sun_dir, float sun_w, bool draw_stars)
{
    float bright_zenith = max(zenith.r, max(zenith.g, zenith.b));
    float elev = max(dir.y, 0.0);
    float band_t = pow(smoothstep(0.0, 0.34, elev), 0.68);
    vec3 deep_zenith = zenith * mix(1.0, 0.84, smoothstep(0.35, 0.95, elev));
    vec3 col = mix(horizon, deep_zenith, band_t);
    float sun_cos = max(dot(dir, sun_dir), 0.0);
    if (sun_w > 0.0 && bright_zenith > 0.05) {
        float hor_band = exp(-elev * 7.0);
        float mie = pow(sun_cos, 5.0) * 0.14 * (0.35 + 0.65 * hor_band);
        float corona = pow(sun_cos, 16.0) * 0.22 + pow(sun_cos, 96.0) * 0.36;
        float disc = smoothstep(0.9986, 0.9996, sun_cos) * 0.90;
        col = min(col + vec3(1.0, 0.95, 0.84) * ((mie + corona + disc) * sun_w), vec3(1.0));
    }
    if (draw_stars) {
        float star_vis = smoothstep(0.06, 0.24, dir.y);
        col = min(col + eval_stars(dir) * star_vis, vec3(1.0));
    }
    return col;
}

/* Evaluates volumetric cloud density at world position p using sky_tex as a
   macro blueprint for coverage and tint, sculpted with 3D cumulus fBM. */
float sample_cloud_density(vec3 p, float y_bot, float y_top, float tile_scale,
                           float mean_lum, bool high_detail, float detail_lod, out vec3 bp_col)
{
    float h = (p.y - y_bot) / max(y_top - y_bot, 0.01);
    if (h <= 0.0 || h >= 1.0) {
        bp_col = vec3(0.0);
        return 0.0;
    }
    /* Cumulus vertical profile: flat buoyant base, billowy rounded tops. */
    float height_profile = smoothstep(0.0, 0.16, h) * smoothstep(1.0, 0.22, h);

    /* Slow steady directional wind drift (no hard mod needed: both blueprint
       and 3D noise wrap seamlessly with exact power-of-two 256-tile periods). */
    vec2 drifted_xz = p.xz - vec2(0.18, 0.07) * sky.zenith_col.w;

    /* Sample original sky texture as a soft macro blueprint (mip 1.0) with an
       exact power-of-two repeat count (16 per 256 tiles) and mirror-wrap. */
    vec2 bp_uv = drifted_xz * (16.0 / 256.0);
    vec2 mirror_uv = 1.0 - abs(mod(bp_uv, 2.0) - 1.0);
    mirror_uv = clamp(mirror_uv, vec2(0.002), vec2(0.998));
    bp_col = textureLod(sky_tex, mirror_uv, 1.0).rgb;
    float bp_lum = dot(bp_col, vec3(0.299, 0.587, 0.114));
    /* Relative coverage around the level's own mean luminance so both bright
       (Arctic/Desert) and dark (Lava/Alien) skies produce rich 3D clouds with
       clean, open sky gaps between cloud formations. */
    float rel = (bp_lum - mean_lum) / max(mean_lum * 0.55, 0.12);
    float coverage = clamp(0.40 + rel * 0.44, 0.08, 0.88);

    /* 3D billowy cumulus noise periodic over 256 tiles (period_xz = 64). */
    vec3 np = vec3(drifted_xz * (64.0 / 256.0), p.y * 0.85);
    float raw_shape = high_detail
        ? cloud_fbm3(np, detail_lod)
        : (0.55 * vnoise3_periodic(np, 63, 0.0)
         + 0.45 * vnoise3_periodic(vec3(np.z * 2.0, np.y * 2.08 + 5.7, np.x * 2.0),
                                   127, 19.37));
    float billow = clamp((raw_shape - 0.24) / 0.48, 0.0, 1.0);
    float base_d = billow * height_profile;
    float threshold = 1.0 - coverage;
    float d = smoothstep(threshold, threshold + 0.22, base_d);
    return d * 2.05;
}

/* Raymarch the 3D volumetric cloud layer between [y_bot, y_top], depth-clamped
   to scene_dist so mountains, terrain and ships interact softly with the clouds. */
void march_volumetric_clouds(vec3 cam_pos, vec3 dir, float y_bot, float y_top,
                             float tile_scale, vec3 sun_dir, float sun_w,
                             vec3 horizon, vec3 zenith, float scene_dist,
                             out vec3 cloud_rgb, out float cloud_alpha,
                             out float hit_dist, out float slab_len)
{
    cloud_rgb = vec3(0.0);
    cloud_alpha = 0.0;
    hit_dist = 512.0;
    slab_len = 0.0;

    float t_enter, t_exit;
    bool inside = (cam_pos.y >= y_bot && cam_pos.y <= y_top);
    if (abs(dir.y) < 0.0008) {
        if (!inside) return;
        t_enter = 0.05;
        t_exit = 34.0;
    } else {
        float t0 = (y_bot - cam_pos.y) / dir.y;
        float t1 = (y_top - cam_pos.y) / dir.y;
        t_enter = min(t0, t1);
        t_exit = max(t0, t1);
        if (t_exit <= 0.05) return;
    }

    float t_start = max(t_enter, 0.05);
    const float max_march = 145.0;
    /* Cap the per-ray slab span and clamp to scene_dist so geometry in front
       of or inside the cloud layer occludes clouds with soft volumetric edges. */
    float t_end = min(t_exit, min(max_march, min(t_start + 26.0, scene_dist)));
    if (t_end <= t_start) return;

    hit_dist = t_start;
    slab_len = t_end - t_start;
    vec3 mean_col = textureLod(sky_tex, vec2(0.5), 10.0).rgb;
    float mean_lum = max(dot(mean_col, vec3(0.299, 0.587, 0.114)), 0.06);
    float bright_zenith = max(zenith.r, max(zenith.g, zenith.b));
    float eff_sun_w = bright_zenith > 0.05 ? max(sun_w, 0.25) : max(sun_w, 0.15);
    float above_t = smoothstep(y_bot, y_top, cam_pos.y);

    const int STEPS = 24;
    float dt = (t_end - t_start) / float(STEPS);
    /* Clean midpoint sampling with fine Nyquist-bounded dt (<= 1.08 tiles)
       eliminates both salt-and-pepper hash speckle and contour slicing. */
    float t = t_start + dt * 0.5;

    float sun_cos = dot(dir, sun_dir);
    float phase = mix(hg_phase(sun_cos, 0.58), hg_phase(sun_cos, -0.22), 0.28);
    float silver_boost = clamp(phase * 3.8, 0.25, 2.2);

    vec3 accum = vec3(0.0);
    float transmittance = 1.0;

    for (int i = 0; i < STEPS; ++i) {
        if (transmittance < 0.025) break;
        vec3 p = cam_pos + dir * t;
        vec3 bp_col;
        float detail_lod = smoothstep(95.0, 22.0, t);
        float d = sample_cloud_density(p, y_bot, y_top, tile_scale, mean_lum, true, detail_lod, bp_col);
        if (d > 0.003) {
            /* Two-tap directional light march toward sun with dual-octave
               Beer-Lambert multi-scattering for soft, natural luminous clouds. */
            vec3 unused_col;
            float d_sun = sample_cloud_density(p + sun_dir * 0.45, y_bot, y_top, tile_scale,
                                               mean_lum, false, 0.0, unused_col) * 0.65
                        + sample_cloud_density(p + sun_dir * 1.15, y_bot, y_top, tile_scale,
                                               mean_lum, false, 0.0, unused_col) * 0.85;
            float h = clamp((p.y - y_bot) / max(y_top - y_bot, 0.01), 0.0, 1.0);
            float beer = max(exp(-d_sun * 1.85), 0.36 * exp(-d_sun * 0.42));
            /* Powder effect brightens billowy cloud edges against the sun. */
            float powder = 1.0 - exp(-d * 2.2);
            float sun_energy = beer * mix(0.55, 1.0, powder) * silver_boost;

            /* Derive authentic lit & shadowed cloud colors from the blueprint + level palette,
               keeping highlights unclipped so cloud tops retain sculpted 3D relief. */
            vec3 lit_tint = bright_zenith > 0.05
                ? mix(bp_col, max(bp_col, horizon), 0.22)
                : mix(bp_col * 1.25, max(bp_col, horizon * 1.35), 0.38);
            vec3 shadow_tint = bright_zenith > 0.05
                ? mix(bp_col * 0.36 + zenith * 0.14, horizon * 0.32, 0.25)
                : mix(bp_col * 0.42, horizon * 0.45, 0.35);
            float top_ambient = mix(0.22, 0.88, h);
            vec3 sun_col = bright_zenith > 0.05 ? vec3(1.0, 0.95, 0.86) : (horizon * 1.35 + vec3(0.22, 0.09, 0.03));
            vec3 local_lit = mix(shadow_tint, lit_tint, clamp(top_ambient * 0.48 + beer * 0.52, 0.0, 1.0))
                           + lit_tint * sun_col * (sun_energy * 0.26 * eff_sun_w);
            if (bright_zenith <= 0.05) {
                /* Warm volcanic under-glow illuminates dark-sky clouds from below. */
                local_lit += horizon * ((1.0 - h) * 0.38);
            }
            /* Soft highlight shoulder prevents bright cloud tops from clipping flat. */
            vec3 over = max(local_lit - vec3(0.80), vec3(0.0));
            local_lit = min(local_lit, vec3(0.80)) + over / (vec3(1.0) + over * 2.5);

            /* Subtle distance aerial perspective ties clouds into the ground fog. */
            float air_fog = 1.0 - exp(-t * 0.0055);
            local_lit = mix(local_lit, horizon, air_fog * 0.45);

            float step_sigma = d * dt * mix(0.54, 0.50, above_t);
            float step_trans = exp(-step_sigma);
            accum += transmittance * (1.0 - step_trans) * local_lit;
            transmittance *= step_trans;
        }
        t += dt;
    }

    cloud_alpha = clamp(1.0 - transmittance, 0.0, 1.0);
    cloud_rgb = accum;
}

void main()
{
    vec2 uv = gl_FragCoord.xy / max(sky.proj_size.zw, vec2(1.0));
    vec3 view = vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) * sky.proj_size.xy, 1.0);
    vec3 ray = normalize(view);
    vec3 dir = normalize(sky.cam_right.xyz * ray.x
                         + sky.cam_up.xyz * ray.y
                         + sky.cam_fwd.xyz * ray.z);

    int flags = int(sky.cam_fwd.w + 0.5);
    bool star_only = (flags & 1) != 0;
    bool draw_stars = (flags & 2) != 0;
    bool overlay_pass = (flags & 4) != 0;

    if (overlay_pass) {
        if (star_only) discard;
        float cam_y = sky.cam_cloud.y;
        float cloud_y = sky.cam_cloud.w;
        float y_bot = cloud_y - 0.8;
        float y_top = cloud_y + 2.2;
        float mist = clamp(sky.sun_world.w, 0.0, 1.0);
        if (cam_y < y_bot && dir.y <= 0.0005 && mist <= 0.0) discard;
        if (cam_y > y_top && dir.y >= -0.0005 && mist <= 0.0) discard;

        float tile_scale = max(sky.cam_right.w, 1.0);
        float sun_w = sky.cam_up.w;
        vec3 zenith = sky.zenith_col.rgb;
        vec3 horizon = sky.horizon_col.rgb;
        float depth = texelFetch(depth_image, ivec2(gl_FragCoord.xy), 0).r;
        float scene_dist = depth > 0.0 ? (length(view) * (0.001 / depth)) : 512.0;

        vec3 c_rgb = vec3(0.0);
        float c_alpha = 0.0;
        float c_dist = 512.0;
        float slab_len = 0.0;
        march_volumetric_clouds(sky.cam_cloud.xyz, dir, y_bot, y_top, tile_scale,
                                sky.sun_world.xyz, sun_w, horizon, zenith, scene_dist,
                                c_rgb, c_alpha, c_dist, slab_len);

        /* Inside the cloud layer, keep horizontal clouds fully visible around the ship;
           outside the layer, fade smoothly near the horizon. */
        float inside_w = smoothstep(0.0, 0.45, min(cam_y - y_bot, y_top - cam_y));
        float hor_vis = mix(smoothstep(0.0, 0.10, abs(dir.y)), 1.0, inside_w);
        float h_fade = hor_vis * exp(-c_dist * 0.0060);
        float cloud_a = c_alpha * h_fade;

        /* Thin volumetric Beer-Lambert mist layer inside [y_bot, y_top] when looking
           down from above: path length through the slab naturally thickens at grazing
           angles and thins where tall mountain peaks poke into the cloud layer. */
        float above_blend = smoothstep(y_top - 0.8, y_top + 0.4, cam_y)
                          * smoothstep(0.0, 0.08, -dir.y);
        float mist_layer = (1.0 - exp(-slab_len * 0.115)) * above_blend * h_fade;
        vec3 sky_tint = textureLod(sky_tex, vec2(0.5), 10.0).rgb;
        float bright_zenith = max(zenith.r, max(zenith.g, zenith.b));
        vec3 veil_col = bright_zenith > 0.05
            ? mix(mix(horizon * 0.80, zenith * 0.75, 0.42), sky_tint * 0.88, 0.35)
            : mix(horizon * 0.85, sky_tint * 1.15, 0.45);

        vec3 rgb = c_rgb * h_fade + (1.0 - cloud_a) * veil_col * mist_layer;
        float alpha = cloud_a + (1.0 - cloud_a) * mist_layer;
        if (mist > 0.0) {
            float m = mist * mist;
            rgb = mix(rgb, horizon, m);
            alpha = mix(alpha, 1.0, m);
        }
        if (alpha <= 0.001) discard;
        color = vec4(clamp(rgb, vec3(0.0), vec3(1.0)), clamp(alpha, 0.0, 1.0));
        return;
    }

    vec3 out_rgb = vec3(0.0);
    if (star_only) {
        out_rgb = eval_stars(dir);
    } else {
        float cam_y = sky.cam_cloud.y;
        float cloud_y = sky.cam_cloud.w;
        float sun_w = sky.cam_up.w;
        vec3 zenith = sky.zenith_col.rgb;
        vec3 horizon = sky.horizon_col.rgb;

        if (dir.y >= -0.0005) {
            out_rgb = eval_sky_dome(dir, horizon, zenith, sky.sun_world.xyz, sun_w, draw_stars);
        } else {
            /* Smoothly transition below-horizon background from horizon tint
               to deeper atmospheric sea_base as the camera climbs above cloud_y. */
            float above_bg = smoothstep(cloud_y - 0.5, cloud_y + 1.0, cam_y);
            float nadir = smoothstep(0.0, 0.60, -dir.y);
            vec3 deep_atmo = mix(horizon * 0.34, zenith * 0.30, 0.45 + 0.45 * nadir);
            vec3 sea_base = mix(horizon * 0.50, deep_atmo, 0.35 + 0.65 * nadir);
            out_rgb = mix(horizon, sea_base, smoothstep(0.0, 0.11, -dir.y) * above_bg);
        }

        /* Smooth cloud-deck immersion as the player punches through y = cloud_y. */
        float mist = clamp(sky.sun_world.w, 0.0, 1.0);
        if (mist > 0.0) {
            out_rgb = mix(out_rgb, horizon, mist * mist);
        }
    }

    color = vec4(clamp(out_rgb, vec3(0.0), vec3(1.0)), 1.0);
    normal = vec4(0.0);
    depth_out = 0.0;
    material_out = vec4(0.5, 0.5, 0.0, 1.0);
}
