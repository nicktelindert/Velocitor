#include <SDL3/SDL_main.h>
#include "render_readback.h"
#include "tunnel_flight.h"
#include "cave.h"
#include "transition.h"
#include "test_pilot.h"
#include "route.h"
#include "weapon.h"
#include "player_collision.h"
#include "model_render.h"
#include "text_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static int check_mouth_sprite(TvTunnelFlight *tunnel, const TvTerrain *terrain,
                              SDL_Renderer *renderer)
{
    const double offsets[][2] = {{0, 0}, {0.8, 0.4}, {-1.0, 0.5}};
    SDL_Texture *mouth = tunnel->mouth, *solid;
    SDL_Surface *surface;
    unsigned char *image;
    double x = tv_world_to_map(tunnel->portals.portals[0].entrance[0]);
    double z = tv_world_to_map(tunnel->portals.portals[0].entrance[2]);
    double y = tv_terrain_height(terrain, x, z);
    size_t i, test;
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 231, 173, 91, 255)));
    solid = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    CHECK(solid != NULL);
    image = malloc(1024 * 768 * 4);
    CHECK(image != NULL);
    tunnel->mouth = solid;
    for (test = 0; test < sizeof(offsets) / sizeof(offsets[0]); ++test) {
        TvFlightCamera camera = {.x = x + offsets[test][0], .y = y + 1.5,
                                 .z = z + offsets[test][1]};
        size_t colored = 0;
        camera.yaw = atan2(x - camera.x, z - camera.z);
        camera.pitch = atan2(y - camera.y, hypot(x - camera.x, z - camera.z));
        CHECK(SDL_SetRenderDrawColor(renderer, 64, 64, 64, 255) && SDL_RenderClear(renderer));
        CHECK(tv_tunnel_draw_mouth(tunnel, renderer, terrain, &camera));
        CHECK(tv_render_read_rgba(renderer, NULL, image, 1024 * 4));
        for (i = 0; i < 1024 * 768; ++i) {
            if (image[4 * i] == 231 && image[4 * i + 1] == 173 && image[4 * i + 2] == 91)
                ++colored;
        }
        i = (384 * 1024 + 512) * 4;
        CHECK(colored > 10000 && image[i] == 231 && image[i + 1] == 173 && image[i + 2] == 91);
    }
    tunnel->mouth = mouth;
    free(image);
    SDL_DestroyTexture(solid);
    return 0;
}

static int check_mouth_opening(TvTunnelFlight *tunnel, const TvTerrain *terrain,
                               SDL_Renderer *renderer)
{
    const double offsets[][2] = {{0, 0}, {0.8, 0.4}, {-1.0, 0.5}};
    SDL_Texture *original[TV_MAX_TEXTURES], *wall, *empty;
    SDL_Surface *surface;
    unsigned char *baseline, *image;
    double x = tv_world_to_map(tunnel->portals.portals[0].entrance[0]);
    double z = tv_world_to_map(tunnel->portals.portals[0].entrance[2]);
    double y = tv_terrain_height(terrain, x, z);
    size_t i, test;
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0)));
    empty = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 250, 1, 250, 255)));
    wall = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    CHECK(empty != NULL && wall != NULL && SDL_SetTextureBlendMode(empty, SDL_BLENDMODE_BLEND));
    baseline = malloc(1024 * 768 * 4);
    image = malloc(1024 * 768 * 4);
    CHECK(baseline != NULL && image != NULL);
    for (i = 0; i < tunnel->texture_count; ++i) original[i] = tunnel->textures[i];
    for (test = 0; test < sizeof(offsets) / sizeof(offsets[0]); ++test) {
        TvFlightCamera camera = {.x = x + offsets[test][0], .y = y + 1.5,
                                 .z = z + offsets[test][1]};
        size_t changed = 0, leaked = 0;
        int px, py;
        camera.yaw = atan2(x - camera.x, z - camera.z);
        camera.pitch = atan2(y - camera.y, hypot(x - camera.x, z - camera.z));
        for (i = 0; i < tunnel->texture_count; ++i) tunnel->textures[i] = empty;
        CHECK(SDL_SetRenderDrawColor(renderer, 64, 64, 64, 255) && SDL_RenderClear(renderer));
        CHECK(tv_tunnel_draw_mouth(tunnel, renderer, terrain, &camera));
        CHECK(tv_render_read_rgba(renderer, NULL, baseline, 1024 * 4));
        for (i = 0; i < tunnel->texture_count; ++i) tunnel->textures[i] = wall;
        CHECK(SDL_SetRenderDrawColor(renderer, 64, 64, 64, 255) && SDL_RenderClear(renderer));
        CHECK(tv_tunnel_draw_mouth(tunnel, renderer, terrain, &camera));
        CHECK(tv_render_read_rgba(renderer, NULL, image, 1024 * 4));
        for (py = 1; py < 767; ++py) for (px = 1; px < 1023; ++px) {
            size_t p = ((size_t)py * 1024 + px) * 4;
            int dx, dy, in_opening = 0;
            if (!memcmp(baseline + p, image + p, 4)) continue;
            ++changed;
            for (dy = -1; dy <= 1; ++dy) for (dx = -1; dx <= 1; ++dx) {
                size_t q = ((size_t)(py + dy) * 1024 + px + dx) * 4;
                if (!baseline[q] && !baseline[q + 1] && !baseline[q + 2]) in_opening = 1;
            }
            if (!in_opening) ++leaked;
        }
        CHECK(changed > 100 && leaked == 0);
    }
    for (i = 0; i < tunnel->texture_count; ++i) tunnel->textures[i] = original[i];
    free(baseline);
    free(image);
    SDL_DestroyTexture(wall);
    SDL_DestroyTexture(empty);
    return 0;
}

static int check_obstacle_texture(SDL_Renderer *renderer)
{
    TvTunnelSegment segment = {.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
        .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096,
        .obstacle = 11, .obstacle_texture = 1};
    TvTunnelFlight tunnel = {.tunnel = {&segment, 1}};
    TvFlightCamera camera = {.z = -1};
    SDL_Surface *surface;
    SDL_Texture *wall, *obstacle;
    unsigned char before[4], after[4];
    int y;
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0)));
    wall = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    CHECK(wall != NULL && SDL_SetTextureBlendMode(wall, SDL_BLENDMODE_BLEND));
    surface = SDL_CreateSurface(1, 256, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    for (y = 0; y < 256; ++y)
        CHECK(SDL_FillSurfaceRect(surface, &(SDL_Rect){0, y, 1, 1},
                           SDL_MapSurfaceRGBA(surface, (Uint8)y, 0, 0, 255)));
    obstacle = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    CHECK(obstacle != NULL);
    tunnel.textures[0] = wall;
    tunnel.textures[1] = obstacle;
    tunnel.time = 0.5 * TV_TUNNEL_GAME_SECOND;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 139, 1, 1}, before, 4));
    tunnel.time = TV_TUNNEL_GAME_SECOND;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 139, 1, 1}, after, 4));
    CHECK(before[0] > 0 && after[0] > 0 && abs((int)before[0] - (int)after[0]) > 20);
    SDL_DestroyTexture(wall);
    SDL_DestroyTexture(obstacle);
    return 0;
}

typedef struct {
    TvFlightVertex quad[4];
    SDL_Texture *texture;
    int calls;
} OcclusionScene;

static int draw_occlusion_scene(void *context, SDL_Renderer *renderer, const TvFlightCamera *slice)
{
    OcclusionScene *scene = context;
    TvFlightBatch batch = {.renderer = renderer};
    ++scene->calls;
    return tv_flight_polygon_batch(&batch, scene->texture, slice, scene->quad, 4,
                                   (SDL_Color){255, 255, 255, 255})
        && tv_flight_batch_flush(&batch);
}

static int check_occlusion(SDL_Renderer *renderer)
{
    TvTunnelSegment segments[3];
    TvTunnelFlight tunnel = {.tunnel = {segments, 3}};
    TvFlightCamera camera = {.z = -1};
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *wall, *obstacle, *object;
    OcclusionScene scene = {.quad = {{-.9, -.9, 1.5, 0, 0}, {.9, -.9, 1.5, 1, 0},
                                     {.9, .9, 1.5, 1, 1}, {-.9, .9, 1.5, 0, 1}}};
    unsigned char pixel[4];
    size_t i;
    CHECK(surface);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 20, 20, 20, 255)));
    wall = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 220, 0, 0, 255)));
    obstacle = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 240, 0, 255)));
    object = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(wall && obstacle && object);
    scene.texture = object;
    tunnel.textures[0] = wall; tunnel.textures[1] = obstacle;
    for (i = 0; i < 3; ++i)
        segments[i] = (TvTunnelSegment){.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
            .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096, .obstacle_texture = 1};
    /* A framed opening reveals only the part behind its hole. */
    segments[1].obstacle = 1;
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occlusion_scene, &scene));
    CHECK(scene.calls == 3);
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 0 && pixel[1] == 240);
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){610, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 220 && pixel[1] == 0);
    /* Solid barriers hide contents, including segments beyond the barrier. */
    segments[1].obstacle = 2;
    scene.calls = 0;
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occlusion_scene, &scene));
    CHECK(scene.calls == 2);
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 220 && pixel[1] == 0);
    segments[1].obstacle = 3;
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occlusion_scene, &scene));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 0 && pixel[1] == 240);
    segments[1].obstacle = 2;
    for (i = 0; i < 4; ++i) scene.quad[i].z = .5;
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occlusion_scene, &scene));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 0 && pixel[1] == 240);
    /* Crossing geometry is split: near half visible, far half hidden. */
    scene.quad[1].z = scene.quad[2].z = 1.5;
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occlusion_scene, &scene));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){460, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 0 && pixel[1] == 240);
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){564, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 220 && pixel[1] == 0);
    camera = (TvFlightCamera){.z = 1.8, .yaw = 3.141592653589793};
    for (i = 0; i < 4; ++i) scene.quad[i].z = .5;
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occlusion_scene, &scene));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 220 && pixel[1] == 0);
    for (i = 0; i < 4; ++i) scene.quad[i].z = 1.5;
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occlusion_scene, &scene));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 0 && pixel[1] == 240);
    scene.quad[0].z = scene.quad[3].z = .5;
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occlusion_scene, &scene));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){460, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 0 && pixel[1] == 240);
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){564, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 220 && pixel[1] == 0);
    SDL_DestroyTexture(wall); SDL_DestroyTexture(obstacle); SDL_DestroyTexture(object);
    SDL_DestroySurface(surface);
    return 0;
}

typedef struct {
    TvModelScene *models;
    const TvTerrain *terrain;
    const TvObjects *objects;
    size_t index;
    TvFighter pose;
} ModelOcclusionScene;

static int draw_occluded_model(void *context, SDL_Renderer *renderer, const TvFlightCamera *slice)
{
    const ModelOcclusionScene *scene = context;
    return tv_model_scene_draw_flight_object(scene->models, renderer, scene->terrain,
                                             scene->objects, scene->index, slice, &scene->pose);
}

static int check_model_occlusion(SDL_Renderer *renderer, const TvTerrain *terrain,
                                 TvModelScene *models, const TvObjects *objects, size_t index)
{
    TvTunnelSegment segments[4];
    TvTunnelFlight tunnel = {.tunnel = {segments, 4}};
    TvFlightCamera camera = {.z = -.5};
    ModelOcclusionScene scene = {.models = models, .terrain = terrain, .objects = objects,
                                 .index = index, .pose = {.enabled = 1, .z = 2}};
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture;
    unsigned char *baseline = malloc(1024 * 768 * 4), *image = malloc(1024 * 768 * 4);
    size_t i, changed;
    CHECK(surface && baseline && image);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 37, 19, 53, 255)));
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(texture);
    tunnel.textures[0] = texture;
    for (i = 0; i < 4; ++i)
        segments[i] = (TvTunnelSegment){.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
            .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096};
    segments[1].obstacle = 2;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(tv_render_read_rgba(renderer, NULL, baseline, 1024 * 4));
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occluded_model, &scene));
    CHECK(tv_render_read_rgba(renderer, NULL, image, 1024 * 4));
    CHECK(memcmp(baseline, image, 1024 * 768 * 4) == 0);
    segments[1].obstacle = 3;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(tv_render_read_rgba(renderer, NULL, baseline, 1024 * 4));
    CHECK(tv_tunnel_draw_contents(&tunnel, renderer, &camera, draw_occluded_model, &scene));
    CHECK(tv_render_read_rgba(renderer, NULL, image, 1024 * 4));
    changed = 0;
    for (i = 0; i < 1024 * 768; ++i)
        if (memcmp(baseline + 4 * i, image + 4 * i, 4)) ++changed;
    CHECK(changed > 20);
    SDL_DestroyTexture(texture);
    SDL_DestroySurface(surface);
    free(baseline); free(image);
    return 0;
}

