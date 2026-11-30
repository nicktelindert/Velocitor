#include "tunnel_flight.h"
#include "route.h"
#include "weapon.h"
#include "model_render.h"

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
    surface = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    CHECK(SDL_FillRect(surface, NULL, SDL_MapRGBA(surface->format, 231, 173, 91, 255)) == 0);
    solid = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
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
        CHECK(SDL_SetRenderDrawColor(renderer, 64, 64, 64, 255) == 0 && SDL_RenderClear(renderer) == 0);
        CHECK(tv_tunnel_draw_mouth(tunnel, renderer, terrain, &camera));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, image, 1024 * 4) == 0);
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
    surface = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    CHECK(SDL_FillRect(surface, NULL, SDL_MapRGBA(surface->format, 0, 0, 0, 0)) == 0);
    empty = SDL_CreateTextureFromSurface(renderer, surface);
    CHECK(SDL_FillRect(surface, NULL, SDL_MapRGBA(surface->format, 250, 1, 250, 255)) == 0);
    wall = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    CHECK(empty != NULL && wall != NULL && SDL_SetTextureBlendMode(empty, SDL_BLENDMODE_BLEND) == 0);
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
        CHECK(SDL_SetRenderDrawColor(renderer, 64, 64, 64, 255) == 0 && SDL_RenderClear(renderer) == 0);
        CHECK(tv_tunnel_draw_mouth(tunnel, renderer, terrain, &camera));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, baseline, 1024 * 4) == 0);
        for (i = 0; i < tunnel->texture_count; ++i) tunnel->textures[i] = wall;
        CHECK(SDL_SetRenderDrawColor(renderer, 64, 64, 64, 255) == 0 && SDL_RenderClear(renderer) == 0);
        CHECK(tv_tunnel_draw_mouth(tunnel, renderer, terrain, &camera));
        CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, image, 1024 * 4) == 0);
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
        .obstacle = 19, .obstacle_texture = 1};
    TvTunnelFlight tunnel = {.tunnel = {&segment, 1}};
    TvFlightCamera camera = {.z = -1};
    SDL_Surface *surface;
    SDL_Texture *wall, *obstacle;
    unsigned char before[4], after[4];
    int y;
    surface = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    CHECK(SDL_FillRect(surface, NULL, SDL_MapRGBA(surface->format, 0, 0, 0, 0)) == 0);
    wall = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    CHECK(wall != NULL && SDL_SetTextureBlendMode(wall, SDL_BLENDMODE_BLEND) == 0);
    surface = SDL_CreateRGBSurfaceWithFormat(0, 1, 256, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    for (y = 0; y < 256; ++y)
        CHECK(SDL_FillRect(surface, &(SDL_Rect){0, y, 1, 1},
                           SDL_MapRGBA(surface->format, (Uint8)y, 0, 0, 255)) == 0);
    obstacle = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    CHECK(obstacle != NULL);
    tunnel.textures[0] = wall;
    tunnel.textures[1] = obstacle;
    tunnel.time = 0.5;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){512, 139, 1, 1},
                               SDL_PIXELFORMAT_RGBA32, before, 4) == 0);
    tunnel.time = 1;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){512, 139, 1, 1},
                               SDL_PIXELFORMAT_RGBA32, after, 4) == 0);
    CHECK(before[0] > 150 && abs((int)before[0] - (int)after[0]) <= 2);
    SDL_DestroyTexture(wall);
    SDL_DestroyTexture(obstacle);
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
    surface = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    CHECK(SDL_FillRect(surface, NULL, SDL_MapRGBA(surface->format, 200, 200, 200, 255)) == 0);
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    CHECK(texture != NULL);
    tunnel.textures[0] = texture;
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){512, 384, 1, 1},
                               SDL_PIXELFORMAT_RGBA32, pixel, 4) == 0);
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
            CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, image, 1024 * 4) == 0);
            for (i = 0; i < 1024 * 768; ++i)
                if (!image[4 * i] && !image[4 * i + 1] && !image[4 * i + 2]) ++black;
            CHECK(black < 1000);
        }
        free(image);
    }
    SDL_DestroyTexture(texture);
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
    CHECK(tv_tunnel_flight_load(&tunnel, "TV/CDROM.POD", renderer, terrain));
    CHECK(tunnel.tunnel.count == 32 && tunnel.texture_count == 8);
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
        CHECK(SDL_RenderReadPixels(renderer, &area, SDL_PIXELFORMAT_RGBA32, before, 96 * 4) == 0);
        tunnel.time = 2;
        CHECK(tv_tunnel_draw(&tunnel, renderer, &view));
        CHECK(SDL_RenderReadPixels(renderer, &area, SDL_PIXELFORMAT_RGBA32, after, 96 * 4) == 0);
        for (i = 0; i < 96 * 96; ++i)
            if (memcmp(before + 4 * i, after + 4 * i, 4)) ++changed;
        CHECK(changed > 200);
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
                               &enemies.definitions[enemies.objects[0].definition]);
        CHECK(fighter.enabled && fabs(fighter.x - enemies.objects[0].x / 1048576.0) < 1e-10);
        player = (TvFlightCamera){.x = fighter.x, .y = fighter.y, .z = fighter.z - 1};
        scene = tv_model_scene_create("TV/CDROM.POD", renderer, terrain, &enemies);
        CHECK(scene != NULL);
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) == 0);
        CHECK(SDL_RenderClear(renderer) == 0);
        CHECK(tv_model_scene_draw_flight_object(scene, renderer, terrain, &enemies, 0, &player, &fighter));
        {
            unsigned char image[128 * 128 * 4];
            size_t visible = 0;
            CHECK(SDL_RenderReadPixels(renderer, &(SDL_Rect){448, 320, 128, 128},
                                       SDL_PIXELFORMAT_RGBA32, image, 128 * 4) == 0);
            for (n = 0; n < 128 * 128; ++n)
                if (image[n * 4] || image[n * 4 + 1] || image[n * 4 + 2]) ++visible;
            CHECK(visible > 5);
        }
        {
            double old_z = fighter.z;
            for (n = 0; n < 60; ++n)
                tv_fighter_step_tunnel(&fighter, &enemies.definitions[enemies.objects[0].definition],
                                       &player, 1.0 / 60);
            CHECK(fighter.z != old_z);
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
    CHECK(SDL_SetRenderDrawColor(renderer, 64, 64, 64, 255) == 0);
    CHECK(SDL_RenderClear(renderer) == 0);
    CHECK(tv_tunnel_draw_mouth(&tunnel, renderer, terrain, &camera));
    pixels = malloc(1024 * 768 * 4);
    CHECK(pixels != NULL);
    CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, pixels, 1024 * 4) == 0);
    for (i = 0; i < 1024 * 768; ++i)
        if (pixels[4 * i] != 0 && pixels[4 * i] != 64) ++colored;
    CHECK(colored > 1000);
    free(pixels);
    colored = 0;
    CHECK(tv_tunnel_surface_clearance(&tunnel, terrain, &camera) < 0);
    for (i = 0; i < 200 && !tunnel.active; ++i) {
        TvFlightCamera previous = camera;
        double clearance = tv_tunnel_surface_clearance(&tunnel, terrain, &camera);
        tv_flight_controlled_advance_surface(&camera, &controls, terrain, clearance, 0.02, 0, 0, 0.5);
        tv_tunnel_try_enter(&tunnel, terrain, &previous, &camera);
    }
    CHECK(tunnel.active && i < 200);
    CHECK(tunnel.active && camera.z > 0 && camera.z < 1);
    CHECK(tv_route_enter_tunnel(&route, &mission, tunnel.portals.portals[0].level));
    CHECK(route.waypoint == 4 && mission.waypoints[4].type == 4);
    CHECK(tv_tunnel_draw(&tunnel, renderer, &camera));
    pixels = malloc(1024 * 768 * 4);
    CHECK(pixels != NULL);
    CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, pixels, 1024 * 4) == 0);
    for (i = 0; i < 1024 * 768; ++i)
        if (pixels[4 * i] || pixels[4 * i + 1] || pixels[4 * i + 2]) ++colored;
    CHECK(colored > 10000);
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
        if (tv_tunnel_advance(&tunnel, terrain, &camera, &controls, 0.02, turn, pitch_input, 0.5))
            tv_route_exit_tunnel(&route, &mission);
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
    CHECK(terrain != NULL);
    CHECK(tv_tunnel_surface_clearance(&tunnel, terrain, &camera) < 0);
    previous = camera;
    camera.pitch = 1;
    camera.y = -0.05;
    CHECK(!tv_tunnel_try_enter(&tunnel, terrain, &previous, &camera));
    camera.pitch = -1.5707963267948966;
    camera.x = 2;
    CHECK(tv_tunnel_surface_clearance(&tunnel, terrain, &camera) == 0.4);
    previous.x = 2;
    CHECK(!tv_tunnel_try_enter(&tunnel, terrain, &previous, &camera));
    previous.x = camera.x = 0.85;
    camera.y = 0.02;
    CHECK(!tv_tunnel_try_enter(&tunnel, terrain, &previous, &camera));
    previous.y = 1;
    camera.y = -1;
    CHECK(tv_tunnel_try_enter(&tunnel, terrain, &previous, &camera));
    CHECK(tunnel.active && camera.yaw == 0 && camera.pitch == 0);
    camera.x = 2;
    CHECK(!tv_tunnel_advance(&tunnel, terrain, &camera, &controls, 0.1, 0, 0, 1));
    CHECK(camera.x < 1 && camera.x > 0);
    camera.x = camera.y = 0;
    camera.z = 0.99;
    CHECK(tv_tunnel_advance(&tunnel, terrain, &camera, &controls, 0.1, 0, 0, 1));
    CHECK(!tunnel.active && fabs(camera.x - 10) < 1e-6 && fabs(camera.z - 10) < 1e-6);
    CHECK(camera.y >= 0.4 && camera.pitch > 1.5);
    segment.obstacle = 19;
    segment.obstacle_texture = 0;
    camera = (TvFlightCamera){.x = 0, .y = 0.7, .z = 0.01};
    tunnel.active = 1;
    tunnel.time = 0;
    controls = (TvFlightControls){0};
    CHECK(!tv_tunnel_advance(&tunnel, terrain, &camera, &controls, 0.1, 0, 0, 1));
    CHECK(fabs(camera.y - 0.05) < 1e-8);
    CHECK(SDL_Init(SDL_INIT_VIDEO) == 0);
    surface = SDL_CreateRGBSurfaceWithFormat(0, 1024, 768, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer != NULL);
    CHECK(check_obstacle_texture(renderer) == 0);
    CHECK(check_near_wall(renderer) == 0);
    if (argc > 1 && strcmp(argv[1], "--real-data") == 0) CHECK(real_data(renderer) == 0);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    SDL_Quit();
    free(terrain);
    return 0;
}
