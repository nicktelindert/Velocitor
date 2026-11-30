#include "effects.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FRAMES = 16, EFFECT_LIMIT = 16 };

typedef struct {
    double x, y, z, size, age;
    TvImpactType type;
    int active;
} Explosion;

struct TvEffects {
    SDL_Texture *frames[3][FRAMES];
    Explosion explosions[EFFECT_LIMIT];
};

void tv_effects_clear(TvEffects *effects)
{
    memset(effects->explosions, 0, sizeof(effects->explosions));
}

TvEffects *tv_effects_load(const char *path, SDL_Renderer *renderer, const TvTerrain *terrain)
{
    TvEffects *effects = calloc(1, sizeof(*effects));
    TvPod pod = {0};
    SDL_Surface *surface = NULL;
    unsigned char pixels[4096];
    int i, x, y, kind;
    static const char *names[] = {"BLAST", "BIGEX", "BILLOW"};
    if (!effects) { fprintf(stderr, "Cannot allocate explosion effects\n"); return NULL; }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open explosion archive: %s\n", path); goto fail;
    }
    surface = SDL_CreateRGBSurfaceWithFormat(0, 64, 64, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surface) { fprintf(stderr, "Cannot allocate explosion image: %s\n", SDL_GetError()); goto fail; }
    for (kind = 0; kind < 3; ++kind) for (i = 0; i < FRAMES; ++i) {
        char name[33];
        const TvPodEntry *entry;
        snprintf(name, sizeof(name), "ART\\%s%d.RAW", names[kind], i + 1);
        entry = tv_pod_find(&pod, name);
        if (!entry || entry->size != sizeof(pixels)
            || !tv_pod_read_entry(path, entry, pixels, sizeof(pixels))) {
            fprintf(stderr, "Cannot load explosion image: %s\n", name); goto fail;
        }
        for (y = 0; y < 64; ++y) {
            unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
            for (x = 0; x < 64; ++x) {
                unsigned index = pixels[y * 64 + x];
                memcpy(row + x * 4, terrain->palette + index * 3, 3);
                row[x * 4 + 3] = index ? 255 : 0;
            }
        }
        effects->frames[kind][i] = SDL_CreateTextureFromSurface(renderer, surface);
        if (!effects->frames[kind][i]
            || SDL_SetTextureBlendMode(effects->frames[kind][i], SDL_BLENDMODE_BLEND)
            || SDL_SetTextureScaleMode(effects->frames[kind][i], SDL_ScaleModeNearest)) {
            fprintf(stderr, "Cannot create explosion texture: %s\n", SDL_GetError()); goto fail;
        }
    }
    SDL_FreeSurface(surface);
    tv_pod_free(&pod);
    return effects;
fail:
    if (surface) SDL_FreeSurface(surface);
    tv_pod_free(&pod);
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
    for (i = 0; i < EFFECT_LIMIT; ++i) {
        Explosion *e = &effects->explosions[i];
        if (!e->active) continue;
        e->age += dt;
        if (e->age >= (e->type == TV_IMPACT_GROUND ? 1.5
                       : e->type == TV_IMPACT_HIT ? 0.5 : 1.0)) e->active = 0;
    }
}

int tv_effects_draw(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera)
{
    int i;
    double cy = cos(camera->yaw), sy = sin(camera->yaw);
    double cp = cos(camera->pitch), sp = sin(camera->pitch);
    for (i = 0; i < EFFECT_LIMIT; ++i) {
        const Explosion *e = &effects->explosions[i];
        TvFlightVertex vertices[4];
        double x, z, rx, ry, rz, ux, uy, uz;
        int j, frame, kind;
        static const int signs[4][2] = {{-1,-1},{1,-1},{1,1},{-1,1}};
        static const float uv[4][2] = {{0,1},{1,1},{1,0},{0,0}};
        if (!e->active) continue;
        x = camera->x + (e->x - camera->x) - floor((e->x - camera->x + 128) / 256) * 256;
        z = camera->z + (e->z - camera->z) - floor((e->z - camera->z + 128) / 256) * 256;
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
        if (!tv_flight_polygon(renderer, effects->frames[kind][frame], camera, vertices, 4,
                               (SDL_Color){255, 255, 255, 255})) return 0;
    }
    return 1;
}

void tv_effects_free(TvEffects *effects)
{
    int i, kind;
    if (!effects) return;
    for (kind = 0; kind < 3; ++kind)
        for (i = 0; i < FRAMES; ++i)
            if (effects->frames[kind][i]) SDL_DestroyTexture(effects->frames[kind][i]);
    free(effects);
}