static int check_near_wall(SDL_Renderer *renderer)
{
    TvTunnelSegment segments[10];
    TvTunnelFlight tunnel = {.tunnel = {segments, 10}};
    TvFlightCamera camera = {.x = 0.96, .z = 5.5, .yaw = 1.5707963267948966};
    SDL_Surface *surface;
    SDL_Texture *texture;
    unsigned char pixel[4];
    size_t i;
    for (i = 0; i < 10; ++i)
        segments[i] = (TvTunnelSegment){.face_count = 4, .end_angle = 65536,
            .exit_end_angle = 65536, .start_rx = 4096, .start_ry = 4096,
            .end_rx = 4096, .end_ry = 4096};
    surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 200, 200, 200, 255)));
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    CHECK(texture != NULL);
    tunnel.textures[0] = texture;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 200 && pixel[1] == 200 && pixel[2] == 200);
    {
        const TvFlightCamera views[] = {
            {.x = 0.8, .z = 5.5, .yaw = 0.96, .roll = -0.5},
            {.x = -0.8, .z = 5.5, .yaw = -0.96, .roll = 0.5},
            {.y = 0.8, .z = 5.5, .pitch = 0.96},
            {.y = -0.8, .z = 5.5, .pitch = -0.96}
        };
        unsigned char *image = malloc(1024 * 768 * 4);
        size_t view;
        CHECK(image != NULL);
        for (view = 0; view < sizeof(views) / sizeof(views[0]); ++view) {
            size_t black = 0;
            CHECK(tv_tunnel_draw(&tunnel, renderer, &views[view]));
            CHECK(tv_render_read_rgba(renderer, NULL, image, 1024 * 4));
            for (i = 0; i < 1024 * 768; ++i)
                if (!image[4 * i] && !image[4 * i + 1] && !image[4 * i + 2]) ++black;
            CHECK(black < 1000);
        }
        free(image);
    }
    SDL_DestroyTexture(texture);
    return 0;
}

static int check_plate_depth(SDL_Renderer *renderer)
{
    const int types[] = {4, 5, 6, 7, 12, 13, 14, 15, 16, 17};
    TvTunnelSegment segment = {.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
        .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096, .obstacle_texture = 1};
    TvTunnelFlight tunnel = {.tunnel = {&segment, 1}};
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    unsigned char pixel[4];
    size_t i;
    CHECK(surface);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 20, 20, 20, 255)));
    tunnel.textures[0] = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 230, 15, 30, 255)));
    tunnel.textures[1] = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(tunnel.textures[0] && tunnel.textures[1]);
    for (i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        int type = types[i], axis = type == 6 || type == 7 || type == 14 || type == 15;
        int sign = type == 5 || type == 6 || type == 13 || type == 14 || type >= 16 ? -1 : 1;
        double edge = type < 8 ? .125 : 0;
        TvFlightCamera side = {.z = .0625};
        TvFlightCamera back = {.z = .5, .yaw = 3.141592653589793};
        segment.obstacle = type;
        if (axis) {
            side.x = sign * (edge - .25);
            side.yaw = sign * 1.5707963267948966;
            back.x = sign * .6;
        } else {
            side.y = sign * (edge - .25);
            side.pitch = sign * 1.5707963267948966;
            if (type == 17) side.x = .5;
            back.y = sign * .6;
        }
        CHECK(tv_tunnel_draw(&tunnel, renderer, &side));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
        CHECK(pixel[0] >= 170 && pixel[0] <= 175 && pixel[1] >= 10 && pixel[1] <= 12);
        CHECK(tv_tunnel_draw(&tunnel, renderer, &back));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
        CHECK(pixel[0] == 230 && pixel[1] == 15);
    }
    SDL_DestroyTexture(tunnel.textures[0]); SDL_DestroyTexture(tunnel.textures[1]);
    SDL_DestroySurface(surface);
    return 0;
}

static int check_jaw_closure(SDL_Renderer *renderer, const TvTunnelFlight *loaded)
{
    TvTunnelSegment segment = {.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
        .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096, .obstacle_texture = 1};
    TvTunnelFlight tunnel = {.tunnel = {&segment, 1}, .jaw = {loaded->jaw[0], loaded->jaw[1]}};
    TvFlightCamera camera = {.z = -1};
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    unsigned char pixels[320 * 320 * 4];
    int type, phase;
    size_t i;
    CHECK(surface);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0)));
    tunnel.textures[0] = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(tunnel.textures[0] && SDL_SetTextureBlendMode(tunnel.textures[0], SDL_BLENDMODE_BLEND));
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 230, 15, 30, 255)));
    tunnel.textures[1] = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(tunnel.textures[1]);
    for (type = 19; type <= 20; ++type) {
        size_t closed = 0, opened = 0;
        segment.obstacle = type;
        for (phase = 0; phase <= 1; ++phase) {
            size_t count = 0;
            int size = phase ? 128 : 320;
            tunnel.time = phase * 2 * TV_TUNNEL_GAME_SECOND;
            CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512 - size / 2, 384 - size / 2, size, size}, pixels, size * 4));
            for (i = 0; i < (size_t)size * size; ++i)
                if (pixels[4 * i] == 230 && pixels[4 * i + 1] == 15) ++count;
            if (phase) opened = count; else closed = count;
        }
        if (closed != 320 * 320 || opened != 0)
            fprintf(stderr, "Jaw %d mask: %zu closed, %zu open\n", type, closed, opened);
        CHECK(closed == 320 * 320 && opened == 0);
    }
    SDL_DestroyTexture(tunnel.textures[0]); SDL_DestroyTexture(tunnel.textures[1]);
    SDL_DestroySurface(surface);
    return 0;
}

static int check_iris_shape(SDL_Renderer *renderer, const TvTunnelFlight *loaded)
{
    TvTunnelSegment segment = {.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
        .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096,
        .obstacle = 30, .obstacle_texture = 1};
    TvTunnelFlight tunnel = {.tunnel = {&segment, 1}, .iris = {loaded->iris[0], loaded->iris[1]}};
    TvFlightCamera camera = {.z = -2};
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    unsigned char pixel[4];
    CHECK(surface != NULL);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0)));
    tunnel.textures[0] = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(tunnel.textures[0] != NULL);
    CHECK(SDL_SetTextureBlendMode(tunnel.textures[0], SDL_BLENDMODE_BLEND));
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 251, 2, 3, 255)));
    tunnel.textures[1] = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    CHECK(tunnel.textures[1] != NULL);
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){586, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 251);
    tunnel.time = 2 * TV_TUNNEL_GAME_SECOND;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){586, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] != 251);
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){586, 310, 1, 1}, pixel, 4));
    CHECK(pixel[0] >= 185);
    SDL_DestroyTexture(tunnel.textures[0]);
    SDL_DestroyTexture(tunnel.textures[1]);
    return 0;
}

static int check_arctic_plate(SDL_Renderer *renderer, const TvTunnelFlight *loaded)
{
    TvTunnelFlight tunnel = *loaded;
    const TvTunnelSegment *s = &tunnel.tunnel.segments[7];
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture;
    int view, approach;
    CHECK(surface && s->obstacle == 14);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 230, 15, 30, 255)));
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    CHECK(texture);
    tunnel.textures[s->obstacle_texture] = texture;
    for (view = 0; view < 3; ++view) {
        for (approach = -1; approach <= 1; ++approach) {
            unsigned char pixel[4];
            TvFlightCamera camera = {.x = s->x0 / 4096.0 + .12,
                .y = s->y0 / 4096.0 + (view - 1) * .15, .z = 7.0625 + approach * .15};
            camera.yaw = atan2(-.12, 7.0625 - camera.z);
            CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
            if (pixel[0] < 170 || pixel[0] > 175)
                fprintf(stderr, "Arctic plate view %d approach %d: %u,%u,%u\n",
                        view, approach, pixel[0], pixel[1], pixel[2]);
            CHECK(pixel[0] >= 170 && pixel[0] <= 175 && pixel[1] >= 10 && pixel[1] <= 12);
        }
    }
    SDL_DestroyTexture(texture);
    return 0;
}

static int check_iris_rim(SDL_Renderer *renderer, const TvTunnelFlight *loaded)
{
    const int indices[] = {13, 26};
    TvTunnelSegment segment;
    TvTunnelFlight tunnel = {.tunnel = {&segment, 1}, .iris = {loaded->iris[0], loaded->iris[1]}};
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    unsigned char *image = malloc(1024 * 768 * 4);
    size_t index, i;
    CHECK(surface && image);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0)));
    tunnel.textures[0] = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(tunnel.textures[0] && SDL_SetTextureBlendMode(tunnel.textures[0], SDL_BLENDMODE_BLEND));
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 251, 2, 3, 255)));
    tunnel.textures[1] = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    CHECK(tunnel.textures[1]);
    for (index = 0; index < sizeof(indices) / sizeof(indices[0]); ++index) {
        double extent = 0, back = 0, depth, scale;
        int view, phase, face, step;
        segment = loaded->tunnel.segments[indices[index]];
        CHECK(segment.obstacle == 30 && segment.face_count == 6);
        CHECK(segment.start_angle == 0 && segment.exit_start_angle == 0);
        segment.obstacle_texture = 1;
        for (face = 0; face < segment.face_count; ++face) segment.faces[face] = 0;
        for (i = 0; i < tunnel.iris[0].vertex_count; ++i) {
            extent = fmax(extent, fabs((double)tunnel.iris[0].vertices[i].x));
            back = fmax(back, fmax(tunnel.iris[0].vertices[i].z, tunnel.iris[1].vertices[i].z));
        }
        scale = segment.start_rx / (4096.0 * extent);
        depth = .01 + scale * back;
        for (view = -1; view <= 1; ++view) {
            TvFlightCamera camera = {.x = segment.x0 / 4096.0 + view * .06,
                .y = segment.y0 / 4096.0 - view * .04, .z = -.7};
            for (phase = 0; phase <= 8; ++phase) {
                tunnel.time = phase * .5 * TV_TUNNEL_GAME_SECOND;
                CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
                CHECK(tv_render_read_rgba(renderer, NULL, image, 1024 * 4));
                for (face = 0; face < 6; ++face) {
                    for (step = 0; step < 16; ++step) {
                        double t = (step + .5) / 16;
                        double a = face * 6.283185307179586 / 6;
                        double b = (face + 1) * 6.283185307179586 / 6;
                        double cx = (segment.x0 * (1 - depth) + segment.x1 * depth) / 4096.0;
                        double cy = (segment.y0 * (1 - depth) + segment.y1 * depth) / 4096.0;
                        double rx = (segment.start_rx * (1 - depth) + segment.end_rx * depth) / 4096.0;
                        double ry = (segment.start_ry * (1 - depth) + segment.end_ry * depth) / 4096.0;
                        double x = cx + .92 * rx * (cos(a) * (1 - t) + cos(b) * t);
                        double y = cy + .92 * ry * (sin(a) * (1 - t) + sin(b) * t);
                        int px = (int)(512 + 330 * (x - camera.x) / (depth - camera.z));
                        int py = (int)(384 - 330 * (y - camera.y) / (depth - camera.z));
                        size_t pixel;
                        CHECK(px >= 0 && px < 1024 && py >= 0 && py < 768);
                        pixel = ((size_t)py * 1024 + px) * 4;
                        CHECK(image[pixel] >= 185 && image[pixel + 1] <= 2 && image[pixel + 2] <= 3);
                    }
                }
            }
        }
    }
    free(image);
    SDL_DestroyTexture(tunnel.textures[0]); SDL_DestroyTexture(tunnel.textures[1]);
    return 0;
}

static int check_loaded_geometry(SDL_Renderer *renderer, const TvTunnelFlight *tunnel)
{
    CHECK(check_jaw_closure(renderer, tunnel) == 0);
    CHECK(check_iris_shape(renderer, tunnel) == 0);
    CHECK(check_iris_rim(renderer, tunnel) == 0);
    CHECK(check_arctic_plate(renderer, tunnel) == 0);
    return 0;
}

