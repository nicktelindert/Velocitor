#include <SDL3/SDL_main.h>
#include "render_readback.h"
#include "flight.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static int check_skylight(void)
{
    const TvOutdoorLight light = {.sky = {1, .9, .8}, .ground = {.6, .5, .4}, .enabled = 1};
    TvFlightVertex up[] = {{0,0,0,0,0}, {0,0,1,0,0}, {1,0,0,0,0}};
    TvFlightVertex down[] = {up[0], up[2], up[1]};
    TvFlightVertex side[] = {{0,0,0,0,0}, {1,0,0,0,0}, {0,1,0,0,0}};
    TvFlightVertex degenerate[] = {up[0], up[0], up[0]};
    SDL_Color base = {200, 200, 200, 73};
    SDL_Color top = tv_flight_light_color(&light, up, base, 0);
    SDL_Color bottom = tv_flight_light_color(&light, down, base, 0);
    SDL_Color wall = tv_flight_light_color(&light, side, base, 0);
    CHECK(top.r == 200 && top.g == 180 && top.b == 160 && top.a == 73);
    CHECK(bottom.r == 120 && bottom.g == 100 && bottom.b == 80 && bottom.a == 73);
    CHECK(wall.r == 160 && wall.g == 140 && wall.b == 120 && wall.a == 73);
    SDL_Color fogged = tv_flight_light_color(&light, side, base, 1);
    CHECK(!memcmp(&fogged, &base, sizeof(base)));
    fogged = tv_flight_light_color(&light, side, base, .5);
    CHECK(fogged.r == 180 && fogged.g == 170 && fogged.b == 160 && fogged.a == 73);
    SDL_Color unlit = tv_flight_light_color(NULL, side, base, 0);
    CHECK(!memcmp(&unlit, &base, sizeof(base)));
    unlit = tv_flight_light_color(&light, degenerate, base, 0);
    CHECK(!memcmp(&unlit, &base, sizeof(base)));
    TvOutdoorLight disabled = light;
    disabled.enabled = 0;
    unlit = tv_flight_light_color(&disabled, side, base, 0);
    CHECK(!memcmp(&unlit, &base, sizeof(base)));
    for (int i = 0; i < 3; ++i) {
        up[i].x += 200; up[i].y -= 30; up[i].z += 100;
    }
    unlit = tv_flight_light_color(&light, up, base, 0);
    CHECK(!memcmp(&unlit, &top, sizeof(top)));
    TvOutdoorLight sunlight = light;
    sunlight.sunlight = .35;
    TvFlightVertex away[] = {side[0], side[2], side[1]};
    SDL_Color facing = tv_flight_light_color(&sunlight, side, base, 0);
    SDL_Color shaded = tv_flight_light_color(&sunlight, away, base, 0);
    const Uint8 f[] = {facing.r, facing.g, facing.b}, s[] = {shaded.r, shaded.g, shaded.b};
    for (int c = 0; c < 3; ++c) {
        CHECK(f[c] == (Uint8)lround(200 * ((.8 - c * .1) * .65 + .35 * .36)));
        CHECK(s[c] == (Uint8)lround(200 * (.8 - c * .1) * .65));
        CHECK(f[c] > s[c]);
    }
    CHECK(facing.a == base.a && shaded.a == base.a);
    fogged = tv_flight_light_color(&sunlight, side, base, 1);
    CHECK(!memcmp(&fogged, &base, sizeof(base)));
    SDL_Color half_fog = tv_flight_light_color(&sunlight, side, base, .5);
    CHECK(half_fog.r > facing.r && half_fog.r < base.r);
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    unsigned char sky_pixels[4096] = {0}, palette[768] = {0};
    CHECK(terrain);
    terrain->texture_count = 1;
    terrain->textures = calloc(4096, 1);
    CHECK(terrain->textures);
    palette[0] = 100; palette[1] = 150; palette[2] = 200;
    terrain->palette[0] = 40; terrain->palette[1] = 100; terrain->palette[2] = 20;
    memset(terrain->heights, 64, sizeof(terrain->heights));
    tv_terrain_skylight(terrain, sky_pixels, palette);
    CHECK(!terrain->atmosphere.enabled && terrain->atmosphere.height == 2);
    for (int c = 0; c < 3; ++c)
        CHECK(fabs(terrain->atmosphere.color[c] - (.8 * terrain->palette[c] + .2 * palette[c]) / 255.0) < 1e-12);
    TvFlightCamera atmosphere_camera = {.x = -.1, .y = 3, .z = 256.1,
        .yaw = .7, .pitch = -.23, .roll = .4};
    TvGpuFog atmosphere = tv_flight_atmosphere(&atmosphere_camera, terrain);
    CHECK(fabs(atmosphere.camera_density[0] - 255.9) < 1e-5);
    CHECK(fabs(atmosphere.camera_density[2] - .1) < 1e-5);
    CHECK(atmosphere.right_height[3] == 2);
    const float *axes[] = {atmosphere.right_height, atmosphere.up_falloff, atmosphere.forward_haze};
    for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) {
        double dot = 0;
        for (int c = 0; c < 3; ++c) dot += axes[a][c] * axes[b][c];
        CHECK(fabs(dot - (a == b ? 1 : 0)) < 1e-6);
    }
    CHECK(terrain->light.enabled && terrain->light.sky[2] == 1);
    CHECK(terrain->light.sunlight == .35);
    CHECK(terrain->light.sky[0] < terrain->light.sky[1] && terrain->light.sky[1] < terrain->light.sky[2]);
    CHECK(terrain->light.ground[1] > terrain->light.ground[0]);
    CHECK(terrain->light.ground[0] > terrain->light.ground[2]);
    TvOutdoorLight saved = terrain->light;
    memset(palette + 3, 255, 765);
    memset(terrain->palette + 3, 255, 765);
    tv_terrain_skylight(terrain, sky_pixels, palette);
    CHECK(!memcmp(&saved, &terrain->light, sizeof(saved)));
    memset(palette, 0, sizeof(palette));
    memset(terrain->palette, 0, sizeof(terrain->palette));
    tv_terrain_skylight(terrain, sky_pixels, palette);
    for (int c = 0; c < 3; ++c)
        CHECK(terrain->light.sky[c] == 1 && terrain->light.ground[c] == .62);
    tv_terrain_free(terrain); free(terrain);
    return 0;
}

