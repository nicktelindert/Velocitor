#include "explosion_frames.h"

#include <math.h>
#include <stdlib.h>

/* High-resolution replacements for the original 64x64 explosion sprites.
   Every animation is rebuilt from the same ingredients as the original art:
   a fireball of overlapping lobes that swells, cools and breaks apart, with
   turbulent noise for the mottled, puffy surface. BLAST is the small air
   burst that fragments into drifting embers, BIGEX is the ground blast that
   rises into a mushroom cap on a stem, and BILLOW is the slow organic smoke
   cloud. The frames are generated once at 256x256 and drawn with linear
   filtering, so they stay smooth at any distance without AI upscaling. */
enum { SIZE = 256 };

typedef struct {
    double x, y, radius, weight;
} Lobe;

/* Deterministic 3D value noise in [0,1); the third dimension is the animation
   time, so consecutive frames churn smoothly instead of flickering. */
static uint32_t hash_point(uint32_t x, uint32_t y, uint32_t z)
{
    uint32_t n = x * 0x8da6b343u + y * 0xd8163841u + z * 0xcb1ab31fu;
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    return n & 0xffffu;
}

static double noise3(double x, double y, double z)
{
    int ix = (int)floor(x), iy = (int)floor(y), iz = (int)floor(z);
    double fx = x - ix, fy = y - iy, fz = z - iz;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    fz = fz * fz * (3 - 2 * fz);
    double c000 = hash_point(ix, iy, iz) / 65535.0;
    double c100 = hash_point(ix + 1, iy, iz) / 65535.0;
    double c010 = hash_point(ix, iy + 1, iz) / 65535.0;
    double c110 = hash_point(ix + 1, iy + 1, iz) / 65535.0;
    double c001 = hash_point(ix, iy, iz + 1) / 65535.0;
    double c101 = hash_point(ix + 1, iy, iz + 1) / 65535.0;
    double c011 = hash_point(ix, iy + 1, iz + 1) / 65535.0;
    double c111 = hash_point(ix + 1, iy + 1, iz + 1) / 65535.0;
    double a = c000 + (c100 - c000) * fx, b = c010 + (c110 - c010) * fx;
    double c = c001 + (c101 - c001) * fx, d = c011 + (c111 - c011) * fx;
    a += (b - a) * fy;
    c += (d - c) * fy;
    return a + (c - a) * fz;
}

/* The mottled surface: three octaves whose sample domain drifts upward for
   the fire animations, so the flames visibly rise while they burn. */
static double turbulence(double x, double y, double t, int kind)
{
    double drift = t * (kind == 2 ? 1.4 : 2.6);
    return .5 * noise3(x * 4 + kind * 13.7, y * 4 + drift, t * 3)
         + .3 * noise3(x * 9 + drift * .6, y * 9 + kind * 7.1, t * 5)
         + .2 * noise3(x * 18, y * 18 - drift * 1.2, t * 9 + kind * 3.3);
}

/* A finer octave pair used purely for shading: it adds the cauliflower
   texture inside the fireball without changing the silhouette. */
static double detail_noise(double x, double y, double t, int kind)
{
    double drift = t * (kind == 2 ? 1.4 : 2.6);
    return .6 * noise3(x * 14 + kind * 5.1, y * 14 + drift * 1.4, t * 7 + kind)
         + .4 * noise3(x * 28 - drift, y * 28 + kind * 11.3, t * 12);
}

static int blast_lobes(double t, Lobe *lobes)
{
    static const double dirs[4][2] = {{-.55, -.28}, {.48, -.4}, {.3, .4}, {-.36, .42}};
    int n = 0;
    /* One fireball swells for the first half, then hands over to fragments
       that drift apart, shrink and cool for the rest of the animation.
       Attached puffs keep the swelling ball from reading as a circle. */
    double grow = fmin(1, t / .5);
    double main_fade = t < .5 ? 1 : fmax(0, 1 - (t - .5) / .42);
    if (main_fade > 0) {
        double radius = .08 + .23 * (1 - (1 - grow) * (1 - grow));
        lobes[n++] = (Lobe){.5, .5, radius, .95 * main_fade};
        lobes[n++] = (Lobe){.5 - .13 * grow, .44 + .04 * grow, .55 * radius, .6 * main_fade};
        lobes[n++] = (Lobe){.5 + .12 * grow, .56, .5 * radius, .55 * main_fade};
    }
    for (int k = 0; k < 4; ++k) {
        double s = fmax(0, fmin(1, (t - .4) / .6));
        if (s <= 0) continue;
        lobes[n++] = (Lobe){.5 + dirs[k][0] * .34 * s, .5 + dirs[k][1] * .34 * s,
                            .16 - .06 * s, .8 * (1 - s * s)};
    }
    return n;
}