static int check_obstacle_rules(void)
{
    const struct { int type; double x, y, expected_x, expected_y; int hit; } cases[] = {
        {0,.75,.75,.75,.75,0}, {1,.75,.75,.75,.75,0}, {3,.75,.75,.75,.75,0},
        {4,0,.75,0,0,1}, {5,0,-.75,0,0,1}, {6,-.75,0,0,0,1}, {7,.75,0,0,0,1},
        {8,-.75,0,0,0,1}, {9,.75,0,0,0,1}, {10,0,-.75,0,0,1}, {11,0,.75,0,0,1},
        {12,0,.75,0,0,1}, {13,0,-.75,0,0,1}, {14,-.75,0,0,0,1}, {15,.75,0,0,0,1},
        {16,.75,.75,.75,.75,0}, {17,.75,.75,.75,.75,0},
        {18,.75,.75,.75,.125,1},
        {19,.75,.75,.75,.5,1}, {20,.75,.75,.5,.75,1},
        {21,0,.75,0,0,1}, {22,0,-.75,0,0,1}, {23,-.75,0,0,0,1}, {24,.75,0,0,0,1},
        {25,.75,.75,0,0,1},
        {26,0,.75,0,0,1}, {27,0,-.75,0,0,1}, {28,-.75,0,0,0,1}, {29,.75,0,0,0,1},
        {30,.75,0,.25,0,1}
    };
    TvTunnelSegment segment = {.start_rx = 4096, .start_ry = 4096};
    TvTunnelFlight tunnel = {.tunnel = {&segment, 1}, .time = TV_TUNNEL_GAME_SECOND};
    size_t i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        TvFlightCamera p = {.x = cases[i].x, .y = cases[i].y, .z = .0625};
        segment.obstacle = cases[i].type;
        CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0) == cases[i].hit);
        CHECK(fabs(p.x - cases[i].expected_x) < 1e-8);
        CHECK(fabs(p.y - cases[i].expected_y) < 1e-8);
        p = (TvFlightCamera){.x = cases[i].x, .y = cases[i].y, .z = 0};
        CHECK(!tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0));
        p.z = .125;
        CHECK(!tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0));
    }
    for (i = 4; i <= 7; ++i) {
        TvFlightCamera p = {.z = .0625};
        segment.obstacle = (int)i;
        if (i < 6) p.y = i == 4 ? .125 : -.125;
        else p.x = i == 6 ? -.125 : .125;
        CHECK(!tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0));
    }
    for (i = 8; i <= 11; ++i) {
        TvFlightCamera p = {.z = .0625};
        double expected = i == 8 || i == 10 ? 1 : -1;
        int phase;
        segment.obstacle = (int)i;
        for (phase = 0; phase <= 4; phase += 2) {
            tunnel.time = phase * TV_TUNNEL_GAME_SECOND;
            p.x = p.y = 0;
            CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0) == (phase != 2));
            if (i < 10) CHECK(p.x == (phase == 2 ? 0 : expected) && p.y == 0);
            else CHECK(p.y == (phase == 2 ? 0 : expected) && p.x == 0);
        }
    }
    {
        TvFlightCamera p = {.x = .75, .z = .0625};
        segment.obstacle = 18;
        tunnel.time = 0;
        CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0));
        CHECK(p.x == .125 && p.y == 0);
        segment.obstacle = 19;
        p = (TvFlightCamera){.y = .75, .z = .0625};
        CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0) && p.y == 0);
        tunnel.phase[0] = .25;
        p.y = .75;
        CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0) && p.y == .5);
        tunnel.phase[0] = .5;
        p.y = .75;
        CHECK(!tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0));
        tunnel.phase[0] = .75;
        p.y = .75;
        CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0) && p.y == .5);
        segment.obstacle = 25;
        tunnel.phase[0] = .5;
        CHECK(!tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0));
        tunnel.phase[0] = 0;
        CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, 0) && p.y == 0);
    }
    {
        TvFlightCamera p = {.z = .0625};
        segment.obstacle = 2;
        segment.health = 65536;
        for (i = 0; i < 3; ++i) {
            CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, 4096));
            CHECK(segment.obstacle == 2 && segment.health == 65536 - (int)(i + 1) * 16384);
        }
        CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, 4096));
        CHECK(segment.obstacle == 3 && segment.health == 0 && tunnel.impact_count == 1);
        CHECK(tunnel.impacts[0].destroyed && tunnel.impacts[0].size == 1);
        CHECK(!tv_tunnel_obstacle_hit(&tunnel, 0, &p, 4096));
        segment.obstacle = 2;
        segment.health = INT32_MAX;
        CHECK(tv_tunnel_obstacle_hit(&tunnel, 0, &p, INT32_MAX));
        CHECK(segment.obstacle == 3 && segment.health == 0);
    }
    return 0;
}

static int follow_tunnel(TvTunnelFlight *tunnel, TvFlightCamera *camera)
{
    TvFlightControls controls = {0};
    for (int step = 0; step < 10000; ++step) {
        double ahead = fmin(camera->z + .6, tunnel->tunnel.count - .001);
        size_t segment = (size_t)ahead;
        const TvTunnelSegment *s = &tunnel->tunnel.segments[segment];
        double t = ahead - segment;
        double x = (s->x0 * (1 - t) + s->x1 * t) / 4096.0;
        double y = (s->y0 * (1 - t) + s->y1 * t) / 4096.0;
        double yaw = atan2(x - camera->x, .6);
        double pitch = atan2(y - camera->y, hypot(x - camera->x, .6));
        double turn = fmax(-1, fmin(1, (yaw - camera->yaw) * 2));
        double pitch_input = fmax(-1, fmin(1, (pitch - camera->pitch) * 2));
        if (tv_tunnel_advance(tunnel, camera, &controls, .02, turn, pitch_input, .5)) return 1;
    }
    return 0;
}

static int inside_rendered_section(const TvTunnelSegment *s, double t, const TvFlightCamera *p)
{
    double vertices[8][2];
    int inside = 0, count = s->face_count - s->missing;
    for (int i = 0; i < s->face_count; ++i) {
        double a = (s->start_angle + i * (s->end_angle - (double)s->start_angle) / count) * 6.283185307179586 / 65536;
        double b = (s->exit_start_angle + i * (s->exit_end_angle - (double)s->exit_start_angle) / count) * 6.283185307179586 / 65536;
        vertices[i][0] = ((1 - t) * (s->x0 + (i < count ? s->start_rx * cos(a) : 0))
            + t * (s->x1 + (i < count ? s->end_rx * cos(b) : 0))) / 4096;
        vertices[i][1] = ((1 - t) * (s->y0 + (i < count ? s->start_ry * sin(a) : 0))
            + t * (s->y1 + (i < count ? s->end_ry * sin(b) : 0))) / 4096;
    }
    for (int i = 0, j = s->face_count - 1; i < s->face_count; j = i++) {
        double ax = vertices[j][0], ay = vertices[j][1], bx = vertices[i][0], by = vertices[i][1];
        double dx = bx - ax, dy = by - ay, size = dx * dx + dy * dy;
        if (size < 1e-20) continue;
        double u = fmax(0, fmin(1, ((p->x - ax) * dx + (p->y - ay) * dy) / size));
        if (hypot(p->x - ax - u * dx, p->y - ay - u * dy) < .03 - 1e-7) return 0;
        if ((ay > p->y) != (by > p->y) && p->x < ax + (p->y - ay) * dx / dy) inside = !inside;
    }
    return inside;
}

static int check_level_entrances(SDL_Renderer *renderer, const char *level, int smooth)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvObjects objects = {0};
    TvTunnelFlight tunnel = {0};
    int desert = !SDL_strcasecmp(level, "DESERT.LVL");
    CHECK(terrain && tv_terrain_load_level("TV/CDROM.POD", level, terrain));
    if (smooth) CHECK(tv_terrain_smooth(terrain));
    CHECK(tv_objects_load("TV/CDROM.POD", level, &objects));
    TvModelScene *models = tv_model_scene_create("TV/CDROM.POD", renderer, terrain, &objects);
    TvWeaponTarget *targets = calloc(objects.object_count, sizeof(*targets));
    CHECK(models && targets);
    for (size_t i = 0; i < objects.object_count; ++i) {
        const TvObject *object = &objects.objects[i];
        const TvObjectDefinition *def = &objects.definitions[object->definition];
        const TvModel *model = tv_model_scene_model(models, object->definition);
        CHECK(model);
        tv_weapon_target_bounds(&targets[i], model, def->logic);
        targets[i].x = tv_world_offset_to_map(object->x, def->offset_x);
        targets[i].z = tv_world_offset_to_map(object->z, def->offset_z);
        targets[i].y = tv_terrain_height(terrain, tv_world_to_map(object->x), tv_world_to_map(object->z))
            + def->offset_y / 1048576.0;
        targets[i].yaw = object->yaw * (6.283185307179586 / 65536.0);
    }
    CHECK(tv_tunnel_flight_load_level(&tunnel, "TV/CDROM.POD", level, 0, renderer, terrain));
    size_t count = tunnel.portals.count;
    tv_tunnel_flight_free(&tunnel);
    for (size_t i = 0; i < count; ++i) {
        CHECK(tv_tunnel_flight_load_level(&tunnel, "TV/CDROM.POD", level, i, renderer, terrain));
        TvTransitionVector origin, right, up, forward;
        tv_transition_frame(terrain, tunnel.portals.portals[i].entrance, 1, &origin, &right, &up, &forward);
        TvPlayerOpening opening;
        CHECK(tv_transition_opening(&tunnel, terrain, &opening));
        for (size_t section = 0; section < tunnel.tunnel.count; ++section) {
            const TvTunnelSegment *s = &tunnel.tunnel.segments[section];
            for (int slice = 0; slice < 3; ++slice)
            for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) {
                double t = .01 + slice * .49;
                TvFlightCamera p = {.x = (s->x0 * (1 - t) + s->x1 * t) / 4096.0 + x * .5,
                    .y = (s->y0 * (1 - t) + s->y1 * t) / 4096.0 + y * .5, .z = section + t};
                tv_tunnel_constrain_position(&tunnel, &p);
                if (!inside_rendered_section(s, t, &p)) {
                    fprintf(stderr, "%s portal %zu section %zu: constrained point %.6f %.6f lies outside rendered walls\n",
                            level, i, section, p.x, p.y);
                    CHECK(0);
                }
                TvFlightCamera eye = tv_flight_chase_camera(&p);
                tv_tunnel_constrain_camera(&tunnel, &eye);
                CHECK(eye.z >= 0 && eye.z < tunnel.tunnel.count && eye.near_clip <= .01);
                size_t eye_section = (size_t)floor(eye.z);
                CHECK(inside_rendered_section(&tunnel.tunnel.segments[eye_section], eye.z - eye_section, &eye));
            }
        }
        if (desert && i == 0) {
            TvFlightCamera from = {.x = origin.x, .y = origin.y + .25, .z = origin.z + .8};
            TvFlightCamera to = {.x = origin.x, .y = origin.y + .0625, .z = origin.z + .3};
            TvFlightCamera portal = {.x = origin.x, .y = origin.y, .z = origin.z};
            int checked = 0;
            for (size_t j = 0; j < objects.object_count; ++j) {
                TvTargetContact contact;
                if (objects.definitions[objects.objects[j].definition].logic != 0
                    || !tv_weapon_target_contact(&targets[j], &portal, &portal, 1, 1e-6, &contact)) continue;
                CHECK(tv_weapon_target_contact(&targets[j], &from, &to, 1, TV_PLAYER_COLLISION_RADIUS, &contact));
                CHECK(!tv_player_object_contact(&targets[j], &opening, &from, &to, TV_PLAYER_COLLISION_RADIUS, &contact));
                ++checked;
            }
            CHECK(checked > 0);
        }
        static const double trials[][3] = {
            {.25, 1.0 / 120, -.1}, {.5, .02, 0}, {3.0345, 1.0 / 30, .1}, {TV_FLIGHT_START_SPEED, 1.0 / 60, 0},
            {.5, 1.0 / 60, 0}, {3.0345, 1.0 / 30, 0}
        };
        for (size_t trial = 0; trial < SDL_arraysize(trials); ++trial) {
            double speed = trials[trial][0], dt = trials[trial][1], offset = trials[trial][2];
            TvFlightCamera camera = {.x = origin.x - forward.x * 2 + right.x * offset,
                .y = origin.y - forward.y * 2 + right.y * offset,
                .z = origin.z - forward.z * 2 + right.z * offset,
                .yaw = atan2(forward.x, forward.z), .pitch = atan2(forward.y, hypot(forward.x, forward.z))};
            if (trial >= 4) {
                if (!desert || i != 0) continue;
                camera = (TvFlightCamera){.x = origin.x, .y = origin.y + .25, .z = origin.z + .8,
                    .yaw = 3.141592653589793, .pitch = atan2(-.30, .8)};
            }
            TvPlayerHealth health = {.shields = 65535};
            TvFlightControls controls = {0};
            TvTestPilot pilot = {0};
            TvWaypoint waypoint = {.type = 1};
            SDL_strlcpy(waypoint.destination, tunnel.portals.portals[i].level, sizeof(waypoint.destination));
            TvMission mission = {.waypoints = &waypoint, .waypoint_count = 1};
            TvRoute route = {0};
            tunnel.active = 0;
            for (int step = 0; step < 2000 && !tunnel.active; ++step) {
                TvFlightCamera previous = camera;
                TvPilotInput input = {0};
                if (trial == 3) {
                    CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, targets, NULL, NULL,
                        terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, speed, dt, &input));
                    speed = tv_flight_adjust_speed(speed, input.throttle, dt);
                }
                tv_flight_controlled_advance_world(&camera, &controls, dt, input.turn, input.pitch, speed);
                if (tv_transition_enter(&tunnel, terrain, &previous, &camera)) break;
                double clearance = tv_transition_clearance(&tunnel, terrain, &camera, TV_PLAYER_COLLISION_RADIUS);
                if (tv_player_collide_world(terrain, 0, clearance, &opening, &objects, targets,
                                            &previous, &camera, &health, speed)) {
                    fprintf(stderr, "%s portal %zu trial %zu collision at %.6f %.6f %.6f, clearance %.3f\n",
                            level, i, trial, previous.x, previous.y, previous.z, clearance);
                    CHECK(0);
                }
            }
            CHECK(tunnel.active && health.shields == 65535);
            TvFlightCamera eye = tv_flight_chase_camera(&camera);
            tv_tunnel_constrain_camera(&tunnel, &eye);
            CHECK(eye.z >= 0 && inside_rendered_section(&tunnel.tunnel.segments[0], eye.z, &eye));
        }
        tv_tunnel_flight_free(&tunnel);
    }
    printf("%s (%s terrain): verified %zu tunnel entrances, including test-pilot approaches\n",
           level, smooth ? "rounded" : "original", count);
    free(targets);
    tv_model_scene_free(models);
    tv_objects_free(&objects);
    tv_terrain_free(terrain);
    free(terrain);
    return 0;
}

