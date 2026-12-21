#version 450

/* Hybrid Raytracing Pass (Option 1+):
   - Output 0 (refl_out): Screen-Space Reflections (SSR) with seamless periodic
     heightfield + cave-ceiling + sky raymarch fallback.
   - Output 1 (gi_out): 1-bounce noise-free indirect illumination combining
     local heightfield/emissive bounce (lava, snow, sand) and screen-space
     color bounce (tunnel lights, explosions, cliffs). */

layout(set = 2, binding = 0) uniform sampler2D color_image;
layout(set = 2, binding = 1) uniform sampler2D depth_image;
layout(set = 2, binding = 2) uniform sampler2D normal_image;
layout(set = 2, binding = 3) uniform sampler2D material_image;
layout(set = 2, binding = 4) uniform sampler2D hf_data;   /* r:h, g:nx, b:nz, a:sun_vis */
layout(set = 2, binding = 5) uniform sampler2D hf_albedo; /* rgb:albedo, a:emissive */

layout(set = 3, binding = 0) uniform RtParams {
    vec4 proj_info;    /* xy: w/(2*f), h/(2*f), z: quality (1=med, 2=high), w: space (0=out, 1=cave, 2=tunnel) */
    vec4 cam_pos_ceil; /* xyz: world camera pos, w: cave ceiling offset (510/32) */
    vec4 cam_right;    /* xyz: world right, w: has_heightfield (0/1) */
    vec4 cam_up;       /* xyz: world up, w: sun_weight */
    vec4 cam_fwd;      /* xyz: world forward, w: max_dist */
    vec4 sun_world;    /* xyz: unit world sun dir, w: fog_height */
    vec4 sky_horizon;  /* rgb: horizon sky/fog color, w: fog_density */
    vec4 sky_zenith;   /* rgb: zenith sky color, w: star_sky */
    vec4 ground_tint;  /* rgb: ambient ground tint, w: reserved */
} rt;

layout(location = 0) out vec4 refl_out;
layout(location = 1) out vec4 gi_out;

vec3 reconstruct_view(vec2 uv, float depth)
{
    return vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) * rt.proj_info.xy, 1.0)
        * (0.001 / depth);
}

vec2 view_to_uv(vec3 p)
{
    vec2 ndc = p.xy / (p.z * rt.proj_info.xy);
    return vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
}