static int check_terrain_skylight(SDL_Renderer *renderer)
{
    SDL_Surface *surface = SDL_CreateSurface(64, 64 * TV_FOG_LEVELS, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface && SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 255, 255, 255, 255)));
    SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_Texture *levels[TV_FOG_LEVELS];
    SDL_DestroySurface(surface);
    CHECK(texture);
    for (int i = 0; i < TV_FOG_LEVELS; ++i) levels[i] = texture;
    TvOutdoorLight light = {.sky = {1, .9, .8}, .ground = {.6, .5, .4}, .enabled = 1};
    for (int sunlight = 0; sunlight < 2; ++sunlight)
    for (int fog = 0; fog < TV_FOG_LEVELS; ++fog) for (int mode = 0; mode < 3; ++mode) {
        light.sunlight = sunlight * .35;
        double depth = fog == 0 ? 1 : fog == 15 ? 5 : 64.0 / (31.5 - fog);
        TvFlightVertex points[] = {{-depth,-depth,depth,0,0}, {depth,-depth,depth,1,0}, {0,depth,depth,.5,1}};
        TvFlightCamera eye = {.light = mode < 2 ? &light : NULL};
        unsigned char pixel[4];
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
        if (mode == 0) CHECK(tv_flight_fog_polygon(renderer, levels, &eye, points));
        else {
            /* The batch over a single-split atlas: the whole texture is one
               cell, exactly what the hand-built 64x64 marker is. */
            TvTerrainAtlas atlas;
            TvFlightBatch batch = {0};
            tv_flight_atlas_from_texture(&atlas, texture, 1, 1, TV_TILE_SIZE);
            CHECK(atlas.splits);
            CHECK(tv_flight_batch_init_terrain(&batch, renderer, &atlas));
            CHECK(tv_flight_fog_atlas_polygon(&batch, 0, &eye, points) && tv_flight_batch_flush(&batch));
        }
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512,384,1,1}, pixel, 4));
        for (int c = 0; c < 3; ++c) {
            double ambient = (.8 - c * .1) * (1 - light.sunlight);
            double gain = mode == 2 ? 1 : ambient * (1 - fog / 15.0) + fog / 15.0;
            CHECK(abs(pixel[c] - (int)lround(255 * gain)) <= 1);
        }
        CHECK(pixel[3] == 255);
    }
    {
        light.sunlight = .35;
        TvFlightVertex points[] = {{-1,0,1,0,0}, {1,0,1,1,0}, {0,0,2,.5,1}};
        TvFlightCamera eye = {.y = 1, .pitch = -atan(1 / 1.5), .light = &light};
        unsigned char pixel[4];
        CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
        CHECK(tv_flight_fog_polygon(renderer, levels, &eye, points));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512,384,1,1}, pixel, 4));
        for (int c = 0; c < 3; ++c)
            CHECK(abs(pixel[c] - (int)lround(255 * ((1 - c * .1) * .65 + .35 * .8))) <= 1);
    }
    SDL_DestroyTexture(texture);
    return 0;
}

static int check_stable_texture_planes(SDL_Renderer *renderer)
{
    TvFlightVertex quad[4] = {{-.8,-.4,-.05,0,0},{.9,-.3,1.8,1,0},
                             {.6,.8,2.4,1,1},{-.7,.7,.4,0,1}};
    TvFlightVertex triangles[2][3] = {{quad[0],quad[1],quad[2]},{quad[0],quad[2],quad[3]}};
    SDL_Surface *gradient = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture;
    unsigned char *reference = malloc(1024 * 768 * 4), *image = malloc(1024 * 768 * 4);
    int x, y, test, mode;
    CHECK(gradient && reference && image);
    for (y = 0; y < 64; ++y) for (x = 0; x < 64; ++x)
        ((Uint32 *)((unsigned char *)gradient->pixels + y * gradient->pitch))[x]
            = SDL_MapSurfaceRGBA(gradient, x * 4, y * 4, 100, 255);
    texture = SDL_CreateTextureFromSurface(renderer, gradient);
    CHECK(texture);
    for (test = 0; test < 4; ++test) {
        TvFlightCamera eye = {.x = test * .07, .yaw = test * .03, .roll = test * .1,
                               .near_clip = test == 0 ? .15 : .005};
        for (mode = 0; mode < 3; ++mode) {
            TvFlightBatch batch = {.renderer = renderer};
            CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
            if (mode == 0) {
                for (int i = 0; i < 2; ++i)
                    CHECK(tv_flight_perspective_polygon(renderer, texture, &eye, triangles[i], 3,
                                                       (SDL_Color){255,255,255,255}));
            } else if (mode == 1) {
                CHECK(tv_flight_perspective_polygon(renderer, texture, &eye, quad, 4,
                                                   (SDL_Color){255,255,255,255}));
            } else {
                CHECK(tv_flight_perspective_polygon_batch(&batch, texture, &eye, quad, 4,
                                                         (SDL_Color){255,255,255,255}));
                CHECK(tv_flight_batch_flush(&batch));
            }
            CHECK(tv_render_read_rgba(renderer, NULL, image, 1024 * 4));
            if (!mode) memcpy(reference, image, 1024 * 768 * 4);
            else CHECK(!memcmp(reference, image, 1024 * 768 * 4));
        }
    }
    SDL_DestroyTexture(texture);
    SDL_DestroySurface(gradient);
    free(reference); free(image);
    return 0;
}