static int check_level_portals(SDL_Renderer *renderer)
{
    static const char *cave_levels[] = {
        "CANYON3.LVL", "MCORE.LVL", "DESERT.LVL", "LAVA3.LVL", "ALIEN3.LVL", "MINE.LVL",
        "MINE3.LVL", "ASTROID.LVL", "ARTIC6.LVL", "ALIEN6.LVL", "MINE6.LVL", "ASTROID6.LVL"
    };
    TvTunnelFlight tunnel = {0};
    TvFlightCamera camera = {0}, previous = {0};
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    size_t i;
    CHECK(terrain && tv_terrain_load_level("TV/CDROM.POD", "ALIEN.LVL", terrain));
    CHECK(tv_tunnel_flight_load_level(&tunnel, "TV/CDROM.POD", "ALIEN.LVL", 0, renderer, terrain));
    CHECK(!tunnel.portals.count && !tunnel.tunnel.count);
    CHECK(tv_transition_clearance(&tunnel, terrain, &camera, TV_FLIGHT_SURFACE_CLEARANCE) == TV_FLIGHT_SURFACE_CLEARANCE);
    CHECK(!tv_transition_enter(&tunnel, terrain, &previous, &camera));
    CHECK(tv_tunnel_draw_mouth(&tunnel, renderer, terrain, &camera));
    tv_tunnel_flight_free(&tunnel);
    tv_terrain_free(terrain);
    CHECK(tv_terrain_load_level("TV/CDROM.POD", "ARTIC6.LVL", terrain));
    for (i = 0; i < 4; ++i) {
        CHECK(tv_tunnel_flight_load_level(&tunnel, "TV/CDROM.POD", "ARTIC6.LVL", i, renderer, terrain));
        CHECK(tunnel.portal_index == i && tunnel.portals.count == 4 && tunnel.tunnel.count);
        camera.x = tv_world_to_map(tunnel.portals.portals[i].entrance[0]);
        camera.z = tv_world_to_map(tunnel.portals.portals[i].entrance[2]);
        camera.y = tv_terrain_height(terrain, camera.x, camera.z) + 2;
        camera.pitch = -1.5707963267948966;
        CHECK(tv_tunnel_draw_mouth(&tunnel, renderer, terrain, &camera));
        if (tunnel.portals.portals[i].cave_flag) {
            TvTransitionVector origin, right, up, forward;
            tv_transition_frame(terrain, tunnel.portals.portals[i].entrance, 1,
                                &origin, &right, &up, &forward);
            previous = (TvFlightCamera){.x = origin.x - forward.x * .1,
                .y = origin.y - forward.y * .1, .z = origin.z - forward.z * .1};
            camera = (TvFlightCamera){.x = origin.x + forward.x * .1,
                .y = origin.y + forward.y * .1, .z = origin.z + forward.z * .1,
                .yaw = atan2(forward.x, forward.z),
                .pitch = atan2(forward.y, hypot(forward.x, forward.z))};
            CHECK(tv_transition_enter(&tunnel, terrain, &previous, &camera));
            CHECK(follow_tunnel(&tunnel, &camera));
            CHECK(tv_transition_exit(&tunnel, terrain, &camera) == TV_SPACE_CAVE);
            CHECK(camera.y > tv_terrain_height(terrain, camera.x, camera.z));
            CHECK(camera.y < tv_cave_ceiling(terrain, camera.x, camera.z));
            previous = camera;
            CHECK(tv_cave_constrain(terrain, &previous, &camera) == TV_CAVE_NO_CONTACT);
        } else {
            TvTransitionVector origin, right, up, forward;
            tv_transition_frame(terrain, tunnel.portals.portals[i].entrance, 1,
                                &origin, &right, &up, &forward);
            previous = (TvFlightCamera){.x = origin.x - forward.x * .1,
                .y = origin.y - forward.y * .1, .z = origin.z - forward.z * .1};
            camera = (TvFlightCamera){.x = origin.x + forward.x * .1,
                .y = origin.y + forward.y * .1, .z = origin.z + forward.z * .1,
                .yaw = atan2(forward.x, forward.z),
                .pitch = atan2(forward.y, hypot(forward.x, forward.z))};
            CHECK(tv_transition_enter(&tunnel, terrain, &previous, &camera));
            CHECK(follow_tunnel(&tunnel, &camera));
            CHECK(tv_transition_exit(&tunnel, terrain, &camera) == TV_SPACE_SURFACE);
            CHECK(camera.y >= tv_terrain_height(terrain, camera.x, camera.z) + TV_FLIGHT_SURFACE_CLEARANCE);
        }
        tv_tunnel_flight_free(&tunnel);
    }
    CHECK(!tv_tunnel_flight_load_level(&tunnel, "TV/CDROM.POD", "ARTIC6.LVL", 4, renderer, terrain));
    CHECK(!tunnel.portals.portals && !tunnel.tunnel.segments);
    tv_terrain_free(terrain);
    for (size_t level = 0; level < sizeof(cave_levels) / sizeof(cave_levels[0]); ++level) {
        size_t count;
        CHECK(tv_terrain_load_level("TV/CDROM.POD", cave_levels[level], terrain));
        CHECK(tv_tunnel_flight_load_level(&tunnel, "TV/CDROM.POD", cave_levels[level], 0, renderer, terrain));
        count = tunnel.portals.count;
        tv_tunnel_flight_free(&tunnel);
        for (i = 0; i < count; ++i) {
            CHECK(tv_tunnel_flight_load_level(&tunnel, "TV/CDROM.POD", cave_levels[level], i, renderer, terrain));
            if (tunnel.portals.portals[i].cave_flag) {
                const TvTunnelSegment *last = &tunnel.tunnel.segments[tunnel.tunnel.count - 1];
                camera = (TvFlightCamera){.x = last->x1 / 4096.0, .y = last->y1 / 4096.0,
                                          .z = (double)tunnel.tunnel.count};
                CHECK(tv_transition_exit(&tunnel, terrain, &camera) == TV_SPACE_CAVE);
                if (camera.y <= tv_terrain_height(terrain, camera.x, camera.z)
                    || camera.y >= tv_cave_ceiling(terrain, camera.x, camera.z)) {
                    fprintf(stderr, "%s portal %zu exits outside cave space: %.3f %.3f %.3f\n",
                            cave_levels[level], i, camera.x, camera.y, camera.z);
                    return 1;
                }
            }
            tv_tunnel_flight_free(&tunnel);
        }
        tv_terrain_free(terrain);
    }
    free(terrain);
    return 0;
}

static int shot_collision(void *context, const TvFlightCamera *previous,
                           TvFlightCamera *position, int32_t damage)
{
    return tv_tunnel_projectile_hit(context, previous, position, damage);
}

static int check_obstacle_combat(void)
{
    TvTunnelSegment segments[3];
    TvTunnelFlight tunnel = {.tunnel = {segments, 3}};
    TvObjectDefinition definition = {0};
    TvObject object = {.strength = 20000};
    TvObjects objects = {.objects = &object, .object_count = 1,
                          .definitions = &definition, .definition_count = 1};
    TvWeaponTarget target = {.y = .5, .z = 1.2, .half_x = .02, .half_y = .02, .half_z = .02};
    TvPlayerWeapon weapon = {0};
    TvPlayerHealth health = {.shields = 65535};
    TvFlightCamera player = {.y = .5, .z = 1.2};
    TvFighterShot enemy;
    size_t i;
    for (i = 0; i < 3; ++i)
        segments[i] = (TvTunnelSegment){.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
            .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096};
    segments[1].obstacle = 12;
    weapon.shots[0] = (TvPlayerShot){.y = .5, .z = .9, .vz = 3, .active = 1};
    CHECK(!tv_weapon_step_collide(&weapon, &objects, NULL, NULL, &target, NULL, .1,
                                   shot_collision, &tunnel));
    CHECK(!weapon.shots[0].active && object.strength == 20000);
    target.z = .95;
    weapon.shots[0] = (TvPlayerShot){.y = .5, .z = .9, .vz = 3, .active = 1};
    CHECK(tv_weapon_step_collide(&weapon, &objects, NULL, NULL, &target, NULL, .1,
                                  shot_collision, &tunnel) == 1);
    CHECK(object.strength == 20000 - 4096);
    enemy = (TvFighterShot){.y = .5, .z = .9, .vz = 3, .damage = 4096, .active = 1};
    CHECK(!tv_fighter_shot_step_collide(&enemy, NULL, &player, &health, .1,
                                        shot_collision, &tunnel));
    CHECK(!enemy.active && health.shields == 65535);
    player.z = .95;
    enemy = (TvFighterShot){.y = .5, .z = .9, .vz = 3, .damage = 4096, .active = 1};
    CHECK(tv_fighter_shot_step_collide(&enemy, NULL, &player, &health, .1,
                                       shot_collision, &tunnel));
    CHECK(health.shields == 65535 - 4096);
    segments[1].obstacle = 2; segments[1].health = 32768;
    objects.object_count = 0;
    weapon.shots[0] = (TvPlayerShot){.z = .9, .vz = 3, .active = 1, .ion = 1};
    CHECK(!tv_weapon_step_collide(&weapon, &objects, NULL, NULL, NULL, NULL, .1,
                                   shot_collision, &tunnel));
    CHECK(segments[1].obstacle == 3 && !weapon.shots[0].active);
    return 0;
}

static int check_obstacle_paths(void)
{
    TvTunnelSegment segments[3];
    TvTunnelFlight tunnel = {.tunnel = {segments, 3}};
    TvFlightControls controls = {0};
    TvFlightCamera start = {.y = .75, .z = .9}, end = {.y = .75, .z = 1.3};
    size_t i;
    for (i = 0; i < 3; ++i)
        segments[i] = (TvTunnelSegment){.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
            .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096};
    segments[1].obstacle = 12;
    CHECK(tv_tunnel_projectile_hit(&tunnel, &start, &end, 4096));
    CHECK(end.z > 1 && end.z < 1.125 && tunnel.impact_count == 1);
    start.z = 1.3; end = (TvFlightCamera){.y = .75, .z = .9};
    CHECK(tv_tunnel_projectile_hit(&tunnel, &start, &end, 4096));
    CHECK(end.z > 1 && end.z < 1.125);
    start = (TvFlightCamera){.x = .1, .y = .1, .z = .9};
    for (i = 16; i <= 17; ++i) {
        segments[1].obstacle = (int)i;
        end = (TvFlightCamera){.x = .1, .y = .1, .z = 1.3};
        CHECK(!tv_tunnel_projectile_hit(&tunnel, &start, &end, 4096));
    }
    segments[1].obstacle = 2; segments[1].health = 100;
    end = (TvFlightCamera){.z = .9};
    CHECK(!tv_tunnel_advance(&tunnel, &end, &controls, .1, 0, 0, 3));
    CHECK(tunnel.contact && segments[1].obstacle == 3 && segments[1].health == 0);
    {
        TvPlayerHealth health = {.shields = 65535};
        CHECK(tv_tunnel_player_damage(&tunnel, &health));
        CHECK(health.shields == 65535 - 0x800 && health.grace == 1);
        CHECK(!tv_tunnel_player_damage(&tunnel, &health));
        health.grace = 0; health.invulnerable = 1;
        CHECK(tv_tunnel_player_damage(&tunnel, &health));
        CHECK(health.shields == 65535 - 0x800);
        health.grace = 0; health.invulnerable = 0; health.shields = 1;
        CHECK(tv_tunnel_player_damage(&tunnel, &health) && health.shields == 0);
        health = (TvPlayerHealth){.shields = 65535, .difficulty = TV_DIFFICULTY_EASY};
        CHECK(tv_tunnel_player_damage(&tunnel, &health) && health.shields == 64510);
    }
    segments[1].obstacle = 12;
    end = (TvFlightCamera){.y = .5, .z = 1.2};
    CHECK(!tv_tunnel_advance(&tunnel, &end, &controls, .1, 0, 0, -3));
    CHECK(tunnel.contact && fabs(end.y) < 1e-8);
    end = (TvFlightCamera){.z = 1.01, .pitch = .5};
    CHECK(!tv_tunnel_advance(&tunnel, &end, &controls, .01, 0, 0, 1));
    CHECK(tunnel.contact && end.y == 0);
    segments[1].obstacle = 25;
    tunnel.time = TV_TUNNEL_GAME_SECOND - .01;
    end = (TvFlightCamera){.z = .5};
    CHECK(!tv_tunnel_advance(&tunnel, &end, &controls, .02, 0, 0, 0));
    CHECK(tunnel.electric_sounds == 1);
    CHECK(!tv_tunnel_advance(&tunnel, &end, &controls, .02, 0, 0, 0));
    CHECK(tunnel.electric_sounds == 1);
    return 0;
}

