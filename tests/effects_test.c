#include <SDL3/SDL_main.h>
#include "effects.h"
#include "explosion_frames.h"
#include "particle.h"
#include "render_readback.h"
#include "tv_data.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

enum { WIDTH = 256, HEIGHT = 192 };

static int begin(SDL_Renderer *renderer, TvFlightCamera *camera)
{
    return SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255)
        && SDL_RenderClear(renderer)
        && (!camera->gpu || tv_gpu_scene_begin(camera->gpu, WIDTH, HEIGHT));
}

static int finish(SDL_Renderer *renderer, TvFlightCamera *camera, unsigned char *pixels)
{
    return (!camera->gpu || tv_gpu_scene_end(camera->gpu))
        && tv_render_read_rgba(renderer, NULL, pixels, WIDTH * 4);
}

static int wall(SDL_Renderer *renderer, const TvFlightCamera *camera, double z, SDL_Color color, int particle)
{
    TvFlightVertex vertices[] = {
        {-z, -z, z, 0, 1}, {z, -z, z, 1, 1},
        {z, z, z, 1, 0}, {-z, z, z, 0, 0}
    };
    return particle ? tv_flight_particle_polygon(renderer, NULL, camera, vertices, 4, color)
                    : tv_flight_polygon(renderer, NULL, camera, vertices, 4, color);
}

/* True when the original game data is present: the archive-based effects
   checks need it; the pipeline has no data and skips them. */
static int game_data_available(void)
{
    SDL_PathInfo info;
    return SDL_GetPathInfo("TV/STARTUP.POD", &info)
        && info.type == SDL_PATHTYPE_FILE;
}

