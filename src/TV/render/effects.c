#include "effects.h"
#include "explosion_frames.h"
#include "particle.h"
#include "gpu_scene.h"
#include "texture.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Explosions play as camera-facing billboards: BLAST for air impacts, BIGEX
   for ground impacts and BILLOW for organic targets. With enhanced textures
   every animation is either a Blender-rendered PNG sequence from
   explosion_frame_dirs (any frame count) or, when that directory is absent,
   the procedural 256x256 frames of explosion_frames.c; classic textures keep
   the original sixteen indexed 64x64 frames from STARTUP.POD. Projectile
   trails keep the procedural glow sprites introduced with the particle
   system. */
enum { EFFECT_LIMIT = 16, DEBRIS_LIMIT = 64,
       DEBRIS_FIRST_MODEL = 1, DEBRIS_MODEL_COUNT = 4,
       FIRE_FRAMES = 4, GLOW_SPRITE = FIRE_FRAMES + 1, PARTICLE_SPRITES = GLOW_SPRITE + 1 };

/* Blender art directories holding frames named 0000.png, 0001.png, ...
   without gaps; a missing or empty directory keeps the procedural
   animation for that kind. */
static const char *const explosion_frame_dirs[TV_EXPLOSION_KINDS] = {
    "assets/explosions/blast", "assets/explosions/bigexp", "assets/explosions/billow"
};

static int impact_kind(TvImpactType type)
{
    return type == TV_IMPACT_GROUND ? 1 : type == TV_IMPACT_BILLOW ? 2 : 0;
}

/* Playback seconds per animation: ground blasts burn longer, weapon hits
   flash by. */
static double explosion_duration(int kind, TvImpactType type)
{
    return kind == 1 ? 1.5 : type == TV_IMPACT_HIT ? 0.5 : 1.0;
}

/* The cloud deck: the original tiled CLOUDX.RAW over a plane at a fixed
   altitude so the map edges disappear once the player climbs above it. The
   texture stores a density ramp that the engine blended as alpha. The tiles
   stay small and fade with distance: a huge textured plane smears badly at
   grazing angles. */
enum { TV_CLOUD_TILE = 8, TV_CLOUD_ALTITUDE = 10,
       TV_CLOUD_CELLS = 256 / TV_CLOUD_TILE,
       TV_CLOUD_NEAR = 24, TV_CLOUD_FAR = 64 };

typedef struct {
    double x, y, z, size, age;
    TvImpactType type;
    int active;
} Explosion;

typedef struct {
    double x, y, z, vx, vy, vz, ground_y;
    double yaw, pitch, roll, dyaw, dpitch, droll;
    double age, lifetime;
    size_t model_index;
    int active;
} Debris;

struct TvEffects {
    SDL_Texture *frames[TV_EXPLOSION_KINDS][TV_EXPLOSION_MAX_FRAMES];
    int frame_count[TV_EXPLOSION_KINDS];
    int classic_frames; /* the original sprites are drawn with a vertical flip */
    Explosion explosions[EFFECT_LIMIT];
    Debris debris[DEBRIS_LIMIT];
    EngineParticles projectiles;
    EngineParticles ambient;
    double snow_wake_accum;
    double snow_air_accum;
    int has_snow_terrain;
    int has_dust_terrain;
    int has_desert_wind;
    int has_lava_terrain;
    unsigned char snow_tile_mask[TV_MAX_TEXTURES];
    unsigned char dust_tile_mask[TV_MAX_TEXTURES];
    unsigned char grass_tile_mask[TV_MAX_TEXTURES];
    SDL_Texture *sprite;
    SDL_Texture *cloud;
    uint32_t random;
};

static double noise_point(int x, int y)
{
    uint32_t n = (uint32_t)x * 0x8da6b343u + (uint32_t)y * 0xd8163841u + 0xcb1ab31fu;
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    return (n & 0xffffu) / 65535.0;
}

static double noise(double x, double y)
{
    int ix = (int)floor(x), iy = (int)floor(y);
    double fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    double a = noise_point(ix, iy) * (1 - fx) + noise_point(ix + 1, iy) * fx;
    double b = noise_point(ix, iy + 1) * (1 - fx) + noise_point(ix + 1, iy + 1) * fx;
    return a * (1 - fy) + b * fy;
}

void tv_effects_clear(TvEffects *effects)
{
    memset(effects->explosions, 0, sizeof(effects->explosions));
    memset(effects->debris, 0, sizeof(effects->debris));
    engine_particles_clear(&effects->projectiles);
    engine_particles_clear(&effects->ambient);
    effects->snow_wake_accum = 0.0;
    effects->snow_air_accum = 0.0;
}

static int load_frames(TvEffects *effects, const char *path, SDL_Renderer *renderer,
                       const TvTerrain *terrain)
{
    static const char *const names[] = {"BLAST", "BIGEX", "BILLOW"};
    TvPod pod = {0};
    unsigned char pixels[4096];
    int i, kind, ok = 0;
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open explosion archive: %s\n", path); return 0;
    }
    for (kind = 0; kind < TV_EXPLOSION_KINDS; ++kind) for (i = 0; i < TV_EXPLOSION_FRAMES; ++i) {
        char name[33];
        const TvPodEntry *entry;
        snprintf(name, sizeof(name), "ART\\%s%d.RAW", names[kind], i + 1);
        entry = tv_pod_find(&pod, name);
        if (!entry || entry->size != sizeof(pixels)
            || !tv_pod_read_entry(path, entry, pixels, sizeof(pixels))) {
            fprintf(stderr, "Cannot load explosion image: %s\n", name); goto done;
        }
        effects->frames[kind][i] = tv_texture_indexed(renderer, pixels, 64, 64,
                                                      terrain->palette, 1, 0);
        if (!effects->frames[kind][i]) {
            fprintf(stderr, "Cannot create explosion texture: %s\n", SDL_GetError()); goto done;
        }
        effects->frame_count[kind] = i + 1;
    }
    effects->classic_frames = 1;
    ok = 1;
done:
    tv_pod_free(&pod);
    return ok;
}


/* The cloud texture stores a density ramp in palette indices 240-254; the
   game palettes leave those entries black because the engine blended the
   ramp itself. The ramp therefore becomes the alpha of a white puff. */