static int check_obstacle_rendering(SDL_Renderer *renderer, const TvTunnelFlight *loaded)
{
    TvTunnelSegment segment = {.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
        .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096,
        .obstacle_texture = 1, .rotation = 8192};
    TvTunnelFlight tunnel = *loaded;
    TvFlightCamera camera = {.z = -2};
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    unsigned char image[192 * 192 * 4], on[4], off[4];
    SDL_Texture *empty, *solid;
    int type;
    CHECK(surface != NULL);
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0)));
    empty = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(empty && SDL_SetTextureBlendMode(empty, SDL_BLENDMODE_BLEND));
    CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 251, 2, 3, 255)));
    solid = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    CHECK(solid != NULL);
    tunnel.tunnel = (TvTunnel){&segment, 1};
    memset(tunnel.phase, 0, sizeof(tunnel.phase));
    tunnel.textures[0] = empty;
    tunnel.textures[1] = solid;
    tunnel.time = TV_TUNNEL_GAME_SECOND;
    for (type = 0; type <= 30; ++type) {
        size_t i, colored = 0;
        segment.obstacle = type;
        CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){416, 288, 192, 192}, image, 192 * 4));
        for (i = 0; i < 192 * 192; ++i)
            if (image[i * 4] == 251 && image[i * 4 + 1] == 2 && image[i * 4 + 2] == 3) ++colored;
        if (type >= 1 && type <= 24 && type != 3) CHECK(colored > 10);
        if (type == 3) CHECK(colored == 0);
    }
    segment.obstacle = 25;
    tunnel.time = 0;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){550,384,1,1}, on, 4));
    tunnel.time = .5 * TV_TUNNEL_GAME_SECOND;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){550,384,1,1}, off, 4));
    CHECK(memcmp(on, off, 3) != 0);
    SDL_DestroyTexture(empty);
    SDL_DestroyTexture(solid);
    return 0;
}

static int check_electric_transparency(SDL_Renderer *renderer, const TvTunnelFlight *tunnel)
{
    TvPod pod = {0};
    unsigned char source[4096], image[4096 * 4];
    SDL_FRect destination = {0, 0, 64, 64};
    CHECK(tv_pod_read("TV/STARTUP.POD", &pod));
    for (int frame = 0; frame < 4; ++frame) {
        char name[33];
        snprintf(name, sizeof(name), "ART\\ELECTRI%d.RAW", 3 - frame);
        const TvPodEntry *entry = tv_pod_find(&pod, name);
        CHECK(entry && entry->size == sizeof(source));
        CHECK(tv_pod_read_entry("TV/STARTUP.POD", entry, source, sizeof(source)));
        CHECK(SDL_SetRenderDrawColor(renderer, 251, 2, 253, 255) && SDL_RenderClear(renderer));
        CHECK(SDL_RenderTexture(renderer, tunnel->electric[frame], NULL, &destination));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){0, 0, 64, 64}, image, 64 * 4));
        for (size_t i = 0; i < sizeof(source); ++i) {
            const unsigned char *color = source[i] ? tunnel->palette + source[i] * 3
                                                   : (const unsigned char[]){251, 2, 253};
            CHECK(memcmp(image + i * 4, color, 3) == 0);
        }
    }
    tv_pod_free(&pod);
    return 0;
}

static int check_light_atlas(SDL_Renderer *renderer)
{
    TvTunnelSegment segment = {.face_count = 4, .light_face = 1,
        .start_angle = 8192, .end_angle = 73728, .exit_start_angle = 8192, .exit_end_angle = 73728,
        .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096, .faces = {0, 1, 0, 0}};
    TvTunnelFlight tunnel = {.tunnel = {&segment, 1}};
    TvFlightCamera camera = {.z = .5, .yaw = -1.5707963267948966};
    unsigned char image[224 * 224 * 4];
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface && SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 0, 0, 0, 0)));
    tunnel.textures[0] = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(tunnel.textures[0] && SDL_SetTextureBlendMode(tunnel.textures[0], SDL_BLENDMODE_BLEND));
    SDL_DestroySurface(surface);
    for (int side = 256; side <= 1024; side *= 4) {
        surface = SDL_CreateSurface(side, side, SDL_PIXELFORMAT_RGBA32);
        CHECK(surface);
        CHECK(SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 251, 2, 3, 255)));
        CHECK(SDL_FillSurfaceRect(surface, &(SDL_Rect){0, 0, side / 2, side / 2},
                                  SDL_MapSurfaceRGBA(surface, 0, 240, 0, 255)));
        CHECK(SDL_FillSurfaceRect(surface, &(SDL_Rect){side / 2, 0, side / 2, side / 2},
                                  SDL_MapSurfaceRGBA(surface, 240, 240, 0, 255)));
        tunnel.textures[1] = SDL_CreateTextureFromSurface(renderer, surface);
        SDL_DestroySurface(surface);
        CHECK(tunnel.textures[1]);
        for (int lamp = 0; lamp <= 1; ++lamp) {
            size_t green = 0, unused = 0;
            segment.light_face = lamp ? 1 : -1;
            CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){400, 272, 224, 224}, image, 224 * 4));
            for (size_t i = 0; i < 224 * 224; ++i) {
                if (image[i * 4] == 0 && image[i * 4 + 1] == 240) ++green;
                if (image[i * 4] == 251 || image[i * 4] == 240) ++unused;
            }
            CHECK(green > 1000);
            CHECK(lamp ? unused == 0 : unused > 1000);
        }
        /* Authentic GAME.EXE tunnel lighting: light_mode=1 switches from the
           top-left lit quarter (green) to the top-right dark quarter (yellow,
           shaded by ambient) on the OFF phase, and low ambient darkens walls. */
        if (side == 256) {
            size_t lit_green = 0, off_yellow = 0;
            unsigned long dark_sum = 0, bright_sum = 0;
            segment.light_face = 1;
            segment.light_mode = 1;
            segment.light_intensity = 65535;
            segment.ambient = 16384;
            tunnel.time = 0.0; /* ON phase */
            CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){400, 272, 224, 224}, image, 224 * 4));
            for (size_t i = 0; i < 224 * 224; ++i)
                if (image[i * 4 + 1] > 150 && image[i * 4] < 40) ++lit_green;
            CHECK(lit_green > 1000);

            tunnel.time = TV_TUNNEL_GAME_SECOND * 1.1; /* OFF phase */
            CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){400, 272, 224, 224}, image, 224 * 4));
            for (size_t i = 0; i < 224 * 224; ++i)
                if (image[i * 4] > 40 && image[i * 4 + 1] > 40 && image[i * 4 + 2] < 20) ++off_yellow;
            CHECK(off_yellow > 1000);

            /* Dark vs bright ambient check with no lamp. */
            segment.light_face = -1;
            segment.light_mode = 0;
            segment.light_intensity = 40959;
            segment.ambient = 8192;
            CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){400, 272, 224, 224}, image, 224 * 4));
            for (size_t i = 0; i < 224 * 224; ++i) dark_sum += image[i * 4] + image[i * 4 + 1];

            segment.ambient = 65535;
            CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){400, 272, 224, 224}, image, 224 * 4));
            for (size_t i = 0; i < 224 * 224; ++i) bright_sum += image[i * 4] + image[i * 4 + 1];
            CHECK(bright_sum > dark_sum * 2);

            /* Reset synthetic segment for next iteration. */
            segment.light_mode = 0;
            segment.light_intensity = 0;
            segment.ambient = 0;
            tunnel.time = 0.0;
        }
        SDL_DestroyTexture(tunnel.textures[1]);
    }
    SDL_DestroyTexture(tunnel.textures[0]);
    return 0;
}

static int check_shipped_tunnels(void)
{
    TvPod pod = {0};
    size_t i, tunnels = 0;
    uint32_t types = 0;
    CHECK(tv_pod_read("TV/CDROM.POD", &pod));
    for (i = 0; i < pod.entry_count; ++i) {
        const char *name = pod.entries[i].name;
        size_t length = strlen(name), j;
        TextFile level = {0};
        char line[128];
        TvTunnel tunnel = {0};
        if (strncmp(name, "LEVELS\\", 7) || length < 11 || strcmp(name + length - 4, ".LVL")) continue;
        CHECK(tv_read_text("TV/CDROM.POD", &pod, name, &level));
        for (j = 0; j < 3; ++j) CHECK(tv_next_line(&level, line, sizeof(line)));
        free(level.data);
        length = strlen(line);
        if (length < 4 || SDL_strcasecmp(line + length - 4, ".TNL")) continue;
        CHECK(tv_tunnel_load("TV/CDROM.POD", name + 7, &tunnel));
        ++tunnels;
        for (j = 0; j < tunnel.count; ++j) {
            CHECK(tunnel.segments[j].obstacle >= 0 && tunnel.segments[j].obstacle <= 30);
            types |= UINT32_C(1) << tunnel.segments[j].obstacle;
        }
        tv_tunnel_free(&tunnel);
    }
    CHECK(tunnels == 65 && types == UINT32_C(0x43fbfffd));
    printf("Verified %zu shipped tunnel descriptors; obstacle mask 0x%08x\n", tunnels, types);
    tv_pod_free(&pod);
    return 0;
}