int main(int argc, char **argv)
{
    int gpu = argc > 1 && !strcmp(argv[1], "--vulkan");
    int data = game_data_available();
    SDL_Window *window = NULL;
    SDL_Surface *surface = NULL;
    SDL_Renderer *renderer;
    TvGpuScene *scene = NULL;
    TvFlightCamera camera = {.width = WIDTH, .height = HEIGHT};
    TvWeaponImpact impact = {.z = 2, .size = .5, .type = TV_IMPACT_GROUND};
    unsigned char background[WIDTH * HEIGHT * 4], image[sizeof(background)], later[sizeof(background)];
    PhotexParticles *a = calloc(1, sizeof(*a)), *b = calloc(1, sizeof(*b));
    PhotexParticle p = {.position = {1, 2, 3}, .velocity = {2, 3, 4},
                        .acceleration = {0, -2, 0}, .lifetime = 1};
    CHECK(a && b);
    photex_particles_add(a, &p); photex_particles_add(b, &p);
    photex_particles_step(a, .5);
    photex_particles_step(b, .25); photex_particles_step(b, .25);
    CHECK(a->count == 1 && b->count == 1);
    CHECK(fabs(a->particles[0].position[1] - b->particles[0].position[1]) < 1e-12);
    photex_particles_step(a, .5);
    CHECK(a->count == 0);
    p.age = -.25;
    photex_particles_add(a, &p);
    photex_particles_step(a, .2);
    CHECK(a->particles[0].position[0] == 1);
    photex_particles_step(a, .15);
    CHECK(fabs(a->particles[0].position[0] - 1.2) < 1e-12);
    photex_particles_clear(a);
    p.age = 0;
    for (int i = 0; i < PHOTEX_PARTICLE_LIMIT + 10; ++i) photex_particles_add(a, &p);
    CHECK(a->count == PHOTEX_PARTICLE_LIMIT);
    p.position[0] = 42;
    photex_particles_add(a, &p);
    CHECK(a->particles[10].position[0] == 42);
    photex_particles_clear(a);
    CHECK(a->count == 0);
    free(a); free(b);

    /* The generated high-resolution explosion frames exist, have the expected
       size and actually contain fire; the final frame of every animation may
       be empty because the original animations fade out completely too. */
    {
        SDL_Surface **frames = tv_explosion_frames_generate();
        CHECK(frames);
        for (int i = 0; i < TV_EXPLOSION_KINDS * TV_EXPLOSION_FRAMES; ++i) {
            CHECK(frames[i] && frames[i]->w == 256 && frames[i]->h == 256);
            size_t opaque = 0;
            const unsigned char *pixels = frames[i]->pixels;
            for (size_t j = 0; j < (size_t)frames[i]->w * frames[i]->h; ++j)
                if (pixels[4 * j + 3]) ++opaque;
            if (i % TV_EXPLOSION_FRAMES == TV_EXPLOSION_FRAMES - 1) {
                if (opaque) fprintf(stderr, "frame %d unexpectedly opaque: %zu\n", i, opaque);
                CHECK(opaque == 0);
            } else {
                if (opaque <= 100) fprintf(stderr, "frame %d too dim: %zu\n", i, opaque);
                CHECK(opaque > 100);
            }
        }
        tv_explosion_frames_free(frames);
    }

    /* The archive-based effects checks need the game data; the
       generated explosion frames above already prove the sprite
       pipeline without it. */
    if (!data) {
        puts("No game data; skipping the archive-based effects checks.");
        SDL_Quit();
        return 0;
    }
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    if (gpu) {
        CHECK(SDL_SetHint(SDL_HINT_GPU_DRIVER, "vulkan"));
        window = SDL_CreateWindow("Particle test", WIDTH, HEIGHT, SDL_WINDOW_HIDDEN);
        CHECK(window);
        renderer = SDL_CreateRenderer(window, "gpu");
        CHECK(renderer);
        scene = tv_gpu_scene_create(renderer);
        CHECK(scene);
        camera.gpu = scene;
    } else {
        surface = SDL_CreateSurface(WIDTH, HEIGHT, SDL_PIXELFORMAT_RGBA32);
        CHECK(surface);
        renderer = SDL_CreateSoftwareRenderer(surface);
        CHECK(renderer);
    }
    /* The original explosion frames come from STARTUP.POD, indexed against
       the terrain palette; VGA.ACT stands in for the level palette here. */
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    CHECK(terrain);
    {
        TvPod pod = {0};
        const TvPodEntry *entry;
        CHECK(tv_pod_read("TV/STARTUP.POD", &pod));
        entry = tv_pod_find(&pod, "ART\\VGA.ACT");
        CHECK(entry && tv_pod_read_entry("TV/STARTUP.POD", entry, terrain->palette,
                                         sizeof(terrain->palette)));
        tv_pod_free(&pod);
    }
    TvEffects *effects = tv_effects_load("TV/STARTUP.POD", "TV/CDROM.POD", renderer, terrain);
    CHECK(effects);
    CHECK(tv_effects_has_clouds(effects));
    /* Space levels give the game data STARS.VOX instead of a sky map: the
       game data gives them no cloud deck. */
    terrain->star_sky = 1;
    {
        TvEffects *space = tv_effects_load("TV/STARTUP.POD", "TV/CDROM.POD", renderer, terrain);
        CHECK(space && !tv_effects_has_clouds(space));
        tv_effects_free(space);
    }
    terrain->star_sky = 0;
    CHECK(begin(renderer, &camera) && finish(renderer, &camera, background));
    tv_effects_add(effects, &impact);
    tv_effects_step(effects, .2);
    CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
          && finish(renderer, &camera, image));
    CHECK(memcmp(background, image, sizeof(image)));
    size_t bright = 0;
    for (size_t i = 0; i < WIDTH * HEIGHT; ++i)
        if (image[4 * i] >= 180 && image[4 * i + 1] >= 150 && image[4 * i + 2] >= 100) ++bright;
    CHECK(bright > 0);
    camera.clip_x_min = 0; camera.clip_x_max = 10;
    CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
          && finish(renderer, &camera, later));
    size_t right = 0;
    for (size_t y = 0; y < HEIGHT; ++y) for (size_t x = 0; x < WIDTH; ++x) {
        size_t pixel = (y * WIDTH + x) * 4;
        int changed = memcmp(background + pixel, later + pixel, 3) != 0;
        if (x < WIDTH / 2) CHECK(!changed);
        else right += changed;
    }
    CHECK(right > 0);
    camera.clip_x_min = camera.clip_x_max = 0;
    if (gpu && argc > 2) {
        SDL_Surface *capture = SDL_CreateSurfaceFrom(WIDTH, HEIGHT, SDL_PIXELFORMAT_RGBA32, image, WIDTH * 4);
        CHECK(capture && SDL_SaveBMP(capture, argv[2]));
        SDL_DestroySurface(capture);
    }
    /* The original sprite animation reaches its deep orange mushroom phase
       around 0.75s, later than the particle system it replaces. */
    tv_effects_step(effects, .55);
    CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
          && finish(renderer, &camera, later));
    CHECK(memcmp(image, later, sizeof(image)));
    size_t orange = 0;
    for (size_t i = 0; i < WIDTH * HEIGHT; ++i) {
        unsigned r = later[4 * i], g = later[4 * i + 1], b = later[4 * i + 2];
        if (r >= 140 && g >= 40 && g * 4 <= r * 3 && b * 10 <= r * 3) ++orange;
    }
    CHECK(orange >= 20);
    tv_effects_step(effects, 2);
    CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
          && finish(renderer, &camera, later));
    CHECK(!memcmp(background, later, sizeof(image)));

    impact.x = 255.9; impact.type = TV_IMPACT_AIR;
    tv_effects_add(effects, &impact);
    tv_effects_step(effects, .2);
    CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
          && finish(renderer, &camera, image));
    CHECK(memcmp(background, image, sizeof(image)));
    tv_effects_clear(effects);
    CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
          && finish(renderer, &camera, later));
    CHECK(!memcmp(background, later, sizeof(image)));
    for (int type = TV_IMPACT_HIT; type <= TV_IMPACT_BILLOW; ++type) {
        impact.x = 0;
        impact.type = (TvImpactType)type;
        tv_effects_add(effects, &impact);
        tv_effects_step(effects, .12);
        CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
              && finish(renderer, &camera, image));
        CHECK(memcmp(background, image, sizeof(image)));
        tv_effects_step(effects, 2);
        CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
              && finish(renderer, &camera, image));
        CHECK(!memcmp(background, image, sizeof(image)));
    }

    terrain->palette[223 * 3] = 255; terrain->palette[223 * 3 + 1] = 80;
    terrain->palette[223 * 3 + 2] = 240;
    terrain->palette[148 * 3] = 50; terrain->palette[148 * 3 + 1] = 120;
    terrain->palette[148 * 3 + 2] = 255;
    TvPlayerWeapon weapon = {0};
    for (int gun = TV_GUN_PAC; gun <= TV_GUN_SWT; ++gun) {
        weapon.shots[0] = (TvPlayerShot){.z = 1, .vx = 1, .active = 1, .gun = gun};
        tv_effects_projectiles(effects, &weapon, NULL, 0, terrain);
        CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
              && finish(renderer, &camera, image));
        size_t colored = 0;
        int left = WIDTH, right_edge = 0, top = HEIGHT, bottom = 0;
        for (int y = 0; y < HEIGHT; ++y) for (int x = 0; x < WIDTH; ++x) {
            size_t pixel = (y * WIDTH + x) * 4;
            unsigned r = image[pixel], g = image[pixel + 1], b = image[pixel + 2];
            if (r || g || b) {
                if (x < left) left = x;
                if (x > right_edge) right_edge = x;
                if (y < top) top = y;
                if (y > bottom) bottom = y;
                if ((gun == TV_GUN_PAC && g > r && g > b)
                    || (gun == TV_GUN_ION && r > g && g > b)
                    || (gun == TV_GUN_RTL && r > g && b > g)
                    || (gun >= TV_GUN_MAM && r > g && g > b)) ++colored;
            }
        }
        CHECK(colored >= 4);
        if (gun == TV_GUN_PAC || gun == TV_GUN_RTL) CHECK(right_edge - left > bottom - top);
    }
    weapon.shots[0] = (TvPlayerShot){.x = 255.9, .z = 1, .vx = 1, .active = 1, .gun = TV_GUN_PAC};
    tv_effects_projectiles(effects, &weapon, NULL, 0, terrain);
    CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
          && finish(renderer, &camera, image));
    CHECK(memcmp(background, image, sizeof(image)));
    weapon.shots[0].active = 0;
    tv_effects_projectiles(effects, &weapon, NULL, 0, terrain);
    CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
          && finish(renderer, &camera, image));
    CHECK(!memcmp(background, image, sizeof(image)));
    TvFighterShot enemy = {.z = 1, .active = 1};
    for (int type = 0; type < 2; ++type) {
        enemy.type = type;
        tv_effects_projectiles(effects, NULL, &enemy, 1, terrain);
        CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
              && finish(renderer, &camera, image));
        size_t colored = 0;
        for (size_t i = 0; i < WIDTH * HEIGHT; ++i) {
            unsigned r = image[4 * i], g = image[4 * i + 1], b = image[4 * i + 2];
            if (type ? b > g && g > r : r > g && b > g) ++colored;
        }
        CHECK(colored >= 4);
    }
    if (!gpu) {
        camera.clip_x_min = 0; camera.clip_x_max = 10;
        CHECK(begin(renderer, &camera) && tv_effects_draw_enemy(effects, renderer, &camera, &enemy, terrain)
              && finish(renderer, &camera, image));
        size_t visible = 0;
        for (size_t y = 0; y < HEIGHT; ++y) for (size_t x = 0; x < WIDTH; ++x) {
            size_t pixel = (y * WIDTH + x) * 4;
            int changed = memcmp(background + pixel, image + pixel, 3) != 0;
            if (x < WIDTH / 2) CHECK(!changed);
            else visible += changed;
        }
        CHECK(visible > 0);
        camera.clip_x_min = camera.clip_x_max = 0;
    }
    enemy.active = 0;
    tv_effects_projectiles(effects, NULL, &enemy, 1, terrain);
    CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
          && finish(renderer, &camera, image));
    CHECK(!memcmp(background, image, sizeof(image)));

    if (gpu) {
        TvGpuFog fog = {
            .camera_density = {0, 0, 0, .4},
            .right_height = {1, 0, 0, -100}, .up_falloff = {0, 1, 0, 0},
            .forward_haze = {0, 0, 1, .25}, .color_distance = {.2, .4, .6, 8},
            .sky_variation = {1, 1, 1, 0}
        };
        float focal = (float)tv_flight_projection(&camera).focal;
        impact.x = 0;
        tv_effects_add(effects, &impact);
        tv_effects_step(effects, .2);
        for (int mode = 0; mode < 4; ++mode) {
            CHECK(begin(renderer, &camera));
            if (mode & 1) CHECK(tv_gpu_scene_ambient_occlusion(scene, focal));
            if (mode & 2) CHECK(tv_gpu_scene_volumetric_fog(scene, focal, &fog));
            CHECK(wall(renderer, &camera, 1, (SDL_Color){30, 60, 90, 255}, 0)
                  && finish(renderer, &camera, background));
            CHECK(begin(renderer, &camera));
            if (mode & 1) CHECK(tv_gpu_scene_ambient_occlusion(scene, focal));
            if (mode & 2) CHECK(tv_gpu_scene_volumetric_fog(scene, focal, &fog));
            CHECK(wall(renderer, &camera, 1, (SDL_Color){30, 60, 90, 255}, 0)
                  && tv_effects_draw(effects, renderer, &camera, 0) && finish(renderer, &camera, image));
            CHECK(!memcmp(background, image, sizeof(image)));
            CHECK(begin(renderer, &camera));
            if (mode & 1) CHECK(tv_gpu_scene_ambient_occlusion(scene, focal));
            if (mode & 2) CHECK(tv_gpu_scene_volumetric_fog(scene, focal, &fog));
            CHECK(wall(renderer, &camera, 3, (SDL_Color){30, 60, 90, 255}, 0)
                  && finish(renderer, &camera, background));
            CHECK(begin(renderer, &camera));
            if (mode & 1) CHECK(tv_gpu_scene_ambient_occlusion(scene, focal));
            if (mode & 2) CHECK(tv_gpu_scene_volumetric_fog(scene, focal, &fog));
            CHECK(wall(renderer, &camera, 3, (SDL_Color){30, 60, 90, 255}, 0)
                  && tv_effects_draw(effects, renderer, &camera, 0) && finish(renderer, &camera, image));
            CHECK(memcmp(background, image, sizeof(image)));
        }
        tv_effects_clear(effects);
        weapon.shots[0] = (TvPlayerShot){.z = 2, .vx = 1, .active = 1, .gun = TV_GUN_PAC};
        tv_effects_projectiles(effects, &weapon, NULL, 0, terrain);
        CHECK(begin(renderer, &camera)
              && wall(renderer, &camera, 1, (SDL_Color){30, 60, 90, 255}, 0)
              && finish(renderer, &camera, background));
        CHECK(begin(renderer, &camera)
              && wall(renderer, &camera, 1, (SDL_Color){30, 60, 90, 255}, 0)
              && tv_effects_draw(effects, renderer, &camera, 0)
              && finish(renderer, &camera, image));
        CHECK(!memcmp(background, image, sizeof(image)));
        tv_effects_clear(effects);
        CHECK(begin(renderer, &camera)
              && wall(renderer, &camera, 1, (SDL_Color){255, 0, 0, 128}, 1)
              && wall(renderer, &camera, 2, (SDL_Color){0, 255, 0, 128}, 1)
              && finish(renderer, &camera, image));
        size_t center = (HEIGHT / 2 * WIDTH + WIDTH / 2) * 4;
        CHECK(image[center] > 30 && image[center + 1] > 30);
        for (int i = 0; i < 60; ++i) {
            impact.x = (i % 5 - 2) * .1;
            impact.type = TV_IMPACT_GROUND;
            tv_effects_add(effects, &impact);
        }
        for (int frame = 0; frame < 5; ++frame) {
            tv_effects_step(effects, .05);
            CHECK(begin(renderer, &camera) && tv_effects_draw(effects, renderer, &camera, 0)
                  && finish(renderer, &camera, image));
        }
    }
    free(terrain);
    tv_effects_free(effects);
    tv_gpu_scene_destroy(scene);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_DestroySurface(surface);
    SDL_Quit();
    return 0;
}