static int bigex_lobes(double t, Lobe *lobes)
{
    int n = 0;
    /* The fireball lifts off the ground while it swells, then flattens into
       the cap of a mushroom on a narrow stem before the blast fades away. */
    double rise = fmin(1, t / .5);
    double ease = 1 - (1 - rise) * (1 - rise);
    double fade = t < .78 ? 1 : fmax(0, 1 - (t - .78) / .22);
    double cap = fmax(0, fmin(1, (t - .4) / .45));
    lobes[n++] = (Lobe){.5, .84 - .36 * ease, .07 + .26 * ease, fade * (1 - .55 * cap)};
    lobes[n++] = (Lobe){.5 + .1 * ease, .78 - .3 * ease, .4 * (.07 + .26 * ease),
                        .5 * fade * (1 - .4 * cap)};
    if (cap > 0) {
        lobes[n++] = (Lobe){.5 - .26 * cap, .47, .17 + .03 * cap, .6 * cap * fade};
        lobes[n++] = (Lobe){.5 + .26 * cap, .47, .17 + .03 * cap, .6 * cap * fade};
        lobes[n++] = (Lobe){.5, .44, .18, .65 * cap * fade};
        lobes[n++] = (Lobe){.5, .68, .085, .55 * cap * fade};
    }
    return n;
}

static int billow_lobes(double t, Lobe *lobes)
{
    int n = 0;
    /* A slow organic billow: several puffs swell together, drift a little
       and dissolve without ever glowing hot. */
    double grow = fmin(1, t / .6);
    double ease = 1 - (1 - grow) * (1 - grow);
    double fade = t < .75 ? 1 : fmax(0, 1 - (t - .75) / .25);
    lobes[n++] = (Lobe){.5, .5 - .03 * ease, .09 + .22 * ease, .85 * fade};
    lobes[n++] = (Lobe){.36 + .06 * ease, .42, .12 + .06 * ease, .6 * fade};
    lobes[n++] = (Lobe){.64 - .05 * ease, .56, .12 + .07 * ease, .65 * fade};
    lobes[n++] = (Lobe){.5, .66 - .06 * ease, .11 + .05 * ease, .55 * fade};
    lobes[n++] = (Lobe){.44, .35 + .05 * ease, .1 + .05 * ease, .5 * fade};
    lobes[n++] = (Lobe){.6, .4, .09 + .04 * ease, .4 * fade};
    return n;
}

static void ramp_lookup(const double stops[][3], int count, double heat, unsigned char *rgb)
{
    double s = fmax(0, fmin(1, heat)) * (count - 1);
    int i = (int)s;
    if (i >= count - 1) i = count - 2;
    double f = s - i;
    for (int c = 0; c < 3; ++c)
        rgb[c] = (unsigned char)(stops[i][c] + (stops[i + 1][c] - stops[i][c]) * f + .5);
}

static void fire_ramp(double heat, unsigned char *rgb)
{
    static const double stops[][3] = {
        {40, 10, 6}, {150, 42, 8}, {222, 96, 14}, {255, 166, 34}, {255, 224, 120}, {255, 255, 242}
    };
    ramp_lookup(stops, 6, heat, rgb);
}

static void billow_ramp(double heat, unsigned char *rgb)
{
    static const double stops[][3] = {
        {28, 20, 12}, {84, 58, 32}, {148, 106, 60}, {204, 160, 100}, {240, 214, 158}
    };
    ramp_lookup(stops, 5, heat, rgb);
}