static int load_cloud(TvEffects *effects, const char *archive, SDL_Renderer *renderer,
                      const TvTerrain *terrain)
{
    /* One 512x512 density map covers the entire map with unique clouds: the
       64x64 CLOUDX.RAW noise tiled 8x8, blurred far past the tile size (the
       blur wraps, so the deck stays seamless across the map border) and
       re-stretched for contrast. */
    TvPod pod = {0};
    const TvPodEntry *entry;
    unsigned char pixels[4096];
    SDL_Surface *surface = NULL;
    SDL_Texture *original = NULL;
    unsigned char density[512 * 512], blurred[512 * 512], low = 255, high = 0;
    size_t i;
    int x, y, k, pass, tx, ty, ok = 0;
    /* Space levels give the game data STARS.VOX instead of a sky map: they
       have no atmosphere and no cloud deck. */
    if (terrain->star_sky) return 1;
    if (!tv_pod_read(archive, &pod)) {
        fprintf(stderr, "Cannot open cloud archive: %s\n", archive); goto done;
    }
    entry = tv_pod_find(&pod, "ART\\CLOUDX.RAW");
    if (!entry || entry->size != sizeof(pixels)
        || !tv_pod_read_entry(archive, entry, pixels, sizeof(pixels))) {
        fprintf(stderr, "Cannot load cloud texture\n"); goto done;
    }
    /* Randomly shifting every tile breaks the periodic blob grid of the
       source noise; the blur then leaves a natural cloud pattern. */
    uint32_t seed = 0x434c4f55u;
    for (ty = 0; ty < 8; ++ty) for (tx = 0; tx < 8; ++tx) {
        int oy, ox;
        seed = seed * 1664525u + 1013904223u;
        oy = (int)((seed >> 16) % 64);
        seed = seed * 1664525u + 1013904223u;
        ox = (int)((seed >> 16) % 64);
        for (y = 0; y < 64; ++y) for (x = 0; x < 64; ++x) {
            unsigned char index = pixels[((y + oy) % 64) * 64 + (x + ox) % 64];
            density[(ty * 64 + y) * 512 + tx * 64 + x] =
                index >= 240 && index < 255 ? (unsigned char)((index - 240) * 255 / 14) : 0;
        }
    }
    for (pass = 0; pass < 2; ++pass) {
        for (y = 0; y < 512; ++y) for (x = 0; x < 512; ++x) {
            int sum = 0;
            for (k = -12; k <= 12; ++k) sum += density[y * 512 + (x + k + 512) % 512];
            blurred[y * 512 + x] = sum / 25;
        }
        for (y = 0; y < 512; ++y) for (x = 0; x < 512; ++x) {
            int sum = 0;
            for (k = -12; k <= 12; ++k) sum += blurred[((y + k + 512) % 512) * 512 + x];
            density[y * 512 + x] = sum / 25;
        }
    }
    for (i = 0; i < 512 * 512; ++i) {
        if (density[i] < low) low = density[i];
        if (density[i] > high) high = density[i];
    }
    for (i = 0; i < 512 * 512; ++i)
        density[i] = high > low ? (unsigned char)((density[i] - low) * 255 / (high - low)) : 0;
    surface = SDL_CreateSurface(512, 512, SDL_PIXELFORMAT_RGBA32);
    if (!surface) goto done;
    for (i = 0; i < 512 * 512; ++i) {
        unsigned char *pixel = (unsigned char *)surface->pixels + i * 4;
        pixel[0] = pixel[1] = pixel[2] = 255;
        pixel[3] = density[i];
    }
    original = tv_gpu_texture_from_surface(renderer, surface);
    if (!original || !SDL_SetTextureScaleMode(original, SDL_SCALEMODE_NEAREST)) goto done;
    effects->cloud = original;
    original = NULL;
    ok = 1;
done:
    if (!ok) SDL_DestroyTexture(original);
    SDL_DestroySurface(surface);
    tv_pod_free(&pod);
    return ok;
}

/* Destroy every loaded explosion frame; used before the classic fallback
   and by tv_effects_free. */
static void destroy_explosion_frames(TvEffects *effects)
{
    int kind, i;
    for (kind = 0; kind < TV_EXPLOSION_KINDS; ++kind) {
        for (i = 0; i < effects->frame_count[kind]; ++i)
            if (effects->frames[kind][i]) tv_texture_destroy(effects->frames[kind][i]);
        effects->frame_count[kind] = 0;
    }
    effects->classic_frames = 0;
}

/* Blender-rendered frames: load the numbered PNG sequence of one animation
   kind. Returns the number of frames loaded; zero keeps the procedural
   animation for that kind. */
static int load_png_frames(TvEffects *effects, int kind, SDL_Renderer *renderer)
{
    char path[512];
    int count = 0, width = 0, height = 0;
    while (count < TV_EXPLOSION_MAX_FRAMES) {
        SDL_Surface *surface;
        SDL_Texture *texture;
        SDL_PathInfo info;
        snprintf(path, sizeof(path), "%s/%04d.png", explosion_frame_dirs[kind], count);
        /* The first absent frame is the normal end of the sequence, not an
           error; only existing files that fail to decode report a message. */
        if (!SDL_GetPathInfo(path, &info)) break;
        surface = tv_surface_from_png(path);
        if (!surface) break;
        if (count && (surface->w != width || surface->h != height))
            fprintf(stderr, "Explosion frame %s changes size to %dx%d\n",
                    path, surface->w, surface->h);
        width = surface->w;
        height = surface->h;
        texture = tv_gpu_texture_from_surface(renderer, surface);
        SDL_DestroySurface(surface);
        if (!texture || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR)
            || !SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND)) {
            fprintf(stderr, "Cannot create explosion texture %s: %s\n", path, SDL_GetError());
            if (texture) tv_texture_destroy(texture);
            break;
        }
        effects->frames[kind][count] = texture;
        effects->frame_count[kind] = ++count;
    }
    if (count == TV_EXPLOSION_MAX_FRAMES)
        fprintf(stderr, "Explosion sequence %s stops at %d frames\n",
                explosion_frame_dirs[kind], TV_EXPLOSION_MAX_FRAMES);
    if (count) fprintf(stderr, "Loaded %d Blender frames (%04d-%04d) from %s\n",
                       count, 0, count - 1, explosion_frame_dirs[kind]);
    return count;
}

/* Procedural fallback for one animation kind without Blender art. */
static int upload_procedural_frames(TvEffects *effects, int kind, SDL_Renderer *renderer)
{
    SDL_Surface **surfaces = tv_explosion_frames_generate_kind(kind);
    int i, ok = 1;
    if (!surfaces) return 0;
    for (i = 0; i < TV_EXPLOSION_FRAMES && ok; ++i) {
        SDL_Texture *texture = tv_gpu_texture_from_surface(renderer, surfaces[i]);
        SDL_DestroySurface(surfaces[i]);
        if (texture && SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR)
            && SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND)) {
            effects->frames[kind][i] = texture;
            effects->frame_count[kind] = i + 1;
        } else {
            fprintf(stderr, "Cannot create procedural explosion texture: %s\n", SDL_GetError());
            if (texture) tv_texture_destroy(texture);
            ok = 0;
        }
    }
    free(surfaces);
    return ok;
}

