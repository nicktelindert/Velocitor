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
enum { EFFECT_LIMIT = 16,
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

struct TvEffects {
    SDL_Texture *frames[TV_EXPLOSION_KINDS][TV_EXPLOSION_MAX_FRAMES];
    int frame_count[TV_EXPLOSION_KINDS];
    int classic_frames; /* the original sprites are drawn with a vertical flip */
    Explosion explosions[EFFECT_LIMIT];
    PhotexParticles projectiles;
    SDL_Texture *sprite;
    SDL_Texture *cloud;
    /* The blurred cloud density lets an F5/F6 factor change rebuild the
       enhanced deck in place. */
    unsigned char cloud_density[512 * 512];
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
    photex_particles_clear(&effects->projectiles);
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
/* The enhanced cloud texture: the blurred density is re-encoded into the
   ramp so the upscaler sees the soft cloud shapes as luminance, upscaled,
   then converted back into white with the ramp as alpha. Returns NULL when
   no upscaler ran or the build failed; the original deck keeps working. */
static SDL_Texture *cloud_improved(SDL_Renderer *renderer, const unsigned char *density)
{
    /* The ramp palette: the game palettes leave the ramp entries black. */
    static unsigned char ramp[768];
    static int ramp_ready;
    int factor = tv_texture_scale(0), side;
    unsigned char *encoded, *enhanced;
    SDL_Surface *surface;
    SDL_Texture *improved;
    size_t i;
    if (factor < 2 || factor > 6) return NULL;
    if (!ramp_ready) {
        memset(ramp, 0, sizeof(ramp));
        for (i = 0; i < 15; ++i) {
            unsigned char value = (unsigned char)(i * 255 / 14);
            ramp[(240 + i) * 3] = ramp[(240 + i) * 3 + 1] = ramp[(240 + i) * 3 + 2] = value;
        }
        ramp_ready = 1;
    }
    encoded = malloc(512 * 512);
    if (!encoded) return NULL;
    for (i = 0; i < 512 * 512; ++i)
        encoded[i] = (unsigned char)(240 + density[i] * 14 / 255);
    enhanced = tv_texture_enhance(encoded, 512, 512, ramp, 0);
    free(encoded);
    if (!enhanced) return NULL;
    side = 512 * factor;
    for (i = 0; i < (size_t)side * side; ++i) {
        unsigned char alpha = enhanced[i * 4];
        enhanced[i * 4] = enhanced[i * 4 + 1] = enhanced[i * 4 + 2] = 255;
        enhanced[i * 4 + 3] = alpha;
    }
    surface = SDL_CreateSurfaceFrom(side, side, SDL_PIXELFORMAT_RGBA32, enhanced, side * 4);
    if (!surface) { free(enhanced); return NULL; }
    improved = tv_gpu_texture_from_surface(renderer, surface);
    SDL_DestroySurface(surface);
    free(enhanced);
    if (!improved) return NULL;
    if (!SDL_SetTextureScaleMode(improved, SDL_SCALEMODE_NEAREST)) {
        SDL_DestroyTexture(improved);
        return NULL;
    }
    return improved;
}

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
    SDL_Texture *original = NULL, *improved = NULL;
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
    if (tv_texture_available())
        improved = cloud_improved(renderer, density);
    if (improved && !tv_texture_pair(original, improved, 0)) goto done;
    memcpy(effects->cloud_density, density, sizeof(density));
    effects->cloud = original;
    original = NULL;
    ok = 1;
done:
    if (!ok) {
        SDL_DestroyTexture(original);
        SDL_DestroyTexture(improved);
    }
    SDL_DestroySurface(surface);
    tv_pod_free(&pod);
    return ok;
}

/* Re-enhance the cloud deck after an F5/F6 factor change; the previous
   texture keeps rendering until the new one is ready. */
int tv_effects_reenhance(TvEffects *effects, SDL_Renderer *renderer)
{
    SDL_Texture *improved;
    if (!effects || !effects->cloud || !tv_texture_available()) return 1;
    improved = cloud_improved(renderer, effects->cloud_density);
    if (!improved) return 0;
    tv_texture_replace_enhanced(effects->cloud, improved);
    return 1;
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
    if (tv_texture_enabled()) {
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
    } else if (!load_frames(effects, startup, renderer, terrain)) {
        fprintf(stderr, "Cannot load explosion frames\n"); goto fail;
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
    return effects;
fail:
    SDL_DestroySurface(surface);
    fprintf(stderr, "Cannot create particle texture: %s\n", SDL_GetError());
    tv_effects_free(effects);
    return NULL;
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
}

void tv_effects_step(TvEffects *effects, double dt)
{
    int i;
    photex_particles_step(&effects->projectiles, dt);
    for (i = 0; i < EFFECT_LIMIT; ++i) {
        Explosion *e = &effects->explosions[i];
        if (!e->active) continue;
        e->age += dt;
        if (e->age >= explosion_duration(impact_kind(e->type), e->type)) e->active = 0;
    }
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

static PhotexParticle glow_particle(double x, double y, double z,
                                    double size, float r, float g, float b, float alpha)
{
    PhotexParticle p = {
        .position = {x, y, z}, .start_color = {r, g, b, alpha},
        .end_color = {r, g, b, alpha}, .lifetime = 1,
        .start_size = size, .end_size = size, .sprite = GLOW_SPRITE
    };
    return p;
}

static void projectile_glow(PhotexParticles *particles, double x, double y, double z,
                            double size, float r, float g, float b, float alpha)
{
    PhotexParticle p = glow_particle(x, y, z, size, r, g, b, alpha);
    photex_particles_add(particles, &p);
}

static void enemy_particles(const TvFighterShot *shot, const TvTerrain *terrain, PhotexParticle particles[2])
{
    int index = shot->type == 0 ? 223 : 148;
    particles[0] = glow_particle(shot->x, shot->y, shot->z, .055,
                                 terrain->palette[index * 3] / 255.f,
                                 terrain->palette[index * 3 + 1] / 255.f,
                                 terrain->palette[index * 3 + 2] / 255.f, .9f);
    particles[1] = glow_particle(shot->x, shot->y, shot->z, .018, 1, 1, 1, .9f);
}

static void projectile_streak(PhotexParticles *particles, double x, double y, double z,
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
    PhotexParticles *particles = &effects->projectiles;
    photex_particles_clear(particles);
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
        PhotexParticle enemy[2];
        enemy_particles(p, terrain, enemy);
        photex_particles_add(particles, &enemy[0]);
        photex_particles_add(particles, &enemy[1]);
    }
}

typedef struct {
    const PhotexParticle *particle;
    double x, z, depth;
} VisibleParticle;

static int compare_particle(const void *a, const void *b)
{
    const VisibleParticle *left = a, *right = b;
    return (left->depth < right->depth) - (left->depth > right->depth);
}

static int draw_particles(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera,
                          const PhotexParticle *first, size_t first_count,
                          const PhotexParticle *second, size_t second_count)
{
    VisibleParticle visible[PHOTEX_PARTICLE_LIMIT * 2];
    size_t count = 0;
    double cy = cos(camera->yaw), sy = sin(camera->yaw);
    double cp = cos(camera->pitch), sp = sin(camera->pitch);
    const PhotexParticle *groups[] = {first, second};
    size_t counts[] = {first_count, second_count};
    for (size_t group = 0; group < SDL_arraysize(groups); ++group)
    for (size_t i = 0; i < counts[group]; ++i) {
        const PhotexParticle *p = &groups[group][i];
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
        const PhotexParticle *p = visible[i].particle;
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
        double u = sprite / (double)PARTICLE_SPRITES;
        double u_end = (sprite + 1) / (double)PARTICLE_SPRITES;
        TvFlightVertex vertices[] = {
            {visible[i].x - rx - ux, p->position[1] - ry - uy, visible[i].z - rz - uz, u, 1},
            {visible[i].x + rx - ux, p->position[1] + ry - uy, visible[i].z + rz - uz, u_end, 1},
            {visible[i].x + rx + ux, p->position[1] + ry + uy, visible[i].z + rz + uz, u_end, 0},
            {visible[i].x - rx + ux, p->position[1] - ry + uy, visible[i].z - rz + uz, u, 0}
        };
        if (!tv_flight_particle_polygon(renderer, effects->sprite, camera, vertices, 4, color)) return 0;
    }
    return 1;
}

/* The cloud deck: the unique 512x512 density map stretched over the whole
   map at a fixed altitude, drawn everywhere except inside tunnels. The
   wrap-around keeps the deck continuous across the map border so the edge
   of the world stays hidden. The deck is emitted as one-unit patches so the
   distance fade steps smoothly instead of banding per quad. */
static int draw_clouds(const TvEffects *effects, SDL_Renderer *renderer,
                       const TvFlightCamera *camera)
{
    int gx, gz, sx, sz;
    if (!effects->cloud) return 1;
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

int tv_effects_draw(const TvEffects *effects, SDL_Renderer *renderer,
                    const TvFlightCamera *camera, int clouds)
{
    if (clouds && !draw_clouds(effects, renderer, camera)) return 0;
    return draw_explosions(effects, renderer, camera)
        && draw_particles(effects, renderer, camera, effects->projectiles.particles,
                          effects->projectiles.count, NULL, 0);
}

int tv_effects_draw_enemy(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera,
                          const TvFighterShot *shot, const TvTerrain *terrain)
{
    PhotexParticle particles[2];
    enemy_particles(shot, terrain, particles);
    return draw_particles(effects, renderer, camera, particles, SDL_arraysize(particles), NULL, 0);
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