static int real_data(SDL_Renderer *renderer)
{
    TvTunnelFlight tunnel = {0};
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvMission mission = {0};
    TvObjects objects = {0};
    TvRoute route = {0};
    TvFlightCamera camera = {0};
    TvFlightControls controls = {0};
    unsigned char *pixels;
    size_t i, colored = 0, steps = 0;
    CHECK(terrain != NULL && tv_terrain_load("TV/CDROM.POD", terrain));
    CHECK(check_shipped_tunnels() == 0);
    CHECK(tv_tunnel_flight_load(&tunnel, "TV/CDROM.POD", renderer, terrain));
    CHECK(check_electric_transparency(renderer, &tunnel) == 0);
    {
        TvObjectDefinition defs[] = {{.model = "POWERANT.BIN"}, {.model = "POWERSHE.BIN"},
                                      {.model = "POWERZAP.BIN"}};
        TvObject placed[] = {{.strength = 1}, {.definition = 1, .strength = 1},
                             {.definition = 2, .strength = 1}};
        TvObjects pickups = {.definitions = defs, .definition_count = 3,
                              .objects = placed, .object_count = 3};
        TvModelScene *models = tv_model_scene_create("TV/STARTUP.POD", renderer, terrain, &pickups);
        CHECK(models);
        for (i = 0; i < 3; ++i)
            CHECK(check_model_occlusion(renderer, terrain, models, &pickups, i) == 0);
        tv_model_scene_free(models);
    }
    memset(tunnel.phase, 0, sizeof(tunnel.phase));
    CHECK(tunnel.tunnel.count == 32 && tunnel.texture_count == 8);
    CHECK(tunnel.jaw[0].vertex_count == 28 && tunnel.jaw[1].vertex_count == 28);
    CHECK(tunnel.iris[0].vertex_count == 120 && tunnel.iris[1].vertex_count == 120);
    CHECK(tunnel.jaw[0].faces[0].textured && !tunnel.jaw[0].faces[0].texture[0]);
    CHECK(check_loaded_geometry(renderer, &tunnel) == 0);
    CHECK(check_obstacle_rendering(renderer, &tunnel) == 0);
    {
        const TvTunnelSegment *s = &tunnel.tunnel.segments[4];
        TvFlightCamera view = {.x = s->x0 / 4096.0, .y = s->y0 / 4096.0, .z = 3.2};
        unsigned char before[96 * 96 * 4], after[96 * 96 * 4];
        SDL_Rect area = {464, 336, 96, 96};
        TvFlightCamera tooth = {.x = view.x, .y = view.y + s->start_ry / 4096.0 * 0.9, .z = 4.01};
        TvFlightCamera side = tooth;
        size_t changed = 0;
        CHECK(s->obstacle == 19);
        tunnel.time = 0;
        CHECK(tv_tunnel_draw(&tunnel, renderer, &view));
        CHECK(tv_render_read_rgba(renderer, &area, before, 96 * 4));
        tunnel.time = TV_TUNNEL_GAME_SECOND;
        CHECK(tv_tunnel_draw(&tunnel, renderer, &view));
        CHECK(tv_render_read_rgba(renderer, &area, after, 96 * 4));
        for (i = 0; i < 96 * 96; ++i)
            if (memcmp(before + 4 * i, after + 4 * i, 4)) ++changed;
        CHECK(changed > 200);
        side.x += s->start_rx / 4096.0 * 0.5;
        CHECK(!tv_tunnel_advance(&tunnel, &tooth, &controls, 0, 0, 0, 0));
        CHECK(!tv_tunnel_advance(&tunnel, &side, &controls, 0, 0, 0, 0));
        CHECK(fabs(tooth.y - view.y - s->start_ry / 8192.0) < 1e-8);
        CHECK(fabs(side.y - tooth.y) < 1e-8);
        tunnel.time = 0;
    }
    {
        TvFlightCamera pickups[] = {
            {.x = 2476246.0 / 1048576, .y = 921536.0 / 1048576, .z = 31323274.0 / 1048576},
            {.x = 2488229.0 / 1048576, .y = 814248.0 / 1048576, .z = 14383297.0 / 1048576}
        };
        size_t n;
        for (n = 0; n < 2; ++n) {
            TvFlightCamera constrained = pickups[n];
            tv_tunnel_constrain_position(&tunnel, &constrained);
            CHECK(fabs(constrained.x - pickups[n].x) < 0.162);
            CHECK(fabs(constrained.y - pickups[n].y) < 0.162);
        }
    }
    CHECK(check_mouth_sprite(&tunnel, terrain, renderer) == 0);
    CHECK(check_mouth_opening(&tunnel, terrain, renderer) == 0);
    {
        const TvTunnelSegment *s = &tunnel.tunnel.segments[13];
        TvFlightCamera view = {.x = s->x0 / 4096.0, .y = s->y0 / 4096.0, .z = 12.5};
        unsigned char before[96 * 96 * 4], after[96 * 96 * 4];
        SDL_Rect area = {464, 336, 96, 96};
        size_t changed = 0;
        CHECK(s->obstacle == 30);
        tunnel.time = 0;
        CHECK(tv_tunnel_draw(&tunnel, renderer, &view));
        CHECK(tv_render_read_rgba(renderer, &area, before, 96 * 4));
        tunnel.time = 2 * TV_TUNNEL_GAME_SECOND;
        CHECK(tv_tunnel_draw(&tunnel, renderer, &view));
        CHECK(tv_render_read_rgba(renderer, &area, after, 96 * 4));
        for (i = 0; i < 96 * 96; ++i)
            if (memcmp(before + 4 * i, after + 4 * i, 4)) ++changed;
        CHECK(changed > 200);
        {
            double rx = s->start_rx / 4096.0, ry = s->start_ry / 4096.0;
            TvFlightCamera axis = {.x = view.x + rx * 0.45, .y = view.y, .z = 13.01};
            TvFlightCamera diagonal = axis, closed = axis;
            diagonal.y += ry * 0.45;
            CHECK(!tv_tunnel_advance(&tunnel, &axis, &controls, 0, 0, 0, 0));
            CHECK(fabs(axis.x - view.x - rx * 0.45) < 1e-8);
            CHECK(!tv_tunnel_advance(&tunnel, &diagonal, &controls, 0, 0, 0, 0));
            CHECK(diagonal.x < axis.x - 0.01 * rx && diagonal.y < view.y + ry * 0.44);
            tunnel.time = 0;
            CHECK(!tv_tunnel_advance(&tunnel, &closed, &controls, 0, 0, 0, 0));
            CHECK(hypot(closed.x - view.x, closed.y - view.y) < rx * 0.02);
        }
        tunnel.time = 0;
    }
    {
        TvObjects enemies = {0};
        TvFighter fighter;
        TvFlightCamera player;
        TvPlayerWeapon weapon = {0};
        TvWeaponTarget *targets;
        TvModelScene *scene;
        size_t n;
        CHECK(tv_objects_load("TV/CDROM.POD", tunnel.portals.portals[0].level, &enemies));
        CHECK(enemies.object_count == 7);
        tv_fighter_init_tunnel(&fighter, &enemies.objects[0],
                               &enemies.definitions[enemies.objects[0].definition], &tunnel.tunnel);
        {
            double cx, cy;
            CHECK(tv_tunnel_center_at(&tunnel.tunnel, fighter.z, &cx, &cy, NULL, NULL));
            CHECK(fighter.enabled && fabs(fighter.x - cx) < 1e-10 && fabs(fighter.y - cy) < 1e-10);
        }
        player = (TvFlightCamera){.x = fighter.x, .y = fighter.y, .z = fighter.z - 1};
        scene = tv_model_scene_create("TV/CDROM.POD", renderer, terrain, &enemies);
        CHECK(scene != NULL);
        CHECK(check_model_occlusion(renderer, terrain, scene, &enemies, 0) == 0);
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(tv_model_scene_draw_flight_object(scene, renderer, terrain, &enemies, 0, &player, &fighter));
        {
            unsigned char image[128 * 128 * 4];
            size_t visible = 0;
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){448, 320, 128, 128}, image, 128 * 4));
            for (n = 0; n < 128 * 128; ++n)
                if (image[n * 4] || image[n * 4 + 1] || image[n * 4 + 2]) ++visible;
            CHECK(visible > 5);
        }
        {
            double old_z = fighter.z, cx, cy;
            for (n = 0; n < 60; ++n)
                tv_fighter_step_tunnel(&fighter, &enemies.definitions[enemies.objects[0].definition],
                                       &tunnel.tunnel, &player, 1.0 / 60);
            CHECK(fighter.z < old_z);
            CHECK(tv_tunnel_center_at(&tunnel.tunnel, fighter.z, &cx, &cy, NULL, NULL));
            CHECK(fabs(fighter.x - cx) < 1e-10 && fabs(fighter.y - cy) < 1e-10);
            CHECK(tv_tunnel_contains(&tunnel, fighter.x, fighter.y, fighter.z));
        }
        targets = calloc(enemies.object_count, sizeof(*targets));
        CHECK(targets != NULL);
        targets[0] = (TvWeaponTarget){.x = fighter.x, .y = fighter.y, .z = fighter.z,
                                      .half_x = .1, .half_y = .1, .half_z = .1};
        for (n = 1; n < enemies.object_count; ++n) targets[n].z = 200;
        weapon.shots[0] = (TvPlayerShot){.x = fighter.x, .y = fighter.y, .z = fighter.z - 0.2,
                                         .vz = 2, .active = 1};
        {
            TvFighter poses[7] = {0};
            poses[0] = fighter;
            CHECK(tv_weapon_step(&weapon, &enemies, poses, NULL, targets, NULL, 0.1) == 1);
            CHECK(!poses[0].enabled);
        }
        CHECK(enemies.objects[0].strength == 0 && weapon.impact_count == 1);
        tv_model_scene_free(scene);
        free(targets);
        tv_objects_free(&enemies);
    }
    CHECK(tv_mission_load("TV/CDROM.POD", "ARTIC.LVL", &mission));
    CHECK(tv_objects_load("TV/CDROM.POD", "ARTIC.LVL", &objects));
    CHECK(tv_route_init(&route, &mission));
    CHECK(route.waypoint == 1);
    objects.objects[mission.waypoints[1].target_ids[0]].destroyed = 1;
    tv_route_step(&route, &mission, &objects, &camera, 1.0 / 60);
    CHECK(route.waypoint == 2);
    objects.objects[mission.waypoints[2].target_ids[0]].destroyed = 1;
    tv_route_step(&route, &mission, &objects, &camera, 1.0 / 60);
    CHECK(route.waypoint == 3 && mission.waypoints[3].type == 1);
    camera.x = tv_world_to_map(tunnel.portals.portals[0].entrance[0]);
    camera.z = tv_world_to_map(tunnel.portals.portals[0].entrance[2]);
    camera.y = tv_terrain_height(terrain, camera.x, camera.z) + 0.6;
    camera.pitch = -1.5707963267948966;
    CHECK(SDL_SetRenderDrawColor(renderer, 64, 64, 64, 255));
    CHECK(SDL_RenderClear(renderer));
    CHECK(tv_tunnel_draw_mouth(&tunnel, renderer, terrain, &camera));
    pixels = malloc(1024 * 768 * 4);
    CHECK(pixels != NULL);
    CHECK(tv_render_read_rgba(renderer, NULL, pixels, 1024 * 4));
    for (i = 0; i < 1024 * 768; ++i)
        if (pixels[4 * i] != 0 && pixels[4 * i] != 64) ++colored;
    CHECK(colored > 1000);
    free(pixels);
    colored = 0;
    CHECK(tv_transition_clearance(&tunnel, terrain, &camera, TV_FLIGHT_SURFACE_CLEARANCE) < 0);
    TvFlightCamera entrance = camera;
    for (int cave = 0; cave < 2; ++cave) {
        TvObjects empty = {0};
        TvPlayerHealth health = {.shields = 65535};
        camera = entrance;
        controls = (TvFlightControls){0};
        tunnel.active = 0;
        for (i = 0; i < 200 && !tunnel.active; ++i) {
            TvFlightCamera previous = camera;
            tv_flight_controlled_advance_world(&camera, &controls, .02, 0, 0, .5);
            if (!tv_transition_enter(&tunnel, terrain, &previous, &camera)) {
                double clearance = tv_transition_clearance(&tunnel, terrain, &camera,
                    cave ? TV_CAVE_CLEARANCE : TV_PLAYER_COLLISION_RADIUS);
                CHECK(!tv_player_collide_world(terrain, cave, clearance, NULL, &empty, NULL,
                                                &previous, &camera, &health, .5));
            }
        }
        CHECK(tunnel.active && i < 200 && health.shields == 65535);
    }
    CHECK(tunnel.active && i < 200);
    CHECK(tunnel.active && camera.z > 0 && camera.z < 1);
    tv_route_enter_tunnel(&route, &mission, &objects, tunnel.portals.portals[0].level);
    CHECK(route.waypoint == 4 && mission.waypoints[4].type == 4);
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    pixels = malloc(1024 * 768 * 4);
    CHECK(pixels != NULL);
    CHECK(tv_render_read_rgba(renderer, NULL, pixels, 1024 * 4));
    for (i = 0; i < 1024 * 768; ++i)
        if (pixels[4 * i] || pixels[4 * i + 1] || pixels[4 * i + 2]) ++colored;
    CHECK(colored > 10000);
    {
        unsigned char *lit = malloc(1024 * 768 * 4);
        CHECK(lit && !camera.light);
        terrain->light = (TvOutdoorLight){.sky = {1, .8, .9}, .ground = {.6, .5, .4},
                                          .sunlight = .35, .enabled = 1};
        CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
        CHECK(tv_render_read_rgba(renderer, NULL, lit, 1024 * 4));
        CHECK(!memcmp(pixels, lit, 1024 * 768 * 4));
        free(lit);
    }
    free(pixels);
    while (tunnel.active && steps++ < 10000) {
        double ahead = fmin(camera.z + 0.6, tunnel.tunnel.count - 0.001);
        size_t segment = (size_t)ahead;
        const TvTunnelSegment *s = &tunnel.tunnel.segments[segment];
        double t = ahead - segment;
        double x = (s->x0 * (1 - t) + s->x1 * t) / 4096.0;
        double y = (s->y0 * (1 - t) + s->y1 * t) / 4096.0;
        double yaw = atan2(x - camera.x, 0.6);
        double pitch = atan2(y - camera.y, hypot(x - camera.x, 0.6));
        double turn = fmax(-1, fmin(1, (yaw - camera.yaw) * 2));
        double pitch_input = fmax(-1, fmin(1, (pitch - camera.pitch) * 2));
        if (tv_tunnel_advance(&tunnel, &camera, &controls, 0.02, turn, pitch_input, 0.5)) {
            CHECK(tv_transition_exit(&tunnel, terrain, &camera) == TV_SPACE_SURFACE);
            tv_route_exit_tunnel(&route, &mission);
        }
    }
    CHECK(!tunnel.active && steps < 10000 && route.waypoint == 5);
    CHECK(mission.waypoints[5].target_ids[0] == 7);
    CHECK(camera.y >= tv_terrain_height(terrain, camera.x, camera.z) + 0.4 - 1e-9);
    tv_route_free(&route);
    tv_objects_free(&objects);
    tv_mission_free(&mission);
    tv_tunnel_flight_free(&tunnel);
    tv_terrain_free(terrain);
    free(terrain);
    return 0;
}

