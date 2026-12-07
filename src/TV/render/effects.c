#include "effects.h"
#include "particle.h"
#include "gpu_scene.h"
#include "texture.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Explosions are the original sprite animations from STARTUP.POD: BLAST for
   air impacts, BIGEX for ground impacts and BILLOW for organic targets, each
   sixteen 64x64 frames played as camera-facing billboards. The frames join
   the enhanced texture mechanism through tv_texture_indexed, so they are
   ClearReality-upscaled exactly like the rest of the game art. Projectile
   trails keep the procedural glow sprites introduced with the particle
   system. */
enum { FRAMES = 16, EFFECT_LIMIT = 16,
       FIRE_FRAMES = 4, GLOW_SPRITE = FIRE_FRAMES + 1, PARTICLE_SPRITES = GLOW_SPRITE + 1 };

typedef struct {
    double x, y, z, size, age;
    TvImpactType type;
    int active;
} Explosion;

struct TvEffects {
    SDL_Texture *frames[3][FRAMES];
    Explosion explosions[EFFECT_LIMIT];
    PhotexParticles projectiles;
    SDL_Texture *sprite;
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
    for (kind = 0; kind < 3; ++kind) for (i = 0; i < FRAMES; ++i) {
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
    }
    ok = 1;
done:
    tv_pod_free(&pod);
    return ok;
}

TvEffects *tv_effects_load(const char *path, SDL_Renderer *renderer, const TvTerrain *terrain)
{
    TvEffects *effects = calloc(1, sizeof(*effects));
    SDL_Surface *surface = NULL;
    if (!effects) { fprintf(stderr, "Cannot allocate explosion effects\n"); return NULL; }
    if (!path || !terrain || !load_frames(effects, path, renderer, terrain)) {
        fprintf(stderr, "Cannot load original explosion frames\n"); goto fail;
    }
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
        if (e->age >= (e->type == TV_IMPACT_GROUND ? 1.5
                       : e->type == TV_IMPACT_HIT ? 0.5 : 1.0)) e->active = 0;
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
        int frame, kind;
        if (!e->active) continue;
        x = camera->x + remainder(e->x - camera->x, 256);
        z = camera->z + remainder(e->z - camera->z, 256);
        kind = e->type == TV_IMPACT_GROUND ? 1 : e->type == TV_IMPACT_BILLOW ? 2 : 0;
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
                z + signs[j][0] * rz + vertical * uz, uv[j][0], kind ? uv[j][1] : 1 - uv[j][1]};
        }
        frame = (int)(e->age * FRAMES / (kind == 1 ? 1.5 : e->type == TV_IMPACT_HIT ? 0.5 : 1.0));
        if (frame >= FRAMES) frame = FRAMES - 1;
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

int tv_effects_draw(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera)
{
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

void tv_effects_free(TvEffects *effects)
{
    int i, kind;
    if (!effects) return;
    for (kind = 0; kind < 3; ++kind)
        for (i = 0; i < FRAMES; ++i)
            if (effects->frames[kind][i]) tv_texture_destroy(effects->frames[kind][i]);
    if (effects->sprite) SDL_DestroyTexture(effects->sprite);
    free(effects);
}