TvEffects *tv_effects_load(const char *startup, const char *archive,
                           SDL_Renderer *renderer, const TvTerrain *terrain)
{
    TvEffects *effects = calloc(1, sizeof(*effects));
    SDL_Surface *surface = NULL;
    if (!effects) { fprintf(stderr, "Cannot allocate explosion effects\n"); return NULL; }
    if (!startup || !terrain) {
        fprintf(stderr, "Cannot load explosion effects\n"); goto fail;
    }
    /* The Blender frames bypass the scaler, so they load whatever the
       texture factor is: they are the shipping explosion art. */
    {
        int kind, ok = 1;
        for (kind = 0; kind < TV_EXPLOSION_KINDS && ok; ++kind)
            if (!load_png_frames(effects, kind, renderer)
                && !upload_procedural_frames(effects, kind, renderer)) ok = 0;
        if (!ok) {
            fprintf(stderr, "Cannot load enhanced explosion frames; using the originals\n");
            destroy_explosion_frames(effects);
            if (!load_frames(effects, startup, renderer, terrain)) {
                fprintf(stderr, "Cannot load explosion frames\n"); goto fail;
            }
        }
    }
    if (archive && !load_cloud(effects, archive, renderer, terrain))
        fprintf(stderr, "Cloud layer unavailable; continuing without clouds\n");
    surface = SDL_CreateSurface(64 * PARTICLE_SPRITES, 64, SDL_PIXELFORMAT_RGBA32);
    if (!surface) goto fail;
    for (int y = 0; y < 64; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (int x = 0; x < 64; ++x) {
            double dx = (x + .5 - 32) / 32, dy = (y + .5 - 32) / 32;
            double cloud = .55 * noise(x / 12.0, y / 12.0)
                         + .3 * noise(x / 5.0 + 7, y / 5.0 + 3)
                         + .15 * noise(x / 2.5 + 2, y / 2.5 + 9);
            double edge = fmax(0, fmin(1, (1.0 + .28 * (cloud - .5) - hypot(dx, dy)) * 5));
            row[4 * x] = row[4 * x + 1] = row[4 * x + 2] = 255;
            row[4 * x + 3] = (unsigned char)(255 * edge * (.6 + .4 * cloud));

            for (int frame = 0; frame < FIRE_FRAMES; ++frame) {
                double turbulence = .65 * noise(x / 8.0 + 13 + frame * 1.7, y / 9.0 + 4)
                                  + .35 * noise(x / 3.5 + 2, y / 4.0 + 8 + frame * 1.3);
                double height = (y + .5) / 64;
                double flame = 1 - hypot(dx * (1.1 + .4 * (1 - height)), (dy - .18) * .85)
                             + .8 * (turbulence - .5) - .18 * (1 - height);
                double border = fmin(fmin(x, 63 - x) / 5.0, fmin(y / 5.0, (63 - y) / 12.0));
                double opacity = fmax(0, fmin(1, flame * 5)) * fmin(1, border);
                double heat = fmax(0, fmin(1, (flame - .08) * 2.4 + (turbulence - .5) * .8));
                unsigned char *fire = row + 4 * (x + 64 * (frame + 1));
                fire[0] = 255;
                fire[1] = (unsigned char)(255 * (.18 + .82 * heat));
                fire[2] = (unsigned char)(255 * (.02 + .85 * heat * heat));
                fire[3] = (unsigned char)(255 * opacity);
            }
            double glow = fmax(0, 1 - hypot(dx, dy));
            unsigned char *energy = row + 4 * (x + 64 * GLOW_SPRITE);
            energy[0] = energy[1] = energy[2] = 255;
            energy[3] = (unsigned char)(255 * glow * glow);
        }
    }
    effects->sprite = tv_gpu_texture_from_surface(renderer, surface);
    SDL_DestroySurface(surface);
    surface = NULL;
    if (!effects->sprite || !SDL_SetTextureBlendMode(effects->sprite, SDL_BLENDMODE_BLEND)
        || !SDL_SetTextureScaleMode(effects->sprite, SDL_SCALEMODE_LINEAR)) goto fail;
    if (terrain && terrain->textures && terrain->texture_count > 0) {
        for (size_t t = 0; t < terrain->texture_count && t < TV_MAX_TEXTURES; ++t) {
            if (SDL_strcasestr(terrain->texture_names[t], "LAVA") != NULL) {
                effects->has_lava_terrain = 1;
                break;
            }
        }
    }
    if (terrain && !terrain->star_sky && !effects->has_lava_terrain
        && terrain->textures && terrain->texture_count > 0) {
        size_t snow_tiles = 0, dust_tiles = 0;
        int arctic_named = 0, desert_named = 0, tech_hull_named = 0;
        for (size_t t = 0; t < terrain->texture_count && t < TV_MAX_TEXTURES; ++t) {
            const char *tn = terrain->texture_names[t];
            if (SDL_strcasestr(tn, "ICEBASE") != NULL
                || SDL_strcasestr(tn, "MARK0") != NULL
                || SDL_strcasestr(tn, "ICEHOLE") != NULL)
                arctic_named = 1;
            if (SDL_strcasestr(tn, "GOODSAND") != NULL
                || SDL_strcasestr(tn, "DESERT") != NULL)
                desert_named = 1;
            if (SDL_strcasestr(tn, "APANEL") != NULL
                || SDL_strcasestr(tn, "CHIP1A") != NULL
                || SDL_strcasestr(tn, "GIGFANG") != NULL)
                tech_hull_named = 1;
        }
        if (!tech_hull_named) {
            for (size_t t = 0; t < terrain->texture_count && t < TV_MAX_TEXTURES; ++t) {
                const char *tn = terrain->texture_names[t];
                const unsigned char *raw = terrain->textures + t * 4096u;
                size_t snow_px = 0, dust_px = 0, grass_px = 0;
                for (size_t p = 0; p < 4096u; p += 4u) {
                    unsigned idx = raw[p];
                    float r = terrain->palette[idx * 3 + 0] / 255.0f;
                    float g = terrain->palette[idx * 3 + 1] / 255.0f;
                    float b = terrain->palette[idx * 3 + 2] / 255.0f;
                    float lum = 0.299f * r + 0.587f * g + 0.114f * b;
                    float mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
                    float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
                    float sat = mx - mn;
                    if (arctic_named && lum > 0.52f && sat < 0.22f && b >= r - 0.04f) ++snow_px;
                    if (r - b > 0.07f && r - g > 0.015f && lum > 0.22f && lum < 0.84f && sat < 0.52f) ++dust_px;
                    if (g - (r > b ? r : b) > 0.02f && lum > 0.08f && lum < 0.62f) ++grass_px;
                }
                if (arctic_named && SDL_strcasestr(tn, "MARK") != NULL && snow_px > 120u) {
                    effects->snow_tile_mask[t] = 1;
                    ++snow_tiles;
                }
                if (dust_px > 260u) {
                    effects->dust_tile_mask[t] = 1;
                    ++dust_tiles;
                }
                if (grass_px > 260u) {
                    effects->grass_tile_mask[t] = 1;
                }
            }
            effects->has_snow_terrain = (arctic_named && snow_tiles >= 2);
            effects->has_dust_terrain = (!effects->has_snow_terrain && dust_tiles >= 2);
            effects->has_desert_wind = (effects->has_dust_terrain && desert_named);
        }
    }
    return effects;
fail:
    SDL_DestroySurface(surface);
    fprintf(stderr, "Cannot create particle texture: %s\n", SDL_GetError());
    tv_effects_free(effects);
    return NULL;
}