int main(void)
{
    CHECK(!check_skylight());
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvFlightCamera camera = {.y = 5, .z = 255};
    TvFlightDrawItem items[] = {
        {4, 0, 0, 0, 0}, {16, 0, 0, 0, 1}
    };
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    unsigned char pixel[4];
    TvFlightVertex near_quad[] = {
        {-1, -1, 2, 0, 0}, {1, -1, 2, 0, 0},
        {1, 1, 2, 0, 0}, {-1, 1, 2, 0, 0}
    };
    TvFlightVertex far_quad[] = {
        {-2, -2, 4, 0, 0}, {2, -2, 4, 0, 0},
        {2, 2, 4, 0, 0}, {-2, 2, 4, 0, 0}
    };
    size_t i;
    CHECK(terrain != NULL);
    {
        TvFlightCamera window = {.x = 0.25, .z = 255.75};
        CHECK(tv_flight_tile_in_window(&window, -10, 245));
        CHECK(tv_flight_tile_in_window(&window, 10, 265));
        CHECK(!tv_flight_tile_in_window(&window, -11, 255));
        CHECK(!tv_flight_tile_in_window(&window, 11, 255));
        CHECK(!tv_flight_tile_in_window(&window, 0, 244));
        CHECK(!tv_flight_tile_in_window(&window, 0, 266));
    }
    {
        TvFlightCamera right = {.y = 10}, left = right;
        TvFlightControls rc = {0}, lc = {0};
        size_t step;
        tv_flight_controlled_advance(&right, &rc, terrain, 0.1, 1, 0, 0);
        tv_flight_controlled_advance(&left, &lc, terrain, 0.1, -1, 0, 0);
        CHECK(fabs(rc.turn_input - 0.2) < 1e-10);
        CHECK(right.roll < 0 && left.roll > 0);
        CHECK(fabs(right.roll + left.roll) < 1e-10);
        CHECK(right.yaw > 0 && left.yaw < 0);
        for (step = 0; step < 60; ++step)
            tv_flight_controlled_advance(&right, &rc, terrain, 1.0 / 60, 1, 0, 0);
        CHECK(rc.turn_input == 1 && right.roll < -0.5 && right.roll > -0.75);
        for (step = 0; step < 240; ++step)
            tv_flight_controlled_advance(&right, &rc, terrain, 1.0 / 60, 0, 0, 0);
        CHECK(rc.turn_input == 0 && fabs(right.roll) < 0.001);
        tv_flight_controlled_advance(&left, &lc, terrain, 0.1, 0, 1, 0);
        CHECK(lc.pitch_input > 0 && left.pitch > 0);
    }
    {
        const double pi = 3.141592653589793;
        TvFlightCamera loop = {.y = 100};
        TvFlightCamera inverted, view;
        TvFlightVertex ahead, above;
        size_t step;
        for (step = 0; step < 90; ++step)
            tv_flight_advance(&loop, terrain, 1.0 / 90, 0, pi / 2, 1);
        CHECK(fabs(loop.pitch - pi / 2) < 1e-10);
        CHECK(loop.y > 100.6 && loop.z > 0.6);
        for (step = 0; step < 90; ++step)
            tv_flight_advance(&loop, terrain, 1.0 / 90, 0, pi / 2, 1);
        CHECK(fabs(fabs(loop.pitch) - pi) < 1e-10);
        inverted = loop;
        view = tv_flight_chase_camera(&inverted);
        CHECK(view.z > inverted.z && view.y < inverted.y);
        ahead = (TvFlightVertex){loop.x, loop.y, loop.z - 1, 0, 0};
        above = (TvFlightVertex){loop.x, loop.y - 1, loop.z, 0, 0};
        CHECK(fabs(tv_flight_depth(&loop, &ahead) - 1) < 1e-10);
        CHECK(fabs(tv_flight_depth(&loop, &above)) < 1e-10);
        for (step = 0; step < 180; ++step)
            tv_flight_advance(&loop, terrain, 1.0 / 90, 0, pi / 2, 1);
        CHECK(fabs(loop.pitch) < 1e-10 && fabs(loop.y - 100) < 1e-10);
        CHECK(fabs(loop.z) < 1e-10 || fabs(loop.z - 256) < 1e-10);
        tv_flight_advance(&loop, terrain, 1, 0, -pi, 0);
        CHECK(fabs(fabs(loop.pitch) - pi) < 1e-10);
        tv_flight_advance(&loop, terrain, 1, 0, -pi, 0);
        CHECK(fabs(loop.pitch) < 1e-10);
    }
    {
        const double pi = 3.141592653589793;
        TvFlightCamera loop = {.y = 100};
        TvFlightControls controls = {0};
        size_t step;
        for (step = 0; step < 120; ++step)
            tv_flight_controlled_advance(&loop, &controls, terrain, 1.0 / 60, 0, 1, 0);
        CHECK(loop.pitch < -pi / 2);
        for (step = 0; step < 100; ++step)
            tv_flight_controlled_advance(&loop, &controls, terrain, 1.0 / 60, 0, 1, 0);
        CHECK(loop.pitch > -0.5 && loop.pitch < 0.5);
        for (step = 0; step < 60; ++step)
            tv_flight_controlled_advance(&loop, &controls, terrain, 1.0 / 60, 0, 0, 0);
        CHECK(controls.pitch_input == 0 && fabs(loop.pitch) < 0.75);
    }
    {
        double speed = TV_FLIGHT_START_SPEED;
        TvAfterburner burner = {.fuel = 120};
        CHECK(fabs(speed - 0.50575) < 1e-10);
        CHECK(fabs(tv_flight_adjust_speed(speed, 1, 0.1) - 0.6069) < 1e-10);
        CHECK(tv_flight_adjust_speed(speed, -1, 10) == TV_FLIGHT_MIN_SPEED);
        CHECK(tv_flight_adjust_speed(speed, 1, 10) == TV_FLIGHT_MAX_SPEED);
        CHECK(tv_flight_adjust_speed(speed, 0, 1) == speed);
        CHECK(fabs(tv_afterburner_step(&burner, speed, 1, 1, 0.01) - 3.0345) < 1e-10);
        CHECK(burner.active && burner.fuel == 119);
        CHECK(tv_afterburner_step(&burner, speed, 0, 1, 0.01) == speed && !burner.active);
        CHECK(tv_afterburner_step(&burner, speed, 1, 0, 0.01) == speed && burner.fuel == 119);
        burner.fuel = 1;
        CHECK(tv_afterburner_step(&burner, speed, 1, 1, 0.01) > 3 && burner.active && !burner.fuel);
        CHECK(tv_afterburner_step(&burner, speed, 1, 1, 0.01) == speed && !burner.active);
        burner.unlimited = 1;
        for (int i = 0; i < 36000; ++i)
            CHECK(tv_afterburner_step(&burner, speed, 1, 1, 1.0 / 60) > 3 && burner.active && !burner.fuel);
        CHECK(tv_afterburner_step(&burner, speed, 0, 1, .1) == speed && !burner.active);
        CHECK(tv_afterburner_step(&burner, speed, 1, 0, .1) == speed && !burner.active);
        {
            TvFlightCamera start = {.y = 10};
            tv_flight_advance(&start, terrain, 10, 0, 0, speed);
            CHECK(fabs(start.z - 5.0575) < 1e-10);
        }
    }
    {
        /* A seam is traversable in both directions. Only the outer edges
           of the two-map-wide custom flight area turn the player back. */
        TvFlightOffset offset = {0};
        TvFlightCamera before = {.x = 255.75, .z = 0.25};
        TvFlightCamera after = {.x = 0.25, .z = 255.75};
        CHECK(!tv_flight_limit_custom_area(&offset, &before, &after));
        CHECK(offset.x == 0.5 && offset.z == -0.5);
        CHECK(!tv_flight_limit_custom_area(&offset, &after, &before));
        CHECK(offset.x == 0 && offset.z == 0);
        for (int dir = -1; dir <= 1; dir += 2) {
            offset = (TvFlightOffset){dir * 255.75, 0};
            before = (TvFlightCamera){.x = 128, .z = 128};
            after = (TvFlightCamera){.x = 128 + dir * 0.5, .z = 128.5, .yaw = dir * 0.785};
            CHECK(tv_flight_limit_custom_area(&offset, &before, &after));
            CHECK(after.x == 128 && after.z == 128.5 && sin(after.yaw) * dir < 0);
            CHECK(offset.x == dir * 255.75 && offset.z == 0.5);
            offset = (TvFlightOffset){0, dir * 255.75};
            after = (TvFlightCamera){.x = 128, .z = 128 + dir * 0.5, .yaw = dir > 0 ? 0 : 3.14};
            CHECK(tv_flight_limit_custom_area(&offset, &before, &after));
            CHECK(after.z == 128 && cos(after.yaw) * dir < 0);
        }
    }
    {
        TvWaypoint points[] = {{.type = 6, .x = -1048576, .y = 123456,
                                .z = 2097152, .pitch = 8192, .roll = -8192, .yaw = 16384},
                               {.type = 6, .x = 1048576}};
        TvMission mission = {.waypoints = points, .waypoint_count = 2};
        TvFlightCamera start;
        terrain->heights[2 * 256 + 255] = 64;
        terrain->heights[0] = 96;
        start = tv_flight_spawn(&mission, terrain);
        CHECK(start.x == 255 && start.z == 2 && start.y == 2.5);
        CHECK(fabs(start.pitch - 0.7853981633974483) < 1e-10);
        CHECK(fabs(start.roll + 0.7853981633974483) < 1e-10);
        CHECK(fabs(start.yaw - 1.5707963267948966) < 1e-10);
        points[0].type = 2;
        start = tv_flight_spawn(&mission, terrain);
        CHECK(start.x == 0 && start.z == 0 && start.y == 3.5);
        CHECK(start.yaw == 0 && start.pitch == 0 && start.roll == 0);
        mission.waypoint_count = 0;
        CHECK(tv_flight_spawn(&mission, terrain).y == 3.5);
        terrain->heights[2 * 256 + 255] = 0;
        terrain->heights[0] = 0;
    }
    for (i = 1; i < TV_FOG_LEVELS; ++i) {
        double boundary = 64.0 / (32.0 - i);
        CHECK(tv_flight_fog_level(boundary - 1e-8) == (int)i - 1);
        CHECK(tv_flight_fog_level(boundary + 1e-8) == (int)i);
    }
    CHECK(tv_flight_fog_level(-1) == 0);
    CHECK(tv_flight_fog_level(100) == 15);
    {
        TvFlightCamera view = {0};
        CHECK(tv_flight_sphere_visible(&view, 0, 0, 1, 0.1));
        CHECK(!tv_flight_sphere_visible(&view, 0, 0, -1, 0.1));
        CHECK(!tv_flight_sphere_visible(&view, 10, 0, 1, 0.1));
        CHECK(tv_flight_sphere_visible(&view, 2, 0, 1, 0.5));
        CHECK(tv_flight_sphere_visible(&view, 0, 0, 0, 0.2));
        view.yaw = 1.5707963267948966;
        CHECK(tv_flight_sphere_visible(&view, 1, 0, 0, 0.1));
        CHECK(!tv_flight_sphere_visible(&view, -1, 0, 0, 0.1));
    }
    {
        TvFlightCamera view = {0}, wide = {.width = 1920, .height = 1080};
        TvFlightProjection reference = tv_flight_projection(&view), fullhd = tv_flight_projection(&wide);
        CHECK(reference.width == 1024 && reference.height == 768 && reference.focal == 330);
        CHECK(fabs(reference.focal/reference.height-fullhd.focal/fullhd.height)<1e-12);
        CHECK(!tv_flight_sphere_visible(&view, 2, 0, 1, 0));
        CHECK(tv_flight_sphere_visible(&wide, 2, 0, 1, 0));
        CHECK(!tv_flight_sphere_visible(&wide, 2.1, 0, 1, 0));
        CHECK(tv_flight_sphere_visible(&view, 0, 1.16, 1, 0));
        CHECK(tv_flight_sphere_visible(&wide, 0, 1.16, 1, 0));
        CHECK(!tv_flight_sphere_visible(&view, 0, 1.17, 1, 0));
        CHECK(!tv_flight_sphere_visible(&wide, 0, 1.17, 1, 0));
        CHECK(tv_flight_chase_camera(&wide).width == 1920);
        CHECK(tv_flight_chase_camera(&wide).height == 1080);
    }
    {
        TvFlightCamera player = {.y = 5};
        TvFlightCamera view = tv_flight_chase_camera(&player);
        CHECK(fabs(view.z + 0.24) < 1e-10 && fabs(view.y - 5.06) < 1e-10);
        CHECK(player.z == 0 && player.y == 5);
        player.yaw = 1.5707963267948966;
        view = tv_flight_chase_camera(&player);
        CHECK(fabs(view.x + 0.24) < 1e-10 && fabs(view.z) < 1e-10);
    }
    {
        const double pi = 3.141592653589793;
        TvChaseCamera chase = {0}, split = {0};
        TvFlightCamera player = {.y = 5, .width = 1920, .height = 1080};
        TvFlightCamera view = tv_flight_chase_step(&chase, &player, 0);
        CHECK(view.yaw == 0 && fabs(view.z + .24) < 1e-12);
        tv_flight_chase_step(&split, &player, 0);
        player.yaw = pi / 2;
        player.x = 255.99; player.z = .01;
        view = tv_flight_chase_step(&chase, &player, .1);
        CHECK(fabs(view.yaw - pi / 2 * (1 - exp(-.8))) < 1e-12);
        CHECK(view.width == 1920 && view.height == 1080);
        CHECK(fabs(hypot(hypot(view.x - player.x, view.z - player.z), view.y - player.y)
            - hypot(.24, .06)) < 1e-12);
        for (int i = 0; i < 10; ++i) tv_flight_chase_step(&split, &player, .01);
        for (int i = 0; i < 4; ++i) CHECK(fabs(chase.rotation[i] - split.rotation[i]) < 1e-12);
        TvFlightCamera paused = tv_flight_chase_step(&chase, &player, 0);
        CHECK(fabs(paused.yaw - view.yaw) < 1e-12);
        for (int i = 0; i < 100; ++i) view = tv_flight_chase_step(&chase, &player, .02);
        CHECK(fabs(view.yaw - player.yaw) < 1e-6);
        chase.initialized = 0;
        player.yaw = pi - .01;
        tv_flight_chase_step(&chase, &player, 0);
        player.yaw = -pi + .01;
        view = tv_flight_chase_step(&chase, &player, .1);
        CHECK(fabs(remainder(view.yaw - pi, 2 * pi)) < .01);
        const double angles[][3] = {{.7, -.23, .4}, {.7, 2.3, -.4},
            {1.2, pi / 2, .8}, {1.2, -pi / 2, .8}, {-.4, .1, pi}};
        for (size_t i = 0; i < sizeof(angles) / sizeof(*angles); ++i) {
            player.yaw = angles[i][0]; player.pitch = angles[i][1]; player.roll = angles[i][2];
            chase.initialized = 0;
            view = tv_flight_chase_step(&chase, &player, .016);
            TvFlightCamera direct = tv_flight_chase_camera(&player);
            CHECK(fabs(view.x - direct.x) + fabs(view.y - direct.y) + fabs(view.z - direct.z) < 1e-10);
            TvGpuFog a = tv_flight_atmosphere(&view, terrain), b = tv_flight_atmosphere(&player, terrain);
            for (int c = 0; c < 3; ++c) {
                CHECK(fabs(a.right_height[c] - b.right_height[c]) < 1e-6);
                CHECK(fabs(a.up_falloff[c] - b.up_falloff[c]) < 1e-6);
                CHECK(fabs(a.forward_haze[c] - b.forward_haze[c]) < 1e-6);
            }
        }
        player = (TvFlightCamera){0};
        chase.initialized = split.initialized = 0;
        tv_flight_chase_step(&chase, &player, 0);
        tv_flight_chase_step(&split, &player, 0);
        player.yaw = .7; player.pitch = -.23; player.roll = .4;
        tv_flight_chase_step(&chase, &player, .1);
        for (int i = 0; i < 10; ++i) tv_flight_chase_step(&split, &player, .01);
        for (int i = 0; i < 4; ++i) CHECK(fabs(chase.rotation[i] - split.rotation[i]) < 1e-12);
    }
    tv_flight_advance(&camera, terrain, 1, 0, 0, 3);
    CHECK(fabs(camera.x) < 1e-8 && fabs(camera.z - 2) < 1e-8);
    tv_flight_advance(&camera, terrain, 1, 1.5707963267948966, 0, 1);
    CHECK(fabs(camera.x - 1) < 1e-8 && fabs(camera.z - 2) < 1e-8);
    tv_flight_advance(&camera, terrain, 1, 0, 2, 0);
    CHECK(camera.pitch == 2);
    terrain->heights[2 * 256 + 1] = 160;
    camera.y = 0;
    tv_flight_advance(&camera, terrain, 1, 0, -3, 0);
    CHECK(camera.pitch == -1 && fabs(camera.y - 5.4) < 1e-8);
    terrain->heights[0] = 0;
    terrain->heights[1] = 32;
    terrain->heights[256] = 64;
    terrain->heights[257] = 128;
    CHECK(fabs(tv_terrain_height(terrain, 0.25, 0.25) - 0.75) < 1e-8);
    CHECK(fabs(tv_terrain_height(terrain, 0.75, 0.75) - 2.75) < 1e-8);
    CHECK(fabs(tv_terrain_height(terrain, 256.25, -255.75) - 0.75) < 1e-8);
    tv_flight_sort_items(items, 2);
    CHECK(items[0].is_object && !items[1].is_object);
    {
        TvFlightDrawItem same_tile[] = {{4, 0, 0, 0, 1}, {4, 0, 0, 0, 0}};
        tv_flight_sort_items(same_tile, 2);
        CHECK(!same_tile[0].is_object && same_tile[1].is_object);
    }
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    surface = SDL_CreateSurface(1024, 768, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer != NULL);
    {
        size_t bytes = 1024 * 768 * 4;
        unsigned char *first = malloc(bytes), *second = malloc(bytes);
        TvFlightCamera eye = {.width = 1024, .height = 768};
        CHECK(first && second);
        CHECK(tv_flight_draw_stars(renderer, &eye));
        CHECK(tv_render_read_rgba(renderer, NULL, first, 1024 * 4));
        size_t stars = 0;
        for (size_t i = 0; i < bytes; i += 4) {
            stars += first[i] > 0;
            CHECK(first[i] == first[i + 1] && first[i] == first[i + 2] && first[i + 3] == 255);
        }
        CHECK(stars > 100 && stars <= 1000);
        eye.x = 256; eye.y = 5; eye.z = -256;
        CHECK(tv_flight_draw_stars(renderer, &eye));
        CHECK(tv_render_read_rgba(renderer, NULL, second, 1024 * 4));
        CHECK(!memcmp(first, second, bytes));
        eye.yaw = .7; eye.pitch = -.23; eye.roll = .4;
        CHECK(tv_flight_draw_stars(renderer, &eye));
        CHECK(tv_render_read_rgba(renderer, NULL, second, 1024 * 4));
        CHECK(memcmp(first, second, bytes));
        memcpy(first, second, bytes);
        CHECK(tv_flight_draw_stars(renderer, &eye));
        CHECK(tv_render_read_rgba(renderer, NULL, second, 1024 * 4));
        CHECK(!memcmp(first, second, bytes));
        eye.yaw += 6.283185307179586;
        CHECK(tv_flight_draw_stars(renderer, &eye));
        CHECK(tv_render_read_rgba(renderer, NULL, second, 1024 * 4));
        CHECK(!memcmp(first, second, bytes));
        free(first); free(second);
    }
    {
        unsigned char pixels[24];
        memset(pixels, 123, sizeof(pixels));
        CHECK(SDL_SetRenderDrawColor(renderer, 17, 83, 201, 255) && SDL_RenderClear(renderer));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){3, 5, 2, 2}, pixels, 12));
        for (int row = 0; row < 2; ++row) {
            CHECK(!memcmp(pixels + row * 12, (unsigned char[]){17,83,201,255,17,83,201,255}, 8));
            for (int column = 8; column < 12; ++column) CHECK(pixels[row * 12 + column] == 123);
        }
        CHECK(!tv_render_read_rgba(renderer, &(SDL_Rect){3, 5, 2, 2}, NULL, 12));
        CHECK(*SDL_GetError());
        SDL_ClearError();
    }
    CHECK(check_stable_texture_planes(renderer) == 0);
    CHECK(!check_terrain_skylight(renderer));
    camera = (TvFlightCamera){0};
    {
        SDL_Surface *gradient = SDL_CreateSurface(64, 1, SDL_PIXELFORMAT_RGBA32);
        SDL_Texture *texture;
        SDL_Texture *textures[TV_FOG_LEVELS];
        TvFlightVertex triangle[] = {
            {-312.0 / 330, 184.0 / 330, 1, 0, 0},
            {288.0 * 4 / 330, 184.0 * 4 / 330, 4, 1, 0},
            {-312.0 / 330, -316.0 / 330, 1, 0, 0}
        };
        CHECK(gradient != NULL);
        for (i = 0; i < 64; ++i) {
            SDL_Rect col = {(int)i, 0, 1, 1};
            CHECK(SDL_FillSurfaceRect(gradient, &col, SDL_MapSurfaceRGBA(gradient, (Uint8)(i * 4), 0, 0, 255)));
        }
        texture = SDL_CreateTextureFromSurface(renderer, gradient);
        CHECK(texture != NULL);
        for (i = 0; i < TV_FOG_LEVELS; ++i) textures[i] = texture;
        CHECK(tv_flight_fog_polygon(renderer, textures, &camera, triangle));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){500, 300, 1, 1}, pixel, 4));
        CHECK(pixel[0] >= 44 && pixel[0] <= 60);
        CHECK(tv_flight_perspective_polygon(renderer, texture, &camera, triangle, 3,
                                             (SDL_Color){255,255,255,255}));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){500, 300, 1, 1}, pixel, 4));
        CHECK(pixel[0] >= 44 && pixel[0] <= 60);
        SDL_DestroyTexture(texture);
        SDL_DestroySurface(gradient);
    }
    {
        SDL_Surface *gradient = SDL_CreateSurface(256, 1, SDL_PIXELFORMAT_RGBA32);
        SDL_Texture *texture;
        TvFlightVertex triangle[] = {
            {-312.0 / 330, 184.0 / 330, 1, 0, 0},
            {288.0 * 4 / 330, 184.0 * 4 / 330, 4, 1, 0},
            {-312.0 / 330, -316.0 / 330, 1, 0, 0}
        };
        int x;
        CHECK(gradient != NULL);
        for (i = 0; i < 256; ++i) {
            SDL_Rect col = {(int)i, 0, 1, 1};
            CHECK(SDL_FillSurfaceRect(gradient, &col, SDL_MapSurfaceRGBA(gradient, (Uint8)i, 0, 0, 255)));
        }
        texture = SDL_CreateTextureFromSurface(renderer, gradient);
        CHECK(texture != NULL);
        CHECK(tv_flight_perspective_polygon(renderer, texture, &camera, triangle, 3,
                                             (SDL_Color){255,255,255,255}));
        for (x = 220; x <= 720; x += 20) {
            double b = (x + 0.5 - 200) / 600.0;
            double c = 50.5 / 500.0;
            double expected = 255 * (b / 4) / (1 - b - c + c + b / 4);
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){x, 250, 1, 1}, pixel, 4));
            CHECK(fabs(pixel[0] - expected) <= 4);
        }
        SDL_DestroyTexture(texture);
        SDL_DestroySurface(gradient);
    }
    {
        SDL_Texture *fog_textures[TV_FOG_LEVELS];
        SDL_Surface *color_surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
        TvFlightVertex triangle[] = {{-2, -2, 2, 0, 0}, {4, -4, 4, 0, 0}, {0, 4, 4, 0, 0}};
        unsigned char near_pixel[4], far_pixel[4];
        CHECK(color_surface != NULL);
        for (i = 0; i < TV_FOG_LEVELS; ++i) {
            CHECK(SDL_FillSurfaceRect(color_surface, NULL,
                               SDL_MapSurfaceRGBA(color_surface, (Uint8)(i * 16), 0, 0, 255)));
            fog_textures[i] = SDL_CreateTextureFromSurface(renderer, color_surface);
            CHECK(fog_textures[i] != NULL);
        }
        CHECK(tv_flight_fog_polygon(renderer, fog_textures, &camera, triangle));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){250, 500, 1, 1}, near_pixel, 4));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){700, 500, 1, 1}, far_pixel, 4));
        CHECK(far_pixel[0] > near_pixel[0]);
        {
            SDL_Surface *atlas = SDL_CreateSurface(1024, 2048, SDL_PIXELFORMAT_RGBA32);
            SDL_Texture *texture;
            TvFlightBatch batch;
            unsigned char actual[4];
            CHECK(atlas != NULL);
            for (i = 0; i < TV_FOG_LEVELS; ++i) {
                SDL_Rect tile = {64, (int)(16 + i) * 64, 64, 64};
                CHECK(SDL_FillSurfaceRect(atlas, &tile, SDL_MapSurfaceRGBA(atlas, (Uint8)(i * 16), 0, 0, 255)));
            }
            texture = SDL_CreateTextureFromSurface(renderer, atlas);
            CHECK(texture != NULL);
            /* The 1024x2048 surface mirrors the real atlas: 16 columns of
               64-texel cells, 16 fog rows per texture row. */
            {
                TvTerrainAtlas split_atlas;
                tv_flight_atlas_from_texture(&split_atlas, texture, 16,
                                             16 * TV_FOG_LEVELS, TV_TILE_SIZE);
                CHECK(split_atlas.splits);
                CHECK(tv_flight_batch_init_terrain(&batch, renderer, &split_atlas));
                CHECK(tv_flight_fog_atlas_polygon(&batch, 17, &camera, triangle));
                CHECK(tv_flight_batch_flush(&batch));
            }
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){250, 500, 1, 1}, actual, 4));
            CHECK(memcmp(actual, near_pixel, 4) == 0);
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){700, 500, 1, 1}, actual, 4));
            CHECK(memcmp(actual, far_pixel, 4) == 0);
            SDL_DestroyTexture(texture);
            SDL_DestroySurface(atlas);
        }
        for (i = 0; i < TV_FOG_LEVELS; ++i) SDL_DestroyTexture(fog_textures[i]);
        SDL_DestroySurface(color_surface);
    }
    {
        TvFlightBatch batch = {.renderer = renderer};
        TvFlightVertex triangle[] = {{-1, -1, 2, 0, 0}, {1, -1, 2, 0, 0}, {0, 1, 2, 0, 0}};
        SDL_Color red = {255, 0, 0, 255}, blue = {0, 0, 255, 255};
        SDL_Surface *sample = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
        SDL_Texture *texture;
        unsigned char reference[4];
        CHECK(sample != NULL);
        CHECK(SDL_FillSurfaceRect(sample, NULL, SDL_MapSurfaceRGBA(sample, 0, 255, 0, 128)));
        texture = SDL_CreateTextureFromSurface(renderer, sample);
        CHECK(texture != NULL);
        CHECK(SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND));
        CHECK(tv_flight_polygon(renderer, NULL, &camera, triangle, 3, red));
        CHECK(tv_flight_polygon(renderer, texture, &camera, triangle, 3, (SDL_Color){255, 255, 255, 255}));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, reference, 4));
        CHECK(tv_flight_polygon_batch(&batch, NULL, &camera, triangle, 3, red));
        CHECK(tv_flight_polygon_batch(&batch, texture, &camera, triangle, 3, (SDL_Color){255, 255, 255, 255}));
        CHECK(tv_flight_batch_flush(&batch));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
        CHECK(memcmp(pixel, reference, 4) == 0);
        CHECK(tv_flight_polygon_batch(&batch, NULL, &camera, triangle, 3, red));
        CHECK(tv_flight_polygon_batch(&batch, NULL, &camera, triangle, 3, blue));
        CHECK(tv_flight_batch_flush(&batch));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
        CHECK(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 255);
        SDL_DestroyTexture(texture);
        SDL_DestroySurface(sample);
    }
    for (i = 0; i < 2; ++i) {
        SDL_Color color = items[i].is_object
            ? (SDL_Color){255, 0, 0, 255} : (SDL_Color){0, 255, 0, 255};
        CHECK(tv_flight_polygon(renderer, NULL, &camera,
                                items[i].is_object ? far_quad : near_quad, 4, color));
    }
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){512, 384, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0);
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    {
        const int sizes[][2] = {{1024, 768}, {1920, 1080}, {1280, 800}, {2560, 1080}};
        size_t size;
        for (size = 0; size < sizeof(sizes) / sizeof(sizes[0]); ++size) {
            TvFlightCamera view = {.width = sizes[size][0], .height = sizes[size][1]};
            TvFlightProjection projection = tv_flight_projection(&view);
            TvFlightVertex square[] = {
                {-.2, -.2, 1, 0, 0}, {.2, -.2, 1, 1, 0}, {.2, .2, 1, 1, 1}, {-.2, .2, 1, 0, 1}
            };
            TvFlightVertex edge[] = {
                {1.9, -.1, 1, 0, 0}, {2.02, -.1, 1, 1, 0}, {2.02, .1, 1, 1, 1}, {1.9, .1, 1, 0, 1}
            };
            SDL_Surface *sample = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
            SDL_Texture *texture;
            TvFlightBatch batch;
            unsigned char *pixels = malloc((size_t)view.width * view.height * 4);
            int mode;
            surface = SDL_CreateSurface(view.width, view.height, SDL_PIXELFORMAT_RGBA32);
            CHECK(sample && surface && pixels);
            renderer = SDL_CreateSoftwareRenderer(surface);
            CHECK(renderer);
            CHECK(SDL_FillSurfaceRect(sample, NULL, SDL_MapSurfaceRGBA(sample, 255, 255, 255, 255)));
            texture = SDL_CreateTextureFromSurface(renderer, sample);
            CHECK(texture && tv_flight_batch_init(&batch, renderer, texture));
            for (mode = 0; mode < 4; ++mode) {
                int x, y, min_x = view.width, max_x = 0, min_y = view.height, max_y = 0;
                CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
                if (mode == 0) CHECK(tv_flight_polygon(renderer, NULL, &view, square, 4,
                                                      (SDL_Color){255, 255, 255, 255}));
                if (mode == 1) CHECK(tv_flight_perspective_polygon(renderer, texture, &view, square, 4,
                                                                  (SDL_Color){255, 255, 255, 255}));
                if (mode == 2) CHECK(tv_flight_tunnel_polygon(renderer, texture, &view, square, 4,
                                                             (SDL_Color){255, 255, 255, 255}));
                if (mode == 3) {
                    CHECK(tv_flight_polygon_batch(&batch, texture, &view, square, 4,
                                                  (SDL_Color){255, 255, 255, 255}));
                    CHECK(tv_flight_batch_flush(&batch));
                }
                CHECK(tv_render_read_rgba(renderer, NULL, pixels, view.width * 4));
                for (y = 0; y < view.height; ++y) for (x = 0; x < view.width; ++x)
                    if (pixels[4 * ((size_t)y * view.width + x)] == 255) {
                        if (x < min_x) min_x = x;
                        if (x > max_x) max_x = x;
                        if (y < min_y) min_y = y;
                        if (y > max_y) max_y = y;
                    }
                CHECK(abs((max_x - min_x) - (max_y - min_y)) <= 1);
                CHECK(fabs((min_x + max_x + 1) / 2.0 - view.width / 2.0) <= 1);
                CHECK(fabs((min_y + max_y + 1) / 2.0 - view.height / 2.0) <= 1);
                CHECK(fabs(max_y - min_y + 1 - projection.focal * .4) <= 2);
            }
            CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
            CHECK(tv_flight_tunnel_polygon(renderer, texture, &view, edge, 4, (SDL_Color){255, 255, 255, 255}));
            if ((double)view.width / view.height >= 16.0 / 9) {
                SDL_Rect point = {(int)(view.width / 2 + projection.focal * 1.95), view.height / 2, 1, 1};
                CHECK(tv_render_read_rgba(renderer, &point, pixel, 4));
                CHECK(pixel[0] == 255);
            } else {
                CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){view.width - 1, view.height / 2, 1, 1}, pixel, 4));
                CHECK(pixel[0] == 0);
            }
            free(pixels);
            SDL_DestroyTexture(texture);
            SDL_DestroySurface(sample);
            SDL_DestroyRenderer(renderer);
            SDL_DestroySurface(surface);
        }
    }
    SDL_Quit();
    free(terrain);
    return 0;
}