static void render_frame(int kind, int frame, unsigned char *pixels)
{
    double t = frame / (double)(TV_EXPLOSION_FRAMES - 1);
    Lobe lobes[8];
    int count = kind == 0 ? blast_lobes(t, lobes)
              : kind == 1 ? bigex_lobes(t, lobes) : billow_lobes(t, lobes);
    /* Fire cools from white-hot to deep red as the animation progresses;
       the organic billow never gets hot at all. */
    double heat_scale;
    if (kind == 2) heat_scale = .5;
    else if (kind == 1) heat_scale = t < .5 ? 1 : 1 - .55 * (t - .5) / .5;
    else heat_scale = t < .45 ? 1 : 1 - .35 * (t - .45) / .55;
    for (int y = 0; y < SIZE; ++y) {
        unsigned char *row = pixels + (size_t)y * SIZE * 4;
        double py = (y + .5) / SIZE;
        for (int x = 0; x < SIZE; ++x) {
            double px = (x + .5) / SIZE;
            double field = 0;
            for (int i = 0; i < count; ++i) {
                double dx = (px - lobes[i].x) / lobes[i].radius;
                double dy = (py - lobes[i].y) / lobes[i].radius;
                double d2 = dx * dx + dy * dy;
                if (d2 < 1) {
                    double bump = (1 - d2) * (1 - d2);
                    field += lobes[i].weight * bump;
                }
            }
            if (field <= 0) { row[4 * x + 3] = 0; continue; }
            /* Strong noise contrast carves the puffy, mottled surface and
               eats irregular bites out of the silhouette. */
            field *= kind == 2 ? .42 + 1.15 * turbulence(px, py, t, kind)
                               : .5 + turbulence(px, py, t, kind);
            double heat = fmax(0, fmin(1, field * heat_scale * 1.2));
            double alpha = fmax(0, fmin(1, (field - .15) * 5));
            unsigned char rgb[3];
            if (kind == 2) billow_ramp(heat, rgb); else fire_ramp(heat, rgb);
            /* The shading noise turns the smooth ramp into the puffy,
               mottled surface of the original artwork. Darker patches shift
               toward red instead of going gray, so the fire stays hot. */
            static const double base[2][3] = {{.78, .68, .58}, {.7, .6, .55}};
            static const double amp[2][3] = {{.35, .32, .28}, {.4, .32, .28}};
            double n = detail_noise(px, py, t, kind);
            for (int c = 0; c < 3; ++c) {
                double shade = base[kind == 2][c] + amp[kind == 2][c] * n;
                rgb[c] = (unsigned char)(fmax(0, fmin(255, rgb[c] * shade)) + .5);
            }
            row[4 * x] = rgb[0];
            row[4 * x + 1] = rgb[1];
            row[4 * x + 2] = rgb[2];
            row[4 * x + 3] = (unsigned char)(alpha * 255 + .5);
        }
    }
}

SDL_Surface **tv_explosion_frames_generate_kind(int kind)
{
    SDL_Surface **frames = malloc(TV_EXPLOSION_FRAMES * sizeof(*frames));
    if (!frames) return NULL;
    for (int i = 0; i < TV_EXPLOSION_FRAMES; ++i) {
        frames[i] = SDL_CreateSurface(SIZE, SIZE, SDL_PIXELFORMAT_RGBA32);
        if (!frames[i]) {
            for (int j = 0; j < i; ++j) SDL_DestroySurface(frames[j]);
            free(frames);
            return NULL;
        }
        render_frame(kind, i, frames[i]->pixels);
    }
    return frames;
}

SDL_Surface **tv_explosion_frames_generate(void)
{
    int count = TV_EXPLOSION_KINDS * TV_EXPLOSION_FRAMES, made = 0;
    SDL_Surface **frames = malloc(count * sizeof(*frames));
    if (!frames) return NULL;
    for (int i = 0; i < count; ++i) {
        frames[i] = SDL_CreateSurface(SIZE, SIZE, SDL_PIXELFORMAT_RGBA32);
        if (!frames[i]) goto fail;
        made++;
        render_frame(i / TV_EXPLOSION_FRAMES, i % TV_EXPLOSION_FRAMES, frames[i]->pixels);
    }
    return frames;
fail:
    for (int i = 0; i < made; ++i) SDL_DestroySurface(frames[i]);
    free(frames);
    return NULL;
}

void tv_explosion_frames_free(SDL_Surface **frames)
{
    if (!frames) return;
    for (int i = 0; i < TV_EXPLOSION_KINDS * TV_EXPLOSION_FRAMES; ++i)
        if (frames[i]) SDL_DestroySurface(frames[i]);
    free(frames);
}