static uint32_t next_rand(TvEffects *effects)
{
    uint32_t x = effects->random ? effects->random : 0x6d2b79f5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    effects->random = x;
    return x;
}

static double rand_unit(TvEffects *effects)
{
    return (next_rand(effects) & 0xffffffu) / (double)0x1000000u;
}

static void spawn_debris(TvEffects *effects, const TvWeaponImpact *impact)
{
    int count = 8 + (int)(next_rand(effects) % 5u);
    double spread = impact->size > 0.15 ? impact->size * 0.25 : 0.1;
    int cursor = 0;
    for (int n = 0; n < count; ++n) {
        int slot = -1;
        for (int k = 0; k < DEBRIS_LIMIT; ++k) {
            int idx = (cursor + k) % DEBRIS_LIMIT;
            if (!effects->debris[idx].active) { slot = idx; break; }
        }
        if (slot < 0) slot = (int)(next_rand(effects) % DEBRIS_LIMIT);
        cursor = (slot + 1) % DEBRIS_LIMIT;

        double angle = rand_unit(effects) * 6.283185307179586;
        double hspeed = 1.4 + rand_unit(effects) * 3.2;
        double r_off = rand_unit(effects) * spread;
        effects->debris[slot] = (Debris){
            .x = impact->x + cos(angle) * r_off,
            .y = impact->y + 0.08 + rand_unit(effects) * 0.18,
            .z = impact->z + sin(angle) * r_off,
            .vx = cos(angle) * hspeed,
            .vy = 2.8 + rand_unit(effects) * 3.8,
            .vz = sin(angle) * hspeed,
            .ground_y = impact->y,
            .yaw = rand_unit(effects) * 6.283185307179586,
            .pitch = rand_unit(effects) * 6.283185307179586,
            .roll = rand_unit(effects) * 6.283185307179586,
            .dyaw = (rand_unit(effects) - 0.5) * 14.0,
            .dpitch = (rand_unit(effects) - 0.5) * 14.0,
            .droll = (rand_unit(effects) - 0.5) * 14.0,
            .age = 0.0,
            .lifetime = 1.8 + rand_unit(effects) * 1.1,
            .model_index = DEBRIS_FIRST_MODEL + (next_rand(effects) % DEBRIS_MODEL_COUNT),
            .active = 1
        };
    }
}

void tv_effects_add(TvEffects *effects, const TvWeaponImpact *impact)
{
    int i;
    for (i = 0; i < EFFECT_LIMIT && effects->explosions[i].active; ++i) {}
    if (i == EFFECT_LIMIT) i = 0;
    effects->explosions[i] = (Explosion){
        impact->x, impact->y, impact->z,
        impact->size, 0, impact->type, 1
    };
    if (impact->destroyed && impact->type == TV_IMPACT_GROUND)
        spawn_debris(effects, impact);
}

void tv_effects_step(TvEffects *effects, double dt)
{
    int i;
    engine_particles_step(&effects->projectiles, dt);
    engine_particles_step(&effects->ambient, dt);
    for (i = 0; i < EFFECT_LIMIT; ++i) {
        Explosion *e = &effects->explosions[i];
        if (!e->active) continue;
        e->age += dt;
        if (e->age >= explosion_duration(impact_kind(e->type), e->type)) e->active = 0;
    }
    for (i = 0; i < DEBRIS_LIMIT; ++i) {
        Debris *d = &effects->debris[i];
        if (!d->active) continue;
        d->age += dt;
        if (d->age >= d->lifetime) {
            d->active = 0;
            continue;
        }
        d->vy -= 9.5 * dt;
        d->x += d->vx * dt;
        d->y += d->vy * dt;
        d->z += d->vz * dt;
        d->yaw += d->dyaw * dt;
        d->pitch += d->dpitch * dt;
        d->roll += d->droll * dt;
        if (d->y < d->ground_y && d->vy < 0) {
            d->y = d->ground_y;
            d->vy = -d->vy * 0.35;
            d->vx *= 0.6;
            d->vz *= 0.6;
        }
    }
}

size_t tv_effects_collect_debris(const TvEffects *effects, TvDebrisPose *out, size_t max_count)
{
    size_t count = 0;
    if (!effects || !out || !max_count) return 0;
    for (int i = 0; i < DEBRIS_LIMIT && count < max_count; ++i) {
        const Debris *d = &effects->debris[i];
        if (!d->active) continue;
        out[count++] = (TvDebrisPose){
            .x = d->x, .y = d->y, .z = d->z,
            .yaw = d->yaw, .pitch = d->pitch, .roll = d->roll,
            .model_index = d->model_index
        };
    }
    return count;
}