static int check_test_pilot(void)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvObjectDefinition definition = {0};
    TvObject object = {.strength = 1};
    TvObjects objects = {.objects = &object, .object_count = 1,
                          .definitions = &definition, .definition_count = 1};
    int32_t target_id = 0;
    TvWaypoint waypoint = {.type = 0, .target_count = 1, .target_ids = &target_id};
    TvMission mission = {.waypoints = &waypoint, .waypoint_count = 1};
    TvRoute route = {0};
    TvWeaponTarget target = {.x = 254.1, .y = 1, .z = 0};
    TvTunnelSegment segment = {.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
        .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096};
    TvTunnelPortal portal = {0};
    TvTunnelFlight tunnel = {.tunnel = {&segment, 1}, .portals = {&portal, 1}};
    TvFlightCamera camera = {.x = 1, .y = 1, .yaw = -1.5707963267948966};
    TvTestPilot pilot = {0};
    TvFlightControls controls = {0};
    TvPilotInput input;
    CHECK(terrain != NULL);
    CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, &target, NULL, NULL,
                             terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
    CHECK(input.fire && fabs(input.turn) < 1e-9);
    camera.yaw = 0;
    CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, &target, NULL, NULL,
                             terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
    CHECK(!input.fire && input.turn < 0);
    target.x = .9;
    target.half_x = target.half_y = target.half_z = .5;
    target.body_half_x = target.body_half_y = target.body_half_z = .5;
    CHECK(!tv_test_pilot_step(&pilot, &mission, &route, &objects, &target, NULL, NULL,
                              terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
    target.half_x = target.half_y = target.half_z = 0;
    target.body_half_x = target.body_half_y = target.body_half_z = 0;
    tunnel.active = 1;
    camera = (TvFlightCamera){.z = .2};
    CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, &target, NULL, NULL,
                             terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
    CHECK(input.fire && input.throttle > 0 && fabs(input.turn) < 1e-9);
    {
        TvFighter fighter = {.enabled = 1, .x = .2, .z = .7};
        target = (TvWeaponTarget){.x = .2, .z = .7};
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, &target, &fighter, NULL,
                                 terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
        CHECK(input.fire && fabs(input.turn) < 1e-9);
    }
    {
        TvTunnelPortal portals[] = {{.cave_flag = 1}, {.level = "BAD.LVL"}, {.level = "OK.LVL"}};
        TvWaypoint points[] = {{.type = 3}, {.type = 1, .destination = "BAD.LVL"}};
        tunnel.active = 0;
        tunnel.portals.portals = portals;
        tunnel.portals.count = 3;
        mission.waypoints = points;
        mission.waypoint_count = 2;
        camera = (TvFlightCamera){.x = 1, .y = 1};
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, &target, NULL, NULL,
                                 terrain, &tunnel, TV_SPACE_CAVE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
        CHECK(pilot.portal_index == 2 && input.turn < 0 && !input.fire);
    }
    tunnel.portals.portals = &portal;
    tunnel.portals.count = 1;
    {
        TvObject scene_objects[3] = {{.strength = 4096}, {.strength = 4096}, {.strength = 4096}};
        TvObjects scene = {.objects = scene_objects, .object_count = 3,
                           .definitions = &definition, .definition_count = 1};
        TvWeaponTarget targets[3] = {
            {.y = 1, .z = 8, .half_x = .2, .half_y = .2, .half_z = .2},
            {.y = 1, .z = 2, .half_x = .2, .half_y = .2, .half_z = .2},
            {.x = 2, .y = 1, .z = 1, .half_x = .2, .half_y = .2, .half_z = .2}};
        TvFighter fighters[3] = {{0}, {0}, {.enabled = 1, .x = 2, .y = 1, .z = 1}};
        TvTank tanks[3] = {0};
        tanks[1].pose = (TvFighter){.enabled = 1, .y = 1, .z = 2};
        TvPlayerWeapon weapon = {0};
        waypoint.type = 0;
        mission.waypoints = &waypoint;
        mission.waypoint_count = 1;
        camera = (TvFlightCamera){.y = 1};
        pilot = (TvTestPilot){0};
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &scene, targets, fighters, tanks,
                                 terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
        CHECK(pilot.target == 0 && input.fire && fabs(input.turn) < 1e-9);
        CHECK(tv_weapon_fire(&weapon, &camera, TV_FLIGHT_START_SPEED, input.fire, 1, .02));
        for (int i = 0; i < 60 && scene_objects[1].strength > 0; ++i)
            tv_weapon_step(&weapon, &scene, fighters, tanks, targets, terrain, 1.0 / 60);
        CHECK(scene_objects[1].strength <= 0 && scene_objects[0].strength > 0);
        pilot = (TvTestPilot){0};
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &scene, targets, fighters, tanks,
                                 terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
        CHECK(pilot.target == 0 && !input.fire && fabs(input.turn) < 1e-9);
        targets[0].z = 2;
        targets[1].x = .2;
        scene_objects[1].strength = 4096;
        tanks[1].pose.enabled = 1;
        pilot = (TvTestPilot){0};
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &scene, targets, fighters, tanks,
                                 terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
        CHECK(pilot.target == 0 && input.fire && pilot.attack_retreat);
        scene_objects[0].strength = 2048;
        pilot.no_progress = 119;
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &scene, targets, fighters, tanks,
                                 terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
        CHECK(pilot.no_progress == 0 && pilot.target_strength == 2048);
        camera.z = 253.7;
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &scene, targets, fighters, tanks,
                                 terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, .02, &input));
        CHECK(!pilot.attack_retreat);
    }
    free(terrain);
    return 0;
}

static int check_pilot_avoidance(void)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvObjectDefinition definition = {0};
    TvObject object = {.strength = 1};
    TvObjects objects = {.objects = &object, .object_count = 1,
        .definitions = &definition, .definition_count = 1};
    TvWeaponTarget target = {.y = 1, .z = 2.5, .half_x = .5, .half_y = .8, .half_z = .5};
    TvWaypoint waypoint = {.type = 2, .z = 8 * 1048576};
    TvMission mission = {.waypoints = &waypoint, .waypoint_count = 1};
    TvRoute route = {0};
    TvTunnelFlight tunnel = {0};
    CHECK(terrain != NULL);
    for (int trial = 0; trial < 5; ++trial) {
        int ridge = trial == 1, cave = trial == 3;
        TvWorldSpace space = cave ? TV_SPACE_CAVE : TV_SPACE_SURFACE;
        TvFlightCamera camera = {.y = 1};
        TvFlightControls controls = {0};
        TvTestPilot pilot = {0};
        double speed = TV_FLIGHT_START_SPEED;
        objects.object_count = ridge ? 0 : 1;
        memset(terrain->heights, cave ? 128 : 0, sizeof(terrain->heights));
        target = (TvWeaponTarget){.y = 1, .z = 2.5, .half_x = .5, .half_y = .8, .half_z = .5};
        if (ridge) {
            for (int z = 2; z <= 3; ++z)
                for (int x = 0; x < 256; ++x) terrain->heights[z * 256 + x] = 64;
        }
        if (trial == 2) { camera.x = 255.9; target.yaw = .6; target.pitch = .2; target.center_y = .2; }
        if (cave) { camera.y = target.y = 8; target.half_y = 3.5; }
        if (trial == 4) target.half_z = 0;
        target.body_half_x = target.half_x; target.body_half_y = target.half_y; target.body_half_z = target.half_z;
        for (int frame = 0; frame < 3600 && camera.z < 6; ++frame) {
            TvPilotInput input;
            CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, &target, NULL, NULL,
                terrain, &tunnel, space, &camera, &controls, speed, 1.0 / 60, &input));
            speed = tv_flight_adjust_speed(speed, input.throttle, 1.0 / 60);
            TvFlightCamera previous = camera;
            tv_flight_controlled_advance_world(&camera, &controls, 1.0 / 60, input.turn, input.pitch, speed);
            if (cave) {
                TvFlightCamera constrained = camera;
                CHECK(tv_cave_constrain(terrain, &previous, &constrained) == TV_CAVE_NO_CONTACT);
            } else CHECK(camera.y >= tv_terrain_height(terrain, camera.x, camera.z) + TV_FLIGHT_SURFACE_CLEARANCE - 1e-8);
            double dx = remainder(camera.x, 256), dy = camera.y - target.y, dz = camera.z - 2.5;
            double forward = dx * sin(target.yaw) + dz * cos(target.yaw);
            CHECK(ridge || fabs(dx * cos(target.yaw) - dz * sin(target.yaw)) > target.half_x
                || fabs(dy * cos(target.pitch) - forward * sin(target.pitch) - target.center_y) > target.half_y
                || fabs(dy * sin(target.pitch) + forward * cos(target.pitch)) > target.half_z);
            if (trial == 4 && previous.z < 2.5 && camera.z >= 2.5) {
                double t = (2.5 - previous.z) / (camera.z - previous.z);
                double x = remainder(previous.x + t * remainder(camera.x - previous.x, 256), 256);
                double y = previous.y + t * (camera.y - previous.y);
                CHECK(fabs(x) > .5 || fabs(y - 1) > .8);
            }
        }
        CHECK(camera.z >= 6 && camera.z < 8 && route.waypoint == 0);
    }
    memset(terrain->heights, 0, sizeof(terrain->heights));
    {
        enum { DISTANT_OBJECTS = 256 };
        TvObject *many_objects = calloc(DISTANT_OBJECTS + 1, sizeof(*many_objects));
        TvWeaponTarget *many_targets = calloc(DISTANT_OBJECTS + 1, sizeof(*many_targets));
        CHECK(many_objects && many_targets);
        for (int i = 0; i <= DISTANT_OBJECTS; ++i) {
            many_objects[i].strength = 1;
            many_targets[i] = (TvWeaponTarget){.x = 100, .y = 1, .z = 100,
                .body_half_x = .5, .body_half_y = .8, .body_half_z = .5};
        }
        many_targets[DISTANT_OBJECTS] = (TvWeaponTarget){.x = 248.9, .y = 1, .z = 2.5,
            .center_x = 7, .body_half_x = .5, .body_half_y = .8, .body_half_z = .5};
        TvObjects many = {.objects = many_objects, .object_count = DISTANT_OBJECTS + 1,
                          .definitions = &definition, .definition_count = 1};
        TvObjects nearby = {.objects = &many_objects[DISTANT_OBJECTS], .object_count = 1,
                            .definitions = &definition, .definition_count = 1};
        TvObjects empty = {.definitions = &definition, .definition_count = 1};
        TvFlightCamera camera = {.x = 255.9, .y = 1, .z = 1};
        TvFlightControls controls = {0};
        TvTestPilot pilots[3] = {0};
        TvPilotInput inputs[3];
        CHECK(tv_test_pilot_step(&pilots[0], &mission, &route, &many, many_targets, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &inputs[0]));
        CHECK(tv_test_pilot_step(&pilots[1], &mission, &route, &nearby, &many_targets[DISTANT_OBJECTS], NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &inputs[1]));
        CHECK(tv_test_pilot_step(&pilots[2], &mission, &route, &empty, NULL, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &inputs[2]));
        CHECK(inputs[0].turn == inputs[1].turn && inputs[0].pitch == inputs[1].pitch
              && inputs[0].throttle == inputs[1].throttle && inputs[0].fire == inputs[1].fire);
        CHECK(inputs[1].turn != inputs[2].turn || inputs[1].pitch != inputs[2].pitch
              || inputs[1].throttle != inputs[2].throttle);
        free(many_targets);
        free(many_objects);
    }
    {
        TvObjectDefinition definitions[2] = {{.logic = 7}, {.logic = 1}};
        TvObject obstacles[2] = {{.strength = 1}, {.strength = 1, .definition = 1}};
        TvObjects scene = {.objects = obstacles, .object_count = 1,
                           .definitions = definitions, .definition_count = 2};
        TvWeaponTarget targets[2] = {
            {.y = 1, .z = .2, .body_half_x = .5, .body_half_y = .5, .body_half_z = .5},
            {.y = 1, .z = .2, .body_half_x = .5, .body_half_y = .5, .body_half_z = .5}};
        TvFighter fighters[2] = {{.enabled = 1, .y = 1, .z = .2}, {0}};
        TvFlightCamera camera = {.y = 1};
        TvFlightControls controls = {0};
        TvTestPilot pilot = {0};
        TvPilotInput input;
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &scene, targets, fighters, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &input));
        scene.object_count = 2;
        pilot = (TvTestPilot){0};
        CHECK(!tv_test_pilot_step(&pilot, &mission, &route, &scene, targets, fighters, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &input));
        scene.object_count = 1;
        fighters[0].enabled = 0;
        pilot = (TvTestPilot){0};
        CHECK(!tv_test_pilot_step(&pilot, &mission, &route, &scene, targets, fighters, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &input));
        fighters[0].enabled = 1;
        fighters[0].z = targets[0].z = 1.5;
        waypoint.type = 3;
        pilot = (TvTestPilot){0};
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &scene, targets, fighters, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &input));
        CHECK(input.throttle < 0 && pilot.avoiding);
        waypoint.type = 2;
    }
    {
        TvFlightCamera camera = {.y = 1};
        TvFlightControls controls = {0};
        TvTestPilot pilot = {0};
        TvPilotInput input;
        TvObjects empty = {.definitions = &definition, .definition_count = 1};
        TvWeaponTarget far_obstacle = {.y = 1, .z = 5,
            .body_half_x = .5, .body_half_y = .5, .body_half_z = .5};
        waypoint.z = 30 * 1048576;
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &empty, NULL, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &input));
        CHECK(input.afterburner);
        pilot = (TvTestPilot){0};
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, &far_obstacle, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &input));
        CHECK(!input.afterburner);
        camera.yaw = .5;
        pilot = (TvTestPilot){0};
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &empty, NULL, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &input));
        CHECK(!input.afterburner);
        waypoint.z = 8 * 1048576;
    }
    objects.object_count = 0;
    TvTunnelSegment segments[8];
    for (size_t i = 0; i < SDL_arraysize(segments); ++i)
        segments[i] = (TvTunnelSegment){.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
            .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096};
    tunnel.tunnel = (TvTunnel){segments, SDL_arraysize(segments)};
    tunnel.active = 1;
    {
        TvFlightCamera camera = {.z = 1.99};
        TvFlightControls controls = {0};
        TvTestPilot pilot = {0};
        TvPilotInput input;
        TvPlayerWeapon weapon = {0};
        double speed = TV_FLIGHT_START_SPEED;
        segments[2].obstacle = 2;
        segments[2].health = 65536;
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, NULL, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, speed, 1.0 / 60, &input));
        CHECK(input.throttle < 0 && pilot.tunnel_path_warning);
        for (int frame = 0; frame < 900 && camera.z < 3; ++frame) {
            if (frame)
                CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, NULL, NULL, NULL,
                    terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, speed, 1.0 / 60, &input));
            speed = tv_flight_adjust_speed(speed, input.throttle, 1.0 / 60);
            tv_tunnel_advance(&tunnel, &camera, &controls, 1.0 / 60, input.turn, input.pitch, speed);
            tv_weapon_fire(&weapon, &camera, speed, input.fire, 1, 1.0 / 60);
            tv_weapon_step_collide(&weapon, &objects, NULL, NULL, NULL, NULL, 1.0 / 60, shot_collision, &tunnel);
            tunnel.impact_count = 0;
        }
        CHECK(camera.z >= 3 && segments[2].obstacle == 3);
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, NULL, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, speed, 1.0 / 60, &input));
        CHECK(!pilot.tunnel_path_warning);
        pilot.best_distance = 0;
        pilot.no_progress = 120;
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, NULL, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &input));
        CHECK(pilot.no_progress == 0);
        tunnel.time = 0;
        segments[2].obstacle = 0;
    }
    {
        TvFlightCamera camera = {.z = .2};
        TvFlightControls controls = {0};
        TvTestPilot pilot = {0};
        TvPilotInput input;
        TvWeaponTarget overlap = {.z = .2, .body_half_x = .5, .body_half_y = .5, .body_half_z = .5};
        objects.object_count = 1;
        CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, &overlap, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, TV_FLIGHT_START_SPEED, 1.0 / 60, &input));
        CHECK(input.fire);
        objects.object_count = 0;
    }
    segments[2].health = 65536;
    for (int obstacle = 2; obstacle <= 30; ++obstacle) {
        segments[2].obstacle = obstacle;
        for (int phase = 0; phase < 4; ++phase) {
            tunnel.phase[2] = phase / 4.0;
            TvFlightCamera p = {.x = .2, .y = .2, .z = 2.05}, probe = p;
            int hit = tv_tunnel_obstacle_hit(&tunnel, 2, &probe, 0);
            CHECK(tv_tunnel_path_clear(&tunnel, &p, &p, 0, 0) == !hit);
            tunnel.time = 1.2;
            probe = p;
            hit = tv_tunnel_obstacle_hit(&tunnel, 2, &probe, 0);
            tunnel.time = 0;
            CHECK(tv_tunnel_path_clear(&tunnel, &p, &p, 1.2, 0) == !hit);
            CHECK(segments[2].health == 65536 && segments[2].obstacle == obstacle && !tunnel.impact_count);
        }
    }
    static const int obstacles[] = {2, 12, 14, 8, 18, 19, 25, 30};
    for (size_t trial = 0; trial < SDL_arraysize(obstacles); ++trial) {
        TvFlightCamera camera = {.x = -.2, .y = .2, .z = .2};
        TvFlightControls controls = {0};
        TvTestPilot pilot = {0};
        TvPlayerWeapon weapon = {0};
        double speed = TV_FLIGHT_START_SPEED;
        segments[2].obstacle = obstacles[trial];
        tunnel.time = 0;
        tunnel.impact_count = 0;
        tunnel.phase[2] = .25;
        segments[2].health = 65536;
        int exited = 0;
        for (int frame = 0; frame < 3600 && !exited; ++frame) {
            TvPilotInput input;
            CHECK(tv_test_pilot_step(&pilot, &mission, &route, &objects, NULL, NULL, NULL,
                terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, speed, 1.0 / 60, &input));
            speed = tv_flight_adjust_speed(speed, input.throttle, 1.0 / 60);
            if (obstacles[trial] == 2) {
                tv_weapon_fire(&weapon, &camera, speed, input.fire, 1, 1.0 / 60);
                tv_weapon_step_collide(&weapon, &objects, NULL, NULL, NULL, NULL, 1.0 / 60,
                                       shot_collision, &tunnel);
                tunnel.impact_count = 0;
            }
            exited = tv_tunnel_advance(&tunnel, &camera, &controls, 1.0 / 60, input.turn, input.pitch, speed);
            CHECK(!tunnel.contact);
        }
        CHECK(exited && segments[2].obstacle == (obstacles[trial] == 2 ? 3 : obstacles[trial])
              && !tunnel.impact_count);
    }
    free(terrain);
    return 0;
}