/* Deterministic interleaved gradient noise (zero temporal flicker). */
float ign(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

/* Inverse of the scene pass filmic shoulder so reflections & GI work in linear HDR. */
vec3 srgb_to_hdr(vec3 srgb)
{
    vec3 y = pow(clamp(srgb, vec3(0.0), vec3(1.0)), vec3(2.2));
    vec3 over = clamp(y - vec3(0.78), vec3(0.0), vec3(0.215));
    vec3 lin_over = over / max(vec3(1.0) - over * 2.2, vec3(0.04));
    return min(y, vec3(0.78)) + lin_over;
}

vec3 eval_sky(vec3 dir)
{
    vec3 hor_lin = pow(max(rt.sky_horizon.rgb, vec3(0.0)), vec3(2.2));
    vec3 zen_lin = pow(max(rt.sky_zenith.rgb, vec3(0.0)), vec3(2.2));
    vec3 gnd_lin = pow(max(rt.ground_tint.rgb, vec3(0.0)), vec3(2.2));
    if (rt.proj_info.w > 1.5) {
        /* Tunnel corridor fallback. */
        return mix(gnd_lin, hor_lin, 0.5 + 0.5 * clamp(dir.y, -1.0, 1.0)) * 0.30;
    }
    if (rt.proj_info.w > 0.5) {
        /* Cave interior fallback. */
        return gnd_lin * 0.24;
    }
    float up_t = pow(clamp(dir.y, 0.0, 1.0), 0.60);
    vec3 sky = dir.y >= 0.0
        ? mix(hor_lin, zen_lin, up_t)
        : mix(hor_lin, gnd_lin * 0.55, clamp(-dir.y * 2.5, 0.0, 1.0));
    float sun_cos = max(dot(dir, rt.sun_world.xyz), 0.0);
    float sun_disc = pow(sun_cos, 64.0) * 1.5 + pow(sun_cos, 8.0) * 0.16;
    sky += vec3(1.0, 0.95, 0.84) * (sun_disc * rt.cam_up.w);
    return sky;
}

vec3 trace_heightfield(vec3 world_pos, vec3 world_N, vec3 R_world, float jitter, bool high)
{
    if (rt.cam_right.w < 0.5 || rt.proj_info.w > 1.5) {
        return eval_sky(R_world);
    }
    bool is_cave = rt.proj_info.w > 0.5;
    float ceil_off = rt.cam_pos_ceil.w;
    int steps = high ? 22 : 14;
    vec3 sky_lin = pow(max(rt.sky_zenith.rgb, vec3(0.0)), vec3(2.2));
    vec3 gnd_lin = pow(max(rt.ground_tint.rgb, vec3(0.0)), vec3(2.2));
    vec3 hor_lin = pow(max(rt.sky_horizon.rgb, vec3(0.0)), vec3(2.2));

    vec3 orig = world_pos + world_N * 0.08;
    float prev_t = 0.0;
    float t = 0.35 + jitter * 0.25;
    float dt = 0.42;
    bool hit = false;
    bool hit_ceil = false;
    float hit_t = t;

    for (int i = 0; i < 22; ++i) {
        if (i >= steps) break;
        vec3 p = orig + R_world * t;
        /* Quick vertical early-out outdoors when ray rises above max mountain peak. */
        if (!is_cave && p.y > 9.0 && R_world.y > 0.02) break;
        vec2 huv = p.xz * (1.0 / 256.0);
        float fh = textureLod(hf_data, huv, 0.0).r;
        if (p.y <= fh) {
            hit = true;
            hit_ceil = false;
            hit_t = t;
            break;
        }
        if (is_cave && ceil_off > 0.5) {
            float ch = ceil_off - fh;
            if (p.y >= ch) {
                hit = true;
                hit_ceil = true;
                hit_t = t;
                break;
            }
        }
        prev_t = t;
        t += dt;
        dt *= 1.15;
    }

    if (!hit) return eval_sky(R_world);

    /* 3-step bisection for crisp mountain/cliff silhouettes. */
    float lo = prev_t, hi = hit_t;
    for (int b = 0; b < 3; ++b) {
        float mid = 0.5 * (lo + hi);
        vec3 mp = orig + R_world * mid;
        float mh = textureLod(hf_data, mp.xz * (1.0 / 256.0), 0.0).r;
        bool inside = hit_ceil ? (mp.y >= (ceil_off - mh)) : (mp.y <= mh);
        if (inside) hi = mid; else lo = mid;
    }
    vec3 hp = orig + R_world * hi;
    vec2 huv = hp.xz * (1.0 / 256.0);
    vec4 hdata = textureLod(hf_data, huv, 0.0);
    vec4 alb = textureLod(hf_albedo, huv, 0.0);
    vec3 lin_alb = pow(max(alb.rgb, vec3(0.0)), vec3(2.2));
    float ny = sqrt(max(1.0 - hdata.g * hdata.g - hdata.b * hdata.b, 0.0));
    vec3 hn = normalize(vec3(hdata.g, hit_ceil ? -ny : ny, hdata.b));

    vec3 col;
    if (!is_cave) {
        float sky_p = 0.5 + 0.5 * hn.y;
        vec3 amb = mix(gnd_lin, sky_lin, sky_p) * 0.46;
        float ndl = max(dot(hn, rt.sun_world.xyz), 0.0);
        vec3 sun_c = vec3(1.0, 0.96, 0.88) * (ndl * clamp(hdata.a, 0.0, 1.0) * 0.82 * rt.cam_up.w);
        col = lin_alb * (amb + sun_c) + lin_alb * (alb.a * 1.65);
        if (rt.sky_horizon.w > 0.0) {
            float fog_f = 1.0 - exp(-hi * rt.sky_horizon.w * 0.75);
            col = mix(col, hor_lin, clamp(fog_f, 0.0, 0.85));
        }
    } else {
        col = lin_alb * 0.36 + lin_alb * (alb.a * 1.45);
    }
    return col;
}

void main()
{
    refl_out = vec4(0.0);
    gi_out = vec4(0.0);

    ivec2 full_size = textureSize(depth_image, 0);
    ivec2 out_size = ivec2(gl_FragCoord.xy); /* used only for IGN */
    bool high = rt.proj_info.z > 1.5;
    ivec2 pixel = high
        ? min(ivec2(gl_FragCoord.xy), full_size - 1)
        : min(ivec2(gl_FragCoord.xy) * 2 + 1, full_size - 1);
    vec2 uv = (vec2(pixel) + 0.5) / vec2(full_size);

    float depth = texelFetch(depth_image, pixel, 0).r;
    vec4 geo = texelFetch(normal_image, pixel, 0);
    if (depth <= 0.0 || geo.w < 0.5 || geo.w > 1.5) return;

    vec3 view_pos = reconstruct_view(uv, depth);
    float max_dist = rt.cam_fwd.w;
    if (view_pos.z > max_dist) return;

    vec3 N_geo = length(geo.xyz) > 1e-4 ? normalize(geo.xyz) : vec3(0.0, 0.0, -1.0);
    vec4 mat = texelFetch(material_image, pixel, 0);
    vec3 raw_pbr = mat.xyz * 2.0 - 1.0;
    vec3 N_pbr = length(raw_pbr) > 0.15 ? normalize(raw_pbr) : N_geo;
    if (dot(N_pbr, N_geo) < 0.05) N_pbr = N_geo;

    vec3 V = normalize(-view_pos);
    vec3 R_view = reflect(-V, N_pbr);
    float r_dot_g = dot(R_view, N_geo);
    if (r_dot_g < 0.02) R_view = normalize(R_view + N_geo * (0.02 - r_dot_g));

    vec3 world_pos = rt.cam_pos_ceil.xyz
                   + rt.cam_right.xyz * view_pos.x
                   + rt.cam_up.xyz    * view_pos.y
                   + rt.cam_fwd.xyz   * view_pos.z;
    vec3 world_N_geo = normalize(rt.cam_right.xyz * N_geo.x + rt.cam_up.xyz * N_geo.y + rt.cam_fwd.xyz * N_geo.z);
    vec3 world_N_pbr = normalize(rt.cam_right.xyz * N_pbr.x + rt.cam_up.xyz * N_pbr.y + rt.cam_fwd.xyz * N_pbr.z);
    vec3 R_world = normalize(rt.cam_right.xyz * R_view.x + rt.cam_up.xyz * R_view.y + rt.cam_fwd.xyz * R_view.z);

    float roughness = clamp(mat.w, 0.14, 1.0);
    float jitter = ign(vec2(out_size));

    /* --- 1. Screen-Space Reflections (SSR) ---
       Matte surfaces (roughness > 0.80) have negligible reflection weight in
       rt_composite.frag; skip the expensive 32-step SSR + 22-step heightfield
       march and fall back directly to the analytical sky/ground reflection. */
    vec3 refl_col;
    if (roughness > 0.80) {
        refl_col = eval_sky(R_world);
    } else {
        vec3 ssr_col = vec3(0.0);
        float ssr_weight = 0.0;
        if (R_view.z > -0.70) {
            int ssr_steps = high ? 32 : 18;
            vec3 ray_orig = view_pos + N_geo * (0.035 + view_pos.z * 0.008);
            float step_len = (0.09 + view_pos.z * 0.014) * (high ? 0.85 : 1.15);
            float t = step_len * (0.35 + 0.65 * jitter);
            vec3 prev_p = ray_orig;

            for (int i = 0; i < 32; ++i) {
                if (i >= ssr_steps) break;
                vec3 p = ray_orig + R_view * t;
                if (p.z <= 0.06 || p.z > max_dist * 1.4) break;
                vec2 suv = view_to_uv(p);
                if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) break;

                float sd = textureLod(depth_image, suv, 0.0).r;
                if (sd > 0.0) {
                    float scene_z = 0.001 / sd;
                    float dz = p.z - scene_z;
                    float thick = max(0.18, step_len * 1.45 + scene_z * 0.028);
                    if (dz > 0.0 && dz < thick) {
                        /* Binary refinement between prev_p and p. */
                        vec3 a = prev_p, b = p;
                        vec2 hit_uv = suv;
                        float hit_err = dz;
                        for (int ref_i = 0; ref_i < 4; ++ref_i) {
                            vec3 mid = 0.5 * (a + b);
                            vec2 muv = view_to_uv(mid);
                            float md = textureLod(depth_image, muv, 0.0).r;
                            if (md > 0.0 && mid.z > (0.001 / md)) {
                                b = mid;
                                hit_uv = muv;
                                hit_err = mid.z - (0.001 / md);
                            } else {
                                a = mid;
                            }
                        }
                        if (hit_err < thick * 0.70) {
                            vec2 edge = min(hit_uv, vec2(1.0) - hit_uv);
                            float ef = smoothstep(0.0, 0.065, min(edge.x, edge.y));
                            float back_fade = smoothstep(-0.70, -0.15, R_view.z);
                            ssr_col = srgb_to_hdr(textureLod(color_image, hit_uv, 0.0).rgb);
                            ssr_weight = ef * back_fade;
                        }
                        break;
                    }
                }
                prev_p = p;
                step_len *= high ? 1.13 : 1.19;
                t += step_len;
            }
        }

        refl_col = ssr_col;
        if (ssr_weight < 0.995) {
            vec3 fallback = trace_heightfield(world_pos, world_N_geo, R_world, jitter, high);
            refl_col = mix(fallback, ssr_col, ssr_weight);
        }
    }
    refl_out = vec4(refl_col, 1.0);

    /* --- 2. 1-Bounce GI & Emissive Bounce --- */
    vec3 gi_accum = vec3(0.0);
    bool far_gi = view_pos.z > max_dist * 0.55;

    /* 2a. Local Heightfield & Emissive Terrain Bounce (Lava, Snow, Sand, Caves). */
    if (rt.cam_right.w > 0.5 && rt.proj_info.w < 1.5) {
        int hf_dirs = far_gi ? 4 : (high ? 8 : 6);
        float base_ang = jitter * 6.2831853;
        bool is_cave = rt.proj_info.w > 0.5;
        vec3 down_bounce = vec3(0.0);
        vec3 hf_sum = vec3(0.0);

        /* Direct ground bounce beneath flying ships and cliff overhangs. */
        {
            vec2 huv0 = world_pos.xz * (1.0 / 256.0);
            vec4 hd0 = textureLod(hf_data, huv0, 0.0);
            vec4 al0 = textureLod(hf_albedo, huv0, 0.0);
            float dy = hd0.r - world_pos.y;
            if (dy < -0.04 && dy > -10.0) {
                float cos_r = max(-world_N_pbr.y, 0.0);
                float wrap_em = max(-world_N_pbr.y * 0.65 + 0.35, 0.0);
                vec3 lin_a = al0.rgb * al0.rgb;
                float ny = sqrt(max(1.0 - hd0.g * hd0.g - hd0.b * hd0.b, 0.0));
                vec3 hn = normalize(vec3(hd0.g, ny, hd0.b));
                float lit_t = is_cave ? 0.30 : (0.28 + 0.72 * max(dot(hn, rt.sun_world.xyz), 0.0) * clamp(hd0.a, 0.0, 1.0));
                float att = 1.0 / (1.0 + dy * dy * 0.16);
                down_bounce = (lin_a * lit_t * cos_r + lin_a * (al0.a * 2.8) * wrap_em) * (att * 0.65);
            }
        }

        for (int k = 0; k < 8; ++k) {
            if (k >= hf_dirs) break;
            float ang = base_ang + (float(k) / float(hf_dirs)) * 6.2831853;
            vec2 dir2 = vec2(cos(ang), sin(ang));
            float radius = ((k & 1) == 0) ? 1.40 : 3.40;
            vec2 sxz = world_pos.xz + dir2 * radius;
            vec2 huv = sxz * (1.0 / 256.0);
            vec4 hd = textureLod(hf_data, huv, 0.0);
            vec4 al = textureLod(hf_albedo, huv, 0.0);
            vec3 sp = vec3(sxz.x, hd.r, sxz.y);
            vec3 delta = sp - world_pos;
            float d2 = dot(delta, delta);
            if (d2 > 0.04) {
                vec3 dir = delta * inversesqrt(d2);
                float cos_r = max(dot(world_N_pbr, dir), 0.0);
                float wrap_em = max(dot(world_N_pbr, dir) * 0.65 + 0.35, 0.0);
                vec3 lin_a = al.rgb * al.rgb;
                float ny = sqrt(max(1.0 - hd.g * hd.g - hd.b * hd.b, 0.0));
                vec3 hn = normalize(vec3(hd.g, ny, hd.b));
                float lit_t = is_cave ? 0.30 : (0.28 + 0.72 * max(dot(hn, rt.sun_world.xyz), 0.0) * clamp(hd.a, 0.0, 1.0));
                float att = 1.0 / (1.0 + d2 * 0.10);
                hf_sum += (lin_a * lit_t * cos_r + lin_a * (al.a * 3.0) * wrap_em) * att;
            }
        }
        gi_accum += down_bounce + (hf_sum / float(hf_dirs)) * 1.35;
    }

    /* 2b. Screen-Space 1-Bounce GI (cliffs, buildings, tunnel walls & explosions). */
    {
        int ss_dirs = far_gi ? 4 : (high ? 8 : 6);
        float base_ang = (jitter + 0.37) * 6.2831853;
        vec2 ss_rad = clamp(vec2(1.85) / (2.0 * rt.proj_info.xy * max(view_pos.z, 0.35)),
                            vec2(0.025), vec2(0.14));
        vec3 ss_sum = vec3(0.0);
        for (int k = 0; k < 8; ++k) {
            if (k >= ss_dirs) break;
            float ang = base_ang + (float(k) / float(ss_dirs)) * 6.2831853;
            float r_scale = 0.45 + 0.55 * fract(jitter + float(k) * 0.6180339);
            vec2 suv = uv + vec2(cos(ang), sin(ang)) * ss_rad * r_scale;
            if (any(lessThan(suv, vec2(0.005))) || any(greaterThan(suv, vec2(0.995)))) continue;
            float sd = textureLod(depth_image, suv, 0.0).r;
            if (sd <= 0.0) continue;
            vec4 sgeo = textureLod(normal_image, suv, 0.0);
            if (sgeo.w < 0.5) continue; /* skip portals */
            vec3 spos = reconstruct_view(suv, sd);
            vec3 delta = spos - view_pos;
            float d2 = dot(delta, delta);
            if (d2 < 0.05 || d2 > 28.0) continue;
            vec3 dir = delta * inversesqrt(d2);
            float cos_r = max(dot(N_pbr, dir), 0.0);
            if (cos_r <= 0.01) continue;
            bool emitter = sgeo.w > 1.5; /* glowing weapons/explosions */
            float cos_e = emitter ? 1.0 : max(dot(normalize(sgeo.xyz), -dir), 0.12);
            vec3 scol = srgb_to_hdr(textureLod(color_image, suv, 0.0).rgb);
            float boost = emitter ? 1.8 : 1.0;
            float att = 1.0 / (1.0 + d2 * 0.38);
            ss_sum += scol * (cos_r * cos_e * att * boost);
        }
        gi_accum += (ss_sum / float(ss_dirs)) * (rt.proj_info.w > 1.5 ? 1.35 : 0.85);
    }

    gi_out = vec4(gi_accum, 1.0);
}