static int draw_explosions(const TvEffects *effects, SDL_Renderer *renderer,
                           const TvFlightCamera *camera)
{
    double cy = cos(camera->yaw), sy = sin(camera->yaw);
    double cp = cos(camera->pitch), sp = sin(camera->pitch);
    static const int signs[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    static const float uv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    int i, j;
    for (i = 0; i < EFFECT_LIMIT; ++i) {
        const Explosion *e = &effects->explosions[i];
        TvFlightVertex vertices[4];
        double x, z, rx, ry, rz, ux, uy, uz;
        int frame, kind, count;
        if (!e->active) continue;
        x = camera->x + remainder(e->x - camera->x, 256);
        z = camera->z + remainder(e->z - camera->z, 256);
        kind = impact_kind(e->type);
        count = effects->frame_count[kind];
        if (count < 1) continue;
        rx = cy * e->size;
        ry = 0;
        rz = -sy * e->size;
        ux = -sy * sp * e->size;
        uy = cp * e->size;
        uz = -cy * sp * e->size;
        if (kind == 2) { rx *= 2; rz *= 2; ux *= 2; uy *= 2; uz *= 2; }
        for (j = 0; j < 4; ++j) {
            double vertical = signs[j][1] + (kind == 1 ? 1 : kind == 2 ? 0.5 : 0);
            vertices[j] = (TvFlightVertex){x + signs[j][0] * rx + vertical * ux,
                e->y + signs[j][0] * ry + vertical * uy,
                z + signs[j][0] * rz + vertical * uz, uv[j][0],
                kind || !effects->classic_frames ? uv[j][1] : 1 - uv[j][1]};
        }
        frame = (int)(e->age * count / explosion_duration(kind, e->type));
        if (frame >= count) frame = count - 1;
        if (!tv_flight_particle_polygon(renderer, effects->frames[kind][frame], camera,
                                        vertices, 4, (SDL_Color){255, 255, 255, 255})) return 0;
    }
    return 1;
}

static EngineParticle glow_particle(double x, double y, double z,
                                    double size, float r, float g, float b, float alpha)
{
    EngineParticle p = {
        .position = {x, y, z}, .start_color = {r, g, b, alpha},
        .end_color = {r, g, b, alpha}, .lifetime = 1,
        .start_size = size, .end_size = size, .sprite = GLOW_SPRITE
    };
    return p;
}

static void projectile_glow(EngineParticles *particles, double x, double y, double z,
                            double size, float r, float g, float b, float alpha)
{
    EngineParticle p = glow_particle(x, y, z, size, r, g, b, alpha);
    engine_particles_add(particles, &p);
}

static void enemy_particles(const TvFighterShot *shot, const TvTerrain *terrain, EngineParticle particles[2])
{
    int index = shot->type == 0 ? 223 : 148;
    particles[0] = glow_particle(shot->x, shot->y, shot->z, .055,
                                 terrain->palette[index * 3] / 255.f,
                                 terrain->palette[index * 3 + 1] / 255.f,
                                 terrain->palette[index * 3 + 2] / 255.f, .9f);
    particles[1] = glow_particle(shot->x, shot->y, shot->z, .018, 1, 1, 1, .9f);
}

static void projectile_streak(EngineParticles *particles, double x, double y, double z,
                              double vx, double vy, double vz, double length, double size,
                              float r, float g, float b)
{
    double speed = hypot(hypot(vx, vy), vz);
    if (speed > 0) { vx /= speed; vy /= speed; vz /= speed; }
    for (int i = 0; i < 13; ++i) {
        double offset = length * (6 - i) / 12.0;
        projectile_glow(particles, x + vx * offset, y + vy * offset, z + vz * offset,
                        size, r, g, b, .9f);
    }
}

void tv_effects_projectiles(TvEffects *effects, const TvPlayerWeapon *weapon,
                            const TvFighterShot *shots, size_t count, const TvTerrain *terrain)
{
    EngineParticles *particles = &effects->projectiles;
    engine_particles_clear(particles);
    if (weapon) for (size_t i = 0; i < TV_PLAYER_SHOT_LIMIT; ++i) {
        const TvPlayerShot *p = &weapon->shots[i];
        if (!p->active) continue;
        if (p->gun >= TV_GUN_MAM && p->gun <= TV_GUN_SWT) {
            double speed = hypot(hypot(p->vx, p->vy), p->vz);
            double x = p->x, y = p->y, z = p->z;
            if (speed > 0) {
                x -= p->vx / speed * .09; y -= p->vy / speed * .09; z -= p->vz / speed * .09;
            }
            projectile_streak(particles, x, y, z, p->vx, p->vy, p->vz, .07, .018, 1, .45f, .08f);
            projectile_glow(particles, x, y, z, .01, 1, .95f, .55f, 1);
        } else if (p->ion || p->gun == TV_GUN_ION) {
            projectile_glow(particles, p->x, p->y, p->z, .06, 1, .22f, .03f, .85f);
            projectile_glow(particles, p->x, p->y, p->z, .025, 1, .9f, .45f, 1);
        } else if (p->gun == TV_GUN_RTL) {
            projectile_streak(particles, p->x, p->y, p->z, p->vx, p->vy, p->vz, .2, .018,
                              terrain->palette[223 * 3] / 255.f,
                              terrain->palette[223 * 3 + 1] / 255.f,
                              terrain->palette[223 * 3 + 2] / 255.f);
        } else {
            projectile_streak(particles, p->x, p->y, p->z, p->vx, p->vy, p->vz, .2, .018,
                              .8f, 1, .8f);
        }
    }
    for (size_t i = 0; i < count; ++i) {
        const TvFighterShot *p = &shots[i];
        if (!p->active) continue;
        EngineParticle enemy[2];
        enemy_particles(p, terrain, enemy);
        engine_particles_add(particles, &enemy[0]);
        engine_particles_add(particles, &enemy[1]);
    }
}

typedef struct {
    const EngineParticle *particle;
    double x, z, depth;
} VisibleParticle;

static int compare_particle(const void *a, const void *b)
{
    const VisibleParticle *left = a, *right = b;
    return (left->depth < right->depth) - (left->depth > right->depth);
}

static int draw_particles(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera,
                          const EngineParticle *first, size_t first_count,
                          const EngineParticle *second, size_t second_count)
{
    VisibleParticle visible[ENGINE_PARTICLE_LIMIT * 2];
    size_t count = 0;
    double cy = cos(camera->yaw), sy = sin(camera->yaw);
    double cp = cos(camera->pitch), sp = sin(camera->pitch);
    const EngineParticle *groups[] = {first, second};
    size_t counts[] = {first_count, second_count};
    for (size_t group = 0; group < SDL_arraysize(groups); ++group)
    for (size_t i = 0; i < counts[group]; ++i) {
        const EngineParticle *p = &groups[group][i];
        if (p->age < 0) continue;
        double x = camera->x + remainder(p->position[0] - camera->x, 256);
        double z = camera->z + remainder(p->position[2] - camera->z, 256);
        double radius = fmax(p->start_size, p->end_size);
        if (!tv_flight_sphere_visible(camera, x, p->position[1], z, radius * 2)) continue;
        TvFlightVertex center = {x, p->position[1], z, 0, 0};
        visible[count++] = (VisibleParticle){p, x, z, tv_flight_depth(camera, &center)};
    }
    qsort(visible, count, sizeof(visible[0]), compare_particle);
    for (size_t i = 0; i < count; ++i) {
        const EngineParticle *p = visible[i].particle;
        double t = p->age / p->lifetime;
        double color_t = t <= p->color_fade_start ? 0
                       : (t - p->color_fade_start) / (1 - p->color_fade_start);
        double size = p->start_size + (p->end_size - p->start_size) * t;
        double cs = cos(p->angle), sn = sin(p->angle);
        double base_rx = cy * size, base_rz = -sy * size;
        double height = p->sprite && p->sprite <= FIRE_FRAMES ? size * 1.3 : size;
        double base_ux = -sy * sp * height, base_uy = cp * height, base_uz = -cy * sp * height;
        double rx = base_rx * cs + base_ux * sn, ry = base_uy * sn, rz = base_rz * cs + base_uz * sn;
        double ux = base_ux * cs - base_rx * sn, uy = base_uy * cs, uz = base_uz * cs - base_rz * sn;
        SDL_Color color;
        Uint8 *components[] = {&color.r, &color.g, &color.b, &color.a};
        for (int c = 0; c < 4; ++c) {
            *components[c] = (Uint8)(255 * (p->start_color[c] + (p->end_color[c] - p->start_color[c]) * color_t));
        }
        unsigned sprite = p->sprite && p->sprite <= FIRE_FRAMES
                        ? 1 + (p->sprite - 1 + (unsigned)(p->age * 12)) % FIRE_FRAMES : p->sprite;
        double u = (sprite * 64.0 + 0.5) / (64.0 * PARTICLE_SPRITES);
        double u_end = ((sprite + 1) * 64.0 - 0.5) / (64.0 * PARTICLE_SPRITES);
        const float v0 = 0.5f / 64.0f, v1 = 63.5f / 64.0f;
        TvFlightVertex vertices[] = {
            {visible[i].x - rx - ux, p->position[1] - ry - uy, visible[i].z - rz - uz, (float)u, v1},
            {visible[i].x + rx - ux, p->position[1] + ry - uy, visible[i].z + rz - uz, (float)u_end, v1},
            {visible[i].x + rx + ux, p->position[1] + ry + uy, visible[i].z + rz + uz, (float)u_end, v0},
            {visible[i].x - rx + ux, p->position[1] - ry + uy, visible[i].z - rz + uz, (float)u, v0}
        };
        if (!tv_flight_particle_polygon(renderer, effects->sprite, camera, vertices, 4, color)) return 0;
    }
    return 1;
}

/* The cloud deck: the unique 512x512 density map stretched over the whole
   map at a fixed altitude, drawn everywhere except inside tunnels. The
   wrap-around keeps the deck continuous across the map border so the edge
   of the world stays hidden. On the GPU renderer a static vertex buffer
   emits the whole deck in one draw call; the software fallback emits
   one-unit patches. */
static int draw_clouds(const TvEffects *effects, SDL_Renderer *renderer,
                       const TvFlightCamera *camera)
{
    int gx, gz, sx, sz;
    if (!effects->cloud) return 1;
    if (camera->gpu && camera->clip_x_max <= camera->clip_x_min
        && camera->clip_z_max <= camera->clip_z_min) {
        TvFlightProjection projection = tv_flight_projection(camera);
        TvGpuTerrainCamera gpu_camera = {
            {(float)camera->x, (float)camera->y, (float)camera->z,
             (float)(camera->near_clip > 0 ? camera->near_clip : .15)},
            {(float)sin(camera->yaw), (float)cos(camera->yaw),
             (float)sin(camera->pitch), (float)cos(camera->pitch)},
            {(float)sin(camera->roll), (float)cos(camera->roll), (float)projection.focal, 0},
            {(float)projection.width, (float)projection.height, 0, 0}
        };
        return tv_gpu_scene_clouds(camera->gpu, tv_texture_resolve(effects->cloud), &gpu_camera);
    }
    for (gx = 0; gx < TV_CLOUD_CELLS; ++gx) for (gz = 0; gz < TV_CLOUD_CELLS; ++gz) {
        double x = camera->x + remainder(gx * TV_CLOUD_TILE - camera->x, 256);
        double z = camera->z + remainder(gz * TV_CLOUD_TILE - camera->z, 256);
        if (!tv_flight_sphere_visible(camera, x + TV_CLOUD_TILE / 2, TV_CLOUD_ALTITUDE,
                                      z + TV_CLOUD_TILE / 2, (double)TV_CLOUD_TILE)) continue;
        for (sx = 0; sx < TV_CLOUD_TILE; ++sx) for (sz = 0; sz < TV_CLOUD_TILE; ++sz) {
            double px = x + sx, pz = z + sz;
            double centre_x = px + .5, centre_z = pz + .5;
            double distance = hypot(centre_x - camera->x, centre_z - camera->z);
            double fade = 1 - (distance - TV_CLOUD_NEAR) / (TV_CLOUD_FAR - TV_CLOUD_NEAR);
            float u0 = (float)((gx * TV_CLOUD_TILE + sx) / 512.0);
            float v0 = (float)((gz * TV_CLOUD_TILE + sz) / 512.0);
            float u1 = (float)((gx * TV_CLOUD_TILE + sx + 1) / 512.0);
            float v1 = (float)((gz * TV_CLOUD_TILE + sz + 1) / 512.0);
            TvFlightVertex vertices[4] = {
                {px, TV_CLOUD_ALTITUDE, pz, u0, v1},
                {px + 1, TV_CLOUD_ALTITUDE, pz, u1, v1},
                {px + 1, TV_CLOUD_ALTITUDE, pz + 1, u1, v0},
                {px, TV_CLOUD_ALTITUDE, pz + 1, u0, v0}
            };
            if (fade <= 0) continue;
            if (!tv_flight_particle_polygon(renderer, effects->cloud, camera, vertices, 4,
                                            (SDL_Color){255, 255, 255,
                                                        (Uint8)(255 * fmin(1, fade))})) return 0;
        }
    }
    return 1;
}

void tv_effects_terrain_particles(TvEffects *effects, const TvTerrain *terrain,
                                  double x, double y, double z,
                                  double yaw, double speed, double dt)
{
    if (!effects || !terrain
        || (!effects->has_snow_terrain && !effects->has_dust_terrain && !effects->has_lava_terrain)
        || dt <= 0.0) return;

    const double ground_y = tv_terrain_height(terrain, x, z);
    const double alt = y - ground_y;
    const double fx = sin(yaw), fz = cos(yaw);
    const double rx = cos(yaw), rz = -sin(yaw);

    /* 1. Low-altitude ship downwash: kicks up snow plumes (Arctic), terracotta/sand
       dust (Canyon/Desert), or light grass/dust wisps when YOU skim low over terrain. */
    if (alt > -0.3 && alt < 3.8 && speed > 1.5) {
        int tx = (int)floor(x) & 255;
        int tz = (int)floor(z) & 255;
        unsigned tile_idx = terrain->tiles[(size_t)tz * 256u + (size_t)tx];
        int is_snow = (tile_idx < TV_MAX_TEXTURES && effects->snow_tile_mask[tile_idx]);
        int is_dust = (!is_snow && effects->has_dust_terrain && tile_idx < TV_MAX_TEXTURES
                       && effects->dust_tile_mask[tile_idx]);
        int is_grass = (!is_snow && !is_dust && effects->has_dust_terrain && tile_idx < TV_MAX_TEXTURES
                        && effects->grass_tile_mask[tile_idx] && alt < 3.0);
        int is_lava_wake = (effects->has_lava_terrain && alt < 3.6);
        if (is_snow || is_dust || is_grass || is_lava_wake) {
            double max_alt = is_grass ? 3.0 : (is_lava_wake ? 3.6 : 3.8);
            double prox = 1.0 - fmax(0.0, alt) / max_alt;
            double spd_f = fmin(1.5, speed / 9.0);
            double rate = (is_grass || is_lava_wake ? (16.0 + 28.0 * prox) : (24.0 + 46.0 * prox)) * spd_f;
            effects->snow_wake_accum += rate * dt;
            int emit = (int)effects->snow_wake_accum;
            if (emit > 6) emit = 6;
            effects->snow_wake_accum -= emit;
            for (int i = 0; i < emit; ++i) {
                double side = (next_rand(effects) & 1u) ? 1.0 : -1.0;
                double lat = side * (0.45 + rand_unit(effects) * 0.85);
                double fwd = -0.35 + rand_unit(effects) * 1.15;
                double px = x + rx * lat + fx * fwd;
                double pz = z + rz * lat + fz * fwd;
                double py = tv_terrain_height(terrain, px, pz) + 0.06 + rand_unit(effects) * 0.22;
                double out_spd = (1.2 + rand_unit(effects) * 2.0) * (0.45 + 0.65 * prox) * spd_f;
                float alpha = (float)((is_grass ? 0.22 : 0.26) + 0.22 * prox);
                float sr = 0.93f, sg = 0.97f, sb = 1.00f;
                float er = 0.84f, eg = 0.91f, eb = 0.99f;
                unsigned spr = 0;
                double sz0 = 0.20 + rand_unit(effects) * 0.16;
                double sz1 = 0.90 + rand_unit(effects) * 0.65;
                double vy = 0.55 + rand_unit(effects) * 1.15 * prox;
                double ay = -1.5;
                if (is_lava_wake) {
                    /* Molten sparks & hot ember droplets kicked up by low-altitude flight. */
                    sr = 1.00f; sg = (float)(0.68 + rand_unit(effects) * 0.28); sb = 0.18f;
                    er = 0.95f; eg = 0.18f; eb = 0.02f;
                    sz0 = 0.06 + rand_unit(effects) * 0.07;
                    sz1 = 0.02 + rand_unit(effects) * 0.03;
                    alpha = (float)(0.65 + 0.30 * prox);
                    spr = GLOW_SPRITE;
                    vy = 1.1 + rand_unit(effects) * 1.8 * prox;
                    ay = -2.2;
                } else if (is_dust) {
                    sr = 0.72f; sg = 0.55f; sb = 0.42f;
                    er = 0.60f; eg = 0.46f; eb = 0.35f;
                } else if (is_grass) {
                    /* Alternating tiny fluttering grass flecks and dusty soil wisps. */
                    if ((i & 1) == 0) {
                        sr = 0.38f; sg = 0.52f; sb = 0.24f;
                        er = 0.30f; eg = 0.42f; eb = 0.20f;
                        sz0 = 0.05 + rand_unit(effects) * 0.05;
                        sz1 = 0.04 + rand_unit(effects) * 0.04;
                        alpha = (float)(0.45 + 0.25 * prox);
                        spr = GLOW_SPRITE;
                    } else {
                        sr = 0.52f; sg = 0.48f; sb = 0.34f;
                        er = 0.44f; eg = 0.40f; eb = 0.30f;
                    }
                }
                EngineParticle p = {
                    .position = {px, py, pz},
                    .velocity = {
                        rx * side * out_spd + fx * (speed * 0.12) + (rand_unit(effects) - 0.5) * 0.5,
                        vy,
                        rz * side * out_spd + fz * (speed * 0.12) + (rand_unit(effects) - 0.5) * 0.5
                    },
                    .acceleration = {0.0, ay, 0.0},
                    .start_color = {sr, sg, sb, alpha},
                    .end_color = {er, eg, eb, 0.0f},
                    .age = 0.0,
                    .lifetime = 0.55 + rand_unit(effects) * 0.45,
                    .start_size = sz0,
                    .end_size = sz1,
                    .angle = rand_unit(effects) * 6.2831853,
                    .angular_velocity = (rand_unit(effects) - 0.5) * 2.4,
                    .color_fade_start = 0.20,
                    .sprite = spr
                };
                engine_particles_add(&effects->ambient, &p);
            }
        }
    }

    /* 2. Gentle ambient drifting snow flurries below the cloud deck (Arctic only). */
    if (effects->has_snow_terrain && y < 22.0) {
        effects->snow_air_accum += 26.0 * dt;
        int emit = (int)effects->snow_air_accum;
        if (emit > 4) emit = 4;
        effects->snow_air_accum -= emit;
        for (int i = 0; i < emit; ++i) {
            double ahead = 2.5 + rand_unit(effects) * 11.5;
            double spread_x = (rand_unit(effects) - 0.5) * 13.0;
            double spread_y = (rand_unit(effects) - 0.35) * 6.0;
            double px = x + fx * ahead + rx * spread_x;
            double pz = z + fz * ahead + rz * spread_x;
            double py = y + spread_y;
            double gy = tv_terrain_height(terrain, px, pz);
            if (py < gy + 0.25) py = gy + 0.25 + rand_unit(effects) * 1.5;
            EngineParticle f = {
                .position = {px, py, pz},
                .velocity = {
                    0.55 + (rand_unit(effects) - 0.5) * 0.45,
                    -0.75 - rand_unit(effects) * 0.55,
                    0.35 + (rand_unit(effects) - 0.5) * 0.45
                },
                .acceleration = {0.0, 0.0, 0.0},
                .start_color = {0.94f, 0.98f, 1.00f, 0.46f},
                .end_color = {0.88f, 0.94f, 1.00f, 0.0f},
                .age = 0.0,
                .lifetime = 1.3 + rand_unit(effects) * 0.9,
                .start_size = 0.032 + rand_unit(effects) * 0.026,
                .end_size = 0.026 + rand_unit(effects) * 0.020,
                .angle = 0.0,
                .angular_velocity = 0.0,
                .color_fade_start = 0.55,
                .sprite = GLOW_SPRITE
            };
            engine_particles_add(&effects->ambient, &f);
        }
    } else if (effects->has_desert_wind && alt < 12.0) {
        /* Low-altitude windblown desert dust wisps skimming across the dunes (Desert only). */
        double alt_fade = 1.0 - fmax(0.0, alt) / 12.0;
        effects->snow_air_accum += (10.0 + 14.0 * alt_fade) * dt;
        int emit = (int)effects->snow_air_accum;
        if (emit > 3) emit = 3;
        effects->snow_air_accum -= emit;
        for (int i = 0; i < emit; ++i) {
            double ahead = 3.0 + rand_unit(effects) * 14.0;
            double spread_x = (rand_unit(effects) - 0.5) * 16.0;
            double px = x + fx * ahead + rx * spread_x;
            double pz = z + fz * ahead + rz * spread_x;
            double gy = tv_terrain_height(terrain, px, pz);
            double py = gy + 0.18 + rand_unit(effects) * 1.45;
            float a = (float)((0.09 + rand_unit(effects) * 0.08) * (0.45 + 0.55 * alt_fade));
            EngineParticle d = {
                .position = {px, py, pz},
                .velocity = {
                    2.6 + rand_unit(effects) * 1.6,
                    0.05 + (rand_unit(effects) - 0.45) * 0.22,
                    1.1 + (rand_unit(effects) - 0.5) * 0.6
                },
                .acceleration = {0.0, 0.0, 0.0},
                .start_color = {0.76f, 0.58f, 0.42f, a},
                .end_color = {0.68f, 0.52f, 0.38f, 0.0f},
                .age = 0.0,
                .lifetime = 1.4 + rand_unit(effects) * 1.0,
                .start_size = 0.85 + rand_unit(effects) * 0.75,
                .end_size = 1.90 + rand_unit(effects) * 1.20,
                .angle = rand_unit(effects) * 6.2831853,
                .angular_velocity = (rand_unit(effects) - 0.5) * 0.6,
                .color_fade_start = 0.25,
                .sprite = 0
            };
            engine_particles_add(&effects->ambient, &d);
        }
    } else if (effects->has_lava_terrain && alt < 18.0) {
        /* Rising glowing lava bubbles, embers, and scorching volcanic heat-haze wisps. */
        double alt_fade = 1.0 - fmax(0.0, alt) / 18.0;
        effects->snow_air_accum += (18.0 + 22.0 * alt_fade) * dt;
        int emit = (int)effects->snow_air_accum;
        if (emit > 5) emit = 5;
        effects->snow_air_accum -= emit;
        for (int i = 0; i < emit; ++i) {
            double ahead = 2.5 + rand_unit(effects) * 14.5;
            double spread_x = (rand_unit(effects) - 0.5) * 16.0;
            double px = x + fx * ahead + rx * spread_x;
            double pz = z + fz * ahead + rz * spread_x;
            double gy = tv_terrain_height(terrain, px, pz);
            if ((i % 4) == 0) {
                /* Warm translucent thermal updraft / volcanic heat-smoke wisp. */
                double py = gy + 0.25 + rand_unit(effects) * 1.4;
                float a = (float)((0.09 + rand_unit(effects) * 0.08) * (0.45 + 0.55 * alt_fade));
                EngineParticle h = {
                    .position = {px, py, pz},
                    .velocity = {
                        (rand_unit(effects) - 0.5) * 0.7,
                        0.95 + rand_unit(effects) * 0.85,
                        (rand_unit(effects) - 0.5) * 0.7
                    },
                    .acceleration = {0.0, 0.25, 0.0},
                    .start_color = {0.85f, 0.28f, 0.08f, a},
                    .end_color = {0.35f, 0.10f, 0.06f, 0.0f},
                    .age = 0.0,
                    .lifetime = 1.6 + rand_unit(effects) * 1.1,
                    .start_size = 0.65 + rand_unit(effects) * 0.55,
                    .end_size = 1.85 + rand_unit(effects) * 1.15,
                    .angle = rand_unit(effects) * 6.2831853,
                    .angular_velocity = (rand_unit(effects) - 0.5) * 0.8,
                    .color_fade_start = 0.20,
                    .sprite = 0
                };
                engine_particles_add(&effects->ambient, &h);
            } else {
                /* Rising glowing lava bubble / fiery ember popping off the molten surface. */
                double py = gy + 0.08 + rand_unit(effects) * 0.65;
                int is_bubble = ((i & 1) == 0);
                EngineParticle e = {
                    .position = {px, py, pz},
                    .velocity = {
                        (rand_unit(effects) - 0.5) * 0.85,
                        is_bubble ? (0.85 + rand_unit(effects) * 1.15) : (1.35 + rand_unit(effects) * 1.65),
                        (rand_unit(effects) - 0.5) * 0.85
                    },
                    .acceleration = {0.0, is_bubble ? -0.45 : 0.35, 0.0},
                    .start_color = {1.00f, (float)(is_bubble ? 0.52 : 0.78), 0.16f, 0.88f},
                    .end_color = {0.95f, 0.16f, 0.02f, 0.0f},
                    .age = 0.0,
                    .lifetime = is_bubble ? (0.95 + rand_unit(effects) * 0.75) : (1.45 + rand_unit(effects) * 1.05),
                    .start_size = is_bubble ? (0.09 + rand_unit(effects) * 0.08) : (0.035 + rand_unit(effects) * 0.035),
                    .end_size = is_bubble ? (0.04 + rand_unit(effects) * 0.04) : 0.015,
                    .angle = 0.0,
                    .angular_velocity = 0.0,
                    .color_fade_start = 0.45,
                    .sprite = GLOW_SPRITE
                };
                engine_particles_add(&effects->ambient, &e);
            }
        }
    }
}

int tv_effects_draw(const TvEffects *effects, SDL_Renderer *renderer,
                    const TvFlightCamera *camera, int clouds)
{
    if (clouds && !draw_clouds(effects, renderer, camera)) return 0;
    return draw_explosions(effects, renderer, camera)
        && draw_particles(effects, renderer, camera, effects->projectiles.particles,
                          effects->projectiles.count, effects->ambient.particles,
                          effects->ambient.count);
}

int tv_effects_draw_enemy(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera,
                          const TvFighterShot *shot, const TvTerrain *terrain)
{
    EngineParticle particles[2];
    enemy_particles(shot, terrain, particles);
    return draw_particles(effects, renderer, camera, particles, SDL_arraysize(particles), NULL, 0);
}

size_t tv_effects_collect_lights(const TvEffects *effects, TvEffectLight *out, size_t max_count)
{
    size_t count = 0;
    if (!effects || !out || max_count == 0) return 0;
    for (int i = 0; i < EFFECT_LIMIT && count < max_count; ++i) {
        const Explosion *e = &effects->explosions[i];
        if (!e->active) continue;
        int kind = impact_kind(e->type);
        double duration = explosion_duration(kind, e->type);
        if (duration <= 0.0 || e->age >= duration) continue;
        double progress = e->age / duration;
        double fade = pow(fmax(0.0, 1.0 - progress), 1.4)
                    * (0.88 + 0.12 * sin(e->age * 42.0));
        float r = 1.0f, g = 0.50f, b = 0.14f;
        float base_i = 2.1f;
        if (e->type == TV_IMPACT_BILLOW) {
            r = 0.45f; g = 1.0f; b = 0.30f;
            base_i = 2.0f;
        } else if (e->type == TV_IMPACT_GROUND) {
            base_i = 2.7f;
        } else if (e->type == TV_IMPACT_HIT) {
            r = 1.0f; g = 0.68f; b = 0.28f;
            base_i = 1.35f;
        }
        float radius = (float)(e->size * 3.8 + 2.5);
        if (radius < 3.5f) radius = 3.5f;
        if (radius > 11.0f) radius = 11.0f;
        out[count++] = (TvEffectLight){
            e->x, e->y, e->z, radius, r, g, b, (float)(base_i * fade)
        };
    }
    return count;
}

int tv_effects_has_clouds(const TvEffects *effects)
{
    return effects && effects->cloud != NULL;
}

void tv_effects_free(TvEffects *effects)
{
    if (!effects) return;
    destroy_explosion_frames(effects);
    if (effects->sprite) SDL_DestroyTexture(effects->sprite);
    if (effects->cloud) tv_texture_destroy(effects->cloud);
    free(effects);
}
