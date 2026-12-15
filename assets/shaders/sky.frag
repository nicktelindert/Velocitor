#version 450

/* 3D Perspective Sky, Cloud Deck & Above-the-Clouds Shader:
   Matches original DOS TV/GAME.EXE (0x18a90 / 0x18b60 / 0x18610):
   - Space levels (star_only): full-sphere anti-aliased 3D starfield.
   - Below clouds (cam_y < cloud_y): 3D perspective cloud ceiling plane at
     y = cloud_y (8.0 tiles) using the upscaled seamless level sky texture,
     smoothly blending into the level horizon color (palette[255]).
   - Above clouds (cam_y >= cloud_y): 3D perspective cloud sea floor below
     at y = cloud_y, atmospheric horizon gradient band (palette[255] ->
     palette[240]) above the horizon, clear upper sky dome (palette[240]),
     subtle solar disc/glow, and 3D upper-atmosphere stars on dark-zenith
     levels (e.g. LAVA where palette[240] == 0,0,0). */

layout(set = 2, binding = 0) uniform sampler2D sky_tex;

layout(set = 3, binding = 0) uniform SkyParams {
    vec4 proj_size;    /* xy: w/(2*f), h/(2*f), zw: viewport width, height */
    vec4 cam_cloud;    /* xyz: world camera pos, w: cloud deck altitude (8.0) */
    vec4 cam_right;    /* xyz: world right, w: tile scale (world tiles per repeat) */
    vec4 cam_up;       /* xyz: world up, w: sun weight [0..1] */
    vec4 cam_fwd;      /* xyz: world forward, w: flags (bit0=star_only, bit1=draw_stars) */
    vec4 sun_world;    /* xyz: unit world sun dir, w: cloud_mist [0..1] */
    vec4 zenith_col;   /* rgb: palette[240] sRGB 0..1, w: unused */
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
    /* Map [-1, 1] -> [0, grid] with two layered densities for natural depth. */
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

vec3 sample_cloud_plane(vec2 hit_xz, float tile_scale)
{
    vec2 uv1 = hit_xz / tile_scale;
    /* Subtle rotated macro-octave breaks up regular grid tiling from high
       altitude while keeping the primary cloud structure crisp. */
    vec2 uv2 = vec2(hit_xz.y, -hit_xz.x) / (tile_scale * 2.85) + vec2(0.31, 0.57);
    vec2 dx1 = clamp(dFdx(uv1), vec2(-0.45), vec2(0.45));
    vec2 dy1 = clamp(dFdy(uv1), vec2(-0.45), vec2(0.45));
    vec2 dx2 = clamp(dFdx(uv2), vec2(-0.45), vec2(0.45));
    vec2 dy2 = clamp(dFdy(uv2), vec2(-0.45), vec2(0.45));
    vec3 c1 = textureGrad(sky_tex, uv1, dx1, dy1).rgb;
    vec3 c2 = textureGrad(sky_tex, uv2, dx2, dy2).rgb;
    vec3 blended = mix(c1, c2, 0.15);
    /* Gently restore cloud depth/relief lost in the 16-entry VGA sky ramp
       without shifting the level's authentic palette hue. */
    vec3 mean_col = textureLod(sky_tex, vec2(0.5), 10.0).rgb;
    return clamp(mean_col + (blended - mean_col) * 1.35, vec3(0.0), vec3(1.0));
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

    vec3 out_rgb = vec3(0.0);
    if (star_only) {
        out_rgb = eval_stars(dir);
    } else {
        float cam_y = sky.cam_cloud.y;
        float cloud_y = sky.cam_cloud.w;
        float tile_scale = max(sky.cam_right.w, 1.0);
        float sun_w = sky.cam_up.w;
        vec3 zenith = sky.zenith_col.rgb;
        vec3 horizon = sky.horizon_col.rgb;
        float bright_zenith = max(zenith.r, max(zenith.g, zenith.b));
        float sun_cos = max(dot(dir, sky.sun_world.xyz), 0.0);

        if (cam_y < cloud_y) {
            /* Below the cloud deck: perspective ceiling plane at y = cloud_y. */
            if (dir.y > 0.0005) {
                float t = clamp((cloud_y - cam_y) / dir.y, 0.05, 512.0);
                vec2 hit_xz = sky.cam_cloud.xz + dir.xz * t;
                vec3 cloud_col = sample_cloud_plane(hit_xz, tile_scale);
                float h_fade = smoothstep(0.0, 0.055, dir.y) * exp(-t * 0.0032);
                out_rgb = mix(horizon, cloud_col, h_fade);
                if (sun_w > 0.0 && bright_zenith > 0.05) {
                    float glow = pow(sun_cos, 10.0) * 0.14 * sun_w * smoothstep(0.0, 0.15, dir.y);
                    out_rgb = min(out_rgb + vec3(1.0, 0.94, 0.82) * glow, vec3(1.0));
                }
            } else {
                out_rgb = horizon;
            }
        } else {
            /* Above the cloud deck (GAME.EXE 0x18610):
               - Below horizon: sunlit 3D cloud sea floor at y = cloud_y.
               - Above horizon: atmospheric horizon gradient (palette[255] ->
                 palette[240]) up to the clear upper sky dome, plus stars on
                 black-zenith levels (LAVA). */
            if (dir.y < -0.0005) {
                float t = clamp((cloud_y - cam_y) / dir.y, 0.05, 512.0);
                vec2 hit_xz = sky.cam_cloud.xz + dir.xz * t;
                vec3 cloud_col = sample_cloud_plane(hit_xz, tile_scale);
                if (sun_w > 0.0 && bright_zenith > 0.05) {
                    /* Sunlit cloud tops seen from above. */
                    float top_lit = 1.03 + 0.08 * sun_w * (0.4 + 0.6 * pow(sun_cos, 4.0));
                    cloud_col = min(cloud_col * top_lit, vec3(1.0));
                }
                float h_fade = smoothstep(0.0, 0.055, -dir.y) * exp(-t * 0.0032);
                out_rgb = mix(horizon, cloud_col, h_fade);
            } else {
                float band_t = pow(smoothstep(0.0, 0.28, max(dir.y, 0.0)), 0.72);
                out_rgb = mix(horizon, zenith, band_t);
                if (sun_w > 0.0 && bright_zenith > 0.05) {
                    float corona = pow(sun_cos, 14.0) * 0.20 + pow(sun_cos, 96.0) * 0.35;
                    float disc = smoothstep(0.9986, 0.9996, sun_cos) * 0.85;
                    out_rgb = min(out_rgb + vec3(1.0, 0.96, 0.86) * ((corona + disc) * sun_w),
                                  vec3(1.0));
                }
                if (draw_stars) {
                    float star_vis = smoothstep(0.06, 0.24, dir.y);
                    out_rgb = min(out_rgb + eval_stars(dir) * star_vis, vec3(1.0));
                }
            }
        }

        /* Smooth cloud-deck immersion as the player punches through y = cloud_y. */
        float mist = clamp(sky.sun_world.w, 0.0, 1.0);
        if (mist > 0.0) {
            out_rgb = mix(out_rgb, horizon, mist * mist);
        }
    }

    color = vec4(out_rgb, 1.0);
    normal = vec4(0.0);
    depth_out = 0.0;
    material_out = vec4(0.5, 0.5, 0.0, 1.0);
}