static int check_pilot_real_tunnel(SDL_Renderer *renderer, const char *level)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvTunnelFlight tunnel = {0};
    TvObjects objects = {0};
    TvMission mission = {0};
    TvRoute route = {0};
    TvTestPilot pilot = {0};
    TvFlightControls controls = {0};
    TvPlayerWeapon weapon = {0};
    CHECK(terrain && tv_terrain_load_level("TV/CDROM.POD", level, terrain));
    CHECK(tv_tunnel_flight_load_level(&tunnel, "TV/CDROM.POD", level, 0, renderer, terrain));
    CHECK(tunnel.tunnel.count > 0);
    const TvTunnelSegment *first = &tunnel.tunnel.segments[0];
    TvFlightCamera camera = {.x = (first->x0 * .8 + first->x1 * .2) / 4096.0,
        .y = (first->y0 * .8 + first->y1 * .2) / 4096.0, .z = .2};
    double speed = TV_FLIGHT_START_SPEED;
    tunnel.active = 1;
    int exited = 0;
    for (int frame = 0; frame < 18000 && !exited; ++frame) {
        TvPilotInput input;
        int advanced = tv_test_pilot_step(&pilot, &mission, &route, &objects, NULL, NULL, NULL,
            terrain, &tunnel, TV_SPACE_SURFACE, &camera, &controls, speed, 1.0 / 60, &input);
        if (!advanced) {
            for (size_t i = (size_t)camera.z; i < tunnel.tunnel.count && i <= (size_t)camera.z + 2; ++i) {
                const TvTunnelSegment *s = &tunnel.tunnel.segments[i];
                fprintf(stderr, "%s segment %zu obstacle %d phase %.3f time %.3f, "
                    "center %d %d -> %d %d, radii %d %d -> %d %d, heading %.3f %.3f speed %.3f\n",
                    level, i, s->obstacle, tunnel.phase[i], tunnel.time, s->x0, s->y0, s->x1, s->y1,
                    s->start_rx, s->start_ry, s->end_rx, s->end_ry, camera.yaw, camera.pitch, speed);
            }
        }
        CHECK(advanced);
        speed = tv_flight_adjust_speed(speed, input.throttle, 1.0 / 60);
        tv_weapon_fire(&weapon, &camera, speed, input.fire, 1, 1.0 / 60);
        tv_weapon_step_collide(&weapon, &objects, NULL, NULL, NULL, NULL, 1.0 / 60,
                               shot_collision, &tunnel);
        tunnel.impact_count = 0;
        exited = tv_tunnel_advance(&tunnel, &camera, &controls, 1.0 / 60, input.turn, input.pitch, speed);
        if (tunnel.contact)
            fprintf(stderr, "%s pilot contact at %.3f %.3f %.3f\n", level, camera.x, camera.y, camera.z);
        CHECK(!tunnel.contact);
    }
    CHECK(exited);
    tv_tunnel_flight_free(&tunnel);
    tv_terrain_free(terrain);
    free(terrain);
    return 0;
}

int main(int argc, char **argv)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvTunnelPortal portal = {.entrance = {0, 0, 0}, .exit = {10485760, 0, 10485760}};
    TvTunnelSegment segment = {.face_count = 4, .end_angle = 65536, .exit_end_angle = 65536,
                               .start_rx = 4096, .start_ry = 4096, .end_rx = 4096, .end_ry = 4096};
    TvTunnelFlight tunnel = {.portals = {&portal, 1}, .tunnel = {&segment, 1}};
    TvFlightCamera camera = {.x = 0, .y = 0.03, .z = 0, .pitch = -1.5707963267948966};
    TvFlightCamera previous;
    TvFlightControls controls = {0};
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    SDL_Window *window = NULL;
    int vulkan = argc > 1 && !strcmp(argv[1], "--vulkan-occlusion");
    CHECK(terrain != NULL);
    CHECK(check_test_pilot() == 0);
    CHECK(check_pilot_avoidance() == 0);
    CHECK(check_obstacle_rules() == 0);
    CHECK(check_obstacle_combat() == 0);
    CHECK(check_obstacle_paths() == 0);
    CHECK(tv_transition_clearance(&tunnel, terrain, &camera, TV_FLIGHT_SURFACE_CLEARANCE) < 0);
    previous = camera;
    camera.pitch = 1;
    camera.y = -0.05;
    CHECK(!tv_transition_enter(&tunnel, terrain, &previous, &camera));
    camera.pitch = -1.5707963267948966;
    camera.x = 2;
    CHECK(tv_transition_clearance(&tunnel, terrain, &camera, TV_FLIGHT_SURFACE_CLEARANCE) == 0.4);
    previous.x = 2;
    CHECK(!tv_transition_enter(&tunnel, terrain, &previous, &camera));
    previous.x = camera.x = 0.85;
    camera.y = 0.02;
    CHECK(!tv_transition_enter(&tunnel, terrain, &previous, &camera));
    previous.y = 1;
    camera.y = -1;
    CHECK(tv_transition_enter(&tunnel, terrain, &previous, &camera));
    CHECK(tunnel.active && camera.yaw == 0 && camera.pitch == 0);
    camera.x = 2;
    CHECK(!tv_tunnel_advance(&tunnel, &camera, &controls, 0.1, 0, 0, 1));
    CHECK(camera.x < 1 && camera.x > 0);
    camera.x = camera.y = 0;
    camera.z = 0.99;
    CHECK(tv_tunnel_advance(&tunnel, &camera, &controls, 0.1, 0, 0, 1));
    CHECK(tv_transition_exit(&tunnel, terrain, &camera) == TV_SPACE_SURFACE);
    CHECK(!tunnel.active && fabs(camera.x - 10) < 1e-6 && fabs(camera.z - 10) < 1e-6);
    CHECK(camera.y >= 0.4 && camera.pitch > 1.5);
    segment.obstacle = 19;
    segment.obstacle_texture = 0;
    camera = (TvFlightCamera){.x = 0, .y = 0.7, .z = 0.01};
    tunnel.active = 1;
    tunnel.time = 0;
    controls = (TvFlightControls){0};
    CHECK(!tv_tunnel_advance(&tunnel, &camera, &controls, 0.1, 0, 0, 1));
    CHECK(fabs(camera.y - 0.1 / (2 * TV_TUNNEL_GAME_SECOND)) < 1e-8);
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    surface = SDL_CreateSurface(1024, 768, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    if (vulkan) {
        CHECK(SDL_SetHintWithPriority("SDL_GPU_DRIVER", "vulkan", SDL_HINT_OVERRIDE));
        CHECK(SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "gpu", SDL_HINT_OVERRIDE));
        window = SDL_CreateWindow("Tunnel occlusion regression", 1024, 768, SDL_WINDOW_HIDDEN);
        CHECK(window);
        renderer = SDL_CreateRenderer(window, "gpu");
        CHECK(renderer);
        CHECK(!strcmp(SDL_GetRendererName(renderer), "gpu"));
    } else renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer != NULL);
    CHECK(check_light_atlas(renderer) == 0);
    if (!vulkan) CHECK(check_obstacle_texture(renderer) == 0);
    CHECK(check_occlusion(renderer) == 0);
    CHECK(check_plate_depth(renderer) == 0);
    if (vulkan) {
        TvTunnelFlight loaded = {0};
        TvTerrain *real_terrain = calloc(1, sizeof(*real_terrain));
        CHECK(real_terrain && tv_terrain_load("TV/CDROM.POD", real_terrain));
        CHECK(tv_tunnel_flight_load(&loaded, "TV/CDROM.POD", renderer, real_terrain));
        CHECK(check_electric_transparency(renderer, &loaded) == 0);
        CHECK(check_loaded_geometry(renderer, &loaded) == 0);
        tv_tunnel_flight_free(&loaded);
        free(real_terrain);
    }
    if (!vulkan) CHECK(check_near_wall(renderer) == 0);
    if (argc > 1 && strcmp(argv[1], "--real-data") == 0) {
        CHECK(real_data(renderer) == 0);
        CHECK(check_level_portals(renderer) == 0);
        CHECK(check_pilot_real_tunnel(renderer, "CANYON.LVL") == 0);
        CHECK(check_pilot_real_tunnel(renderer, "ARTIC.LVL") == 0);
        const char *entrance_levels[] = {"DESERT.LVL", "LAVA.LVL", "LAVA3.LVL", "LAVA6.LVL"};
        for (size_t i = 0; i < SDL_arraysize(entrance_levels); ++i) {
            CHECK(check_level_entrances(renderer, entrance_levels[i], 0) == 0);
            CHECK(check_level_entrances(renderer, entrance_levels[i], 1) == 0);
        }
    }
    SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_DestroySurface(surface);
    SDL_Quit();
    free(terrain);
    return 0;
}
