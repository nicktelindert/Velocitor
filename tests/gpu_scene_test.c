#include <SDL3/SDL_main.h>
#include "flight.h"
#include "ai_scale.h"
#include "bc7_cache.h"
#include "texture.h"
#include "terrain_atlas.h"
#include "render_readback.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 0; \
} } while (0)

static const SDL_Color red = {240, 20, 10, 255}, green = {10, 230, 30, 255};

static int begin(SDL_Renderer *renderer, TvFlightCamera *camera)
{
    CHECK(SDL_SetRenderDrawColor(renderer, 3, 5, 80, 255) && SDL_RenderClear(renderer));
    CHECK(tv_gpu_scene_begin(camera->gpu, camera->width, camera->height));
    return 1;
}

static int pixel(SDL_Renderer *renderer, int x, int y, SDL_Color expected)
{
    unsigned char rgba[4];
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){x, y, 1, 1}, rgba, 4));
    if (rgba[0] != expected.r || rgba[1] != expected.g || rgba[2] != expected.b)
        fprintf(stderr, "Pixel %d,%d: got %u,%u,%u; expected %u,%u,%u\n",
                x, y, rgba[0], rgba[1], rgba[2], expected.r, expected.g, expected.b);
    CHECK(rgba[0] == expected.r && rgba[1] == expected.g && rgba[2] == expected.b);
    return 1;
}

static int quad(SDL_Renderer *renderer, const TvFlightCamera *camera,
                 SDL_Texture *texture, double left_depth, double right_depth, SDL_Color color)
{
    TvFlightVertex vertices[] = {
        {-left_depth * .4, -left_depth * .4, left_depth, 0, 1},
        {right_depth * .4, -right_depth * .4, right_depth, 1, 1},
        {right_depth * .4, right_depth * .4, right_depth, 1, 0},
        {-left_depth * .4, left_depth * .4, left_depth, 0, 0}
    };
    for (size_t i = 0; i < SDL_arraysize(vertices); ++i) {
        TvFlightVertex p = vertices[i];
        double right = p.x * cos(camera->roll) - p.y * sin(camera->roll);
        double up = p.x * sin(camera->roll) + p.y * cos(camera->roll);
        double forward = p.z * cos(camera->pitch) - up * sin(camera->pitch);
        vertices[i].x = camera->x + right * cos(camera->yaw) + forward * sin(camera->yaw);
        vertices[i].y = camera->y + up * cos(camera->pitch) + p.z * sin(camera->pitch);
        vertices[i].z = camera->z - right * sin(camera->yaw) + forward * cos(camera->yaw);
    }
    CHECK(tv_flight_perspective_polygon(renderer, texture, camera, vertices, 4, color));
    return 1;
}

static int check_frames_in_flight(SDL_Renderer *renderer, TvFlightCamera camera)
{
    /* A readback waits for the GPU, so only check pixels after several presents. */
    for (int frame = 0; frame < 6; ++frame) {
        CHECK(begin(renderer, &camera));
        CHECK(quad(renderer, &camera, NULL, 2, 2, frame % 2 ? green : red));
        CHECK(tv_gpu_scene_end(camera.gpu));
        if (frame == 5) CHECK(pixel(renderer, 128, 96, green));
        CHECK(SDL_RenderPresent(renderer));
    }
    return 1;
}

static int check_depth(SDL_Renderer *renderer, TvFlightCamera camera)
{
    unsigned char first[256 * 192 * 4], second[sizeof(first)];
    for (int order = 0; order < 2; ++order) {
        CHECK(begin(renderer, &camera));
        if (order) {
            CHECK(quad(renderer, &camera, NULL, 2, 2, green));
            CHECK(quad(renderer, &camera, NULL, 1, 4, red));
        } else {
            CHECK(quad(renderer, &camera, NULL, 1, 4, red));
            CHECK(quad(renderer, &camera, NULL, 2, 2, green));
        }
        CHECK(tv_gpu_scene_end(camera.gpu));
        CHECK(pixel(renderer, 108, 96, red) && pixel(renderer, 148, 96, green));
        CHECK(tv_render_read_rgba(renderer, NULL, order ? second : first, 256 * 4));
    }
    CHECK(!memcmp(first, second, sizeof(first)));
    puts("GPU depth: crossing planes are pixel-identical in both draw orders");
    return 1;
}

static SDL_Texture *strip_texture(SDL_Renderer *renderer, int masked)
{
    SDL_Surface *surface = SDL_CreateSurface(64, 1, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture;
    if (!surface) return NULL;
    for (int x = 0; x < 64; ++x) {
        unsigned char *p = (unsigned char *)surface->pixels + x * 4;
        p[0] = (unsigned char)(x + 80); p[1] = 50; p[2] = 100;
        p[3] = masked && x < 32 ? 0 : 255;
    }
    texture = tv_gpu_texture_from_surface(renderer, surface);
    SDL_DestroySurface(surface);
    if (texture && !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)) {
        SDL_DestroyTexture(texture); return NULL;
    }
    return texture;
}

static int check_perspective(SDL_Renderer *renderer, TvFlightCamera camera, SDL_Texture *strip)
{
    TvFlightProjection projection = tv_flight_projection(&camera);
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, strip, 1, 4, (SDL_Color){255, 255, 255, 255}));
    CHECK(tv_gpu_scene_end(camera.gpu));
    for (int x = 104; x < 154; x += 3) {
        double ndc = (x + .5 - camera.width / 2.0) / projection.focal;
        double t = (ndc + .4) / .8;
        double u = (t / 4) / (1 - t + t / 4);
        unsigned texel = (unsigned)floor(u * 64);
        CHECK(pixel(renderer, x, 96, (SDL_Color){(Uint8)(80 + texel), 50, 100, 255}));
    }
    puts("GPU perspective: sampled texels match analytic reciprocal-depth interpolation");
    return 1;
}

static int check_mask(SDL_Renderer *renderer, TvFlightCamera camera, SDL_Texture *masked)
{
    const TvOutdoorLight light = {0};
    camera.light = &light;
    for (int mode = 0; mode < 4; ++mode) {
        int order = mode % 2;
        CHECK(begin(renderer, &camera));
        if (mode >= 2)
            CHECK(tv_gpu_scene_ambient_occlusion(camera.gpu, (float)tv_flight_projection(&camera).focal));
        if (order) CHECK(quad(renderer, &camera, NULL, 3, 3, green));
        CHECK(quad(renderer, &camera, masked, 1, 1, (SDL_Color){255, 255, 255, 255}));
        if (!order) CHECK(quad(renderer, &camera, NULL, 3, 3, green));
        CHECK(tv_gpu_scene_end(camera.gpu));
        CHECK(pixel(renderer, 108, 96, green));
        unsigned char rgba[4];
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){148, 96, 1, 1}, rgba, 4));
        CHECK(rgba[0] >= 112 && rgba[0] < 144 && rgba[1] == 50 && rgba[2] == 100);
    }
    puts("GPU alpha: masked texels never occlude more distant geometry");
    return 1;
}

static int check_portal(SDL_Renderer *renderer, TvFlightCamera camera)
{
    const double plane[] = {0, 0, 1, 2};
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, NULL, 3, 3, green));
    camera.depth_plane = plane;
    CHECK(quad(renderer, &camera, NULL, 2, 2, (SDL_Color){0, 0, 0, 255}));
    CHECK(quad(renderer, &camera, NULL, 4, 4, red));
    camera.depth_plane = NULL;
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(pixel(renderer, 128, 96, red));
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, NULL, 1, 1, green));
    camera.depth_plane = plane;
    CHECK(quad(renderer, &camera, NULL, 4, 4, red));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(pixel(renderer, 128, 96, green));
    camera.depth_plane = NULL;
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, NULL, 2, 2, green));
    const double tilted[] = {-1.5, .25, 1, 1.6};
    camera.depth_plane = tilted;
    CHECK(quad(renderer, &camera, NULL, 4, 4, red));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(pixel(renderer, 108, 96, red) && pixel(renderer, 148, 96, green));
    puts("GPU portals: mouth layers share aperture depth; foreground still occludes");
    return 1;
}

static int check_clipping(SDL_Renderer *renderer, TvFlightCamera camera)
{
    TvFlightVertex triangle[] = {{-.3, -.3, -.1, 0, 0}, {.3, -.3, 1, 0, 0}, {0, .3, 1, 0, 0}};
    unsigned char pixels[256 * 192 * 4];
    size_t colored = 0;
    camera.near_clip = .002;
    camera.roll = .45;
    CHECK(begin(renderer, &camera));
    CHECK(tv_flight_polygon(renderer, NULL, &camera, triangle, 3, red));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(tv_render_read_rgba(renderer, NULL, pixels, 256 * 4));
    for (size_t i = 0; i < sizeof(pixels); i += 4) colored += pixels[i] == red.r;
    CHECK(colored > 100 && colored < 256 * 192);
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, NULL, .01, .01, green));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(pixel(renderer, 128, 96, green));
    camera.near_clip = 0;
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, NULL, .01, .01, red));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(pixel(renderer, 128, 96, (SDL_Color){3, 5, 80, 255}));
    puts("GPU clipping: banked near-plane crossing and close cinematic geometry");
    return 1;
}

static int check_composition(SDL_Renderer *renderer, TvFlightCamera camera)
{
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, NULL, 1, 1, red));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(pixel(renderer, 0, 0, (SDL_Color){3, 5, 80, 255}));
    CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255));
    CHECK(SDL_RenderFillRect(renderer, &(SDL_FRect){120, 88, 16, 16}));
    CHECK(pixel(renderer, 128, 96, (SDL_Color){255, 255, 255, 255}));
    /* Two views in one SDL command buffer exercise shared-target cycling. */
    CHECK(SDL_SetRenderViewport(renderer, &(SDL_Rect){0, 0, 128, 192}));
    camera.width = 128;
    CHECK(tv_gpu_scene_begin(camera.gpu, 128, 192));
    CHECK(quad(renderer, &camera, NULL, 1, 1, red));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(SDL_SetRenderViewport(renderer, &(SDL_Rect){128, 0, 128, 192}));
    CHECK(tv_gpu_scene_begin(camera.gpu, 128, 192));
    CHECK(quad(renderer, &camera, NULL, 1, 1, green));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(SDL_SetRenderViewport(renderer, NULL));
    CHECK(pixel(renderer, 64, 96, red) && pixel(renderer, 192, 96, green));
    camera.width = 256;
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, NULL, 4, 4, green));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(pixel(renderer, 128, 96, green));
    puts("GPU composition: sky, HUD, multiple viewports, resize and per-frame depth reset");
    return 1;
}

static int ao_capture(SDL_Renderer *renderer, TvFlightCamera camera, int enabled,
                       double depth, double separation, int protected, unsigned char *pixels)
{
    const TvOutdoorLight light = {0};
    const double aperture[] = {0, 0, 1, 1.0};
    camera.light = &light;
    CHECK(begin(renderer, &camera));
    if (enabled)
        CHECK(tv_gpu_scene_ambient_occlusion(camera.gpu, (float)tv_flight_projection(&camera).focal));
    if (protected == 3) camera.light = NULL;
    CHECK(quad(renderer, &camera, NULL, depth, depth, (SDL_Color){200, 200, 200, 255}));
    camera.light = &light;
    double scale = depth / 1.2;
    TvFlightVertex raised[] = {
        {-.12 * scale, -.3 * scale, depth - separation, 0, 0},
        {.12 * scale, -.3 * scale, depth - separation, 1, 0},
        {.12 * scale, .3 * scale, depth - separation, 1, 1},
        {-.12 * scale, .3 * scale, depth - separation, 0, 1}
    };
    if (protected == 1) camera.light = NULL;
    if (protected == 2) camera.depth_plane = aperture;
    CHECK(tv_flight_perspective_polygon(renderer, NULL, &camera, raised, 4,
                                       (SDL_Color){160, 160, 160, 255}));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(tv_render_read_rgba(renderer, NULL, pixels, camera.width * 4));
    return 1;
}

static int check_ao(SDL_Renderer *renderer, TvFlightCamera camera)
{
    unsigned char plain[256 * 192 * 4], shaded[sizeof(plain)], repeated[sizeof(plain)];
    CHECK(ao_capture(renderer, camera, 0, 1.2, .12, 0, plain));
    CHECK(ao_capture(renderer, camera, 1, 1.2, .12, 0, shaded));
    size_t darkened = 0;
    unsigned maximum = 0;
    for (size_t i = 0; i < sizeof(plain); i += 4) {
        CHECK(shaded[i] <= plain[i]);
        CHECK(shaded[i + 3] == plain[i + 3]);
        if (plain[i] == 3) CHECK(!memcmp(plain + i, shaded + i, 4));
        if (plain[i] == 160 && memcmp(plain + i, shaded + i, 4)) {
            fprintf(stderr, "AO foreground pixel %zu,%zu: %u -> %u\n",
                    i / 4 % 256, i / 4 / 256, plain[i], shaded[i]);
            CHECK(!memcmp(plain + i, shaded + i, 4));
        }
        unsigned difference = plain[i] - shaded[i];
        if (difference > maximum) maximum = difference;
        darkened += difference >= 2;
    }
    printf("GPU AO: %zu contact pixels darkened; maximum change %u/255\n", darkened, maximum);
    CHECK(darkened >= 20 && maximum >= 5 && maximum <= 77);
    CHECK(ao_capture(renderer, camera, 1, 1.2, .12, 0, repeated));
    CHECK(!memcmp(shaded, repeated, sizeof(shaded)));
    CHECK(pixel(renderer, 100, 96, (SDL_Color){200, 200, 200, 255}));
    CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255)
        && SDL_RenderFillRect(renderer, &(SDL_FRect){120, 88, 16, 16}));
    CHECK(pixel(renderer, 128, 96, (SDL_Color){255, 255, 255, 255}));
    for (int protected = 1; protected <= 3; ++protected) {
        CHECK(ao_capture(renderer, camera, 0, 1.2, .12, protected, plain));
        CHECK(ao_capture(renderer, camera, 1, 1.2, .12, protected, shaded));
        CHECK(!memcmp(plain, shaded, sizeof(plain)));
    }
    CHECK(ao_capture(renderer, camera, 0, 1.2, .4, 0, plain));
    CHECK(ao_capture(renderer, camera, 1, 1.2, .4, 0, shaded));
    CHECK(!memcmp(plain, shaded, sizeof(plain)));
    CHECK(ao_capture(renderer, camera, 0, 1.2, 0, 0, plain));
    CHECK(ao_capture(renderer, camera, 1, 1.2, 0, 0, shaded));
    CHECK(!memcmp(plain, shaded, sizeof(plain)));
    CHECK(ao_capture(renderer, camera, 0, 4.2, .12, 0, plain));
    CHECK(ao_capture(renderer, camera, 1, 4.2, .12, 0, shaded));
    CHECK(!memcmp(plain, shaded, sizeof(plain)));
    const TvOutdoorLight light = {0};
    camera.light = &light;
    camera.yaw = .7; camera.pitch = -.23; camera.roll = .4;
    for (int enabled = 0; enabled < 2; ++enabled) {
        CHECK(begin(renderer, &camera));
        if (enabled)
            CHECK(tv_gpu_scene_ambient_occlusion(camera.gpu, (float)tv_flight_projection(&camera).focal));
        CHECK(quad(renderer, &camera, NULL, .7, 1.3, green));
        CHECK(tv_gpu_scene_end(camera.gpu));
        CHECK(tv_render_read_rgba(renderer, NULL, enabled ? shaded : plain, 256 * 4));
    }
    CHECK(!memcmp(plain, shaded, sizeof(plain)));
    camera.width = 127; camera.height = 191;
    CHECK(SDL_SetRenderViewport(renderer, &(SDL_Rect){0, 0, 127, 191}));
    CHECK(begin(renderer, &camera));
    CHECK(tv_gpu_scene_ambient_occlusion(camera.gpu, (float)tv_flight_projection(&camera).focal));
    CHECK(quad(renderer, &camera, NULL, 1, 1, red));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(pixel(renderer, 63, 95, red));
    CHECK(SDL_SetRenderViewport(renderer, NULL));
    camera.width = 128; camera.height = 192;
    for (int view = 0; view < 2; ++view) {
        CHECK(SDL_SetRenderViewport(renderer, &(SDL_Rect){view * 128, 0, 128, 192}));
        CHECK(tv_gpu_scene_begin(camera.gpu, 128, 192));
        CHECK(tv_gpu_scene_ambient_occlusion(camera.gpu, (float)tv_flight_projection(&camera).focal));
        CHECK(quad(renderer, &camera, NULL, 1, 1, view ? green : red));
        CHECK(tv_gpu_scene_end(camera.gpu));
    }
    CHECK(SDL_SetRenderViewport(renderer, NULL));
    CHECK(pixel(renderer, 64, 96, red) && pixel(renderer, 192, 96, green));
    puts("GPU AO: stable contact shading; planar, distant, sky, HUD, unlit and portal pixels preserved; odd-size resize");
    return 1;
}

static int check_ao_corner(SDL_Renderer *renderer, TvFlightCamera camera)
{
    unsigned char plain[256 * 192 * 4], shaded[sizeof(plain)];
    const TvOutdoorLight light = {0};
    camera.light = &light;
    TvFlightVertex floor[] = {
        {-1, -.35, .4, 0, 0}, {1, -.35, .4, 0, 0},
        {1, -.35, 2.4, 0, 0}, {-1, -.35, 2.4, 0, 0}
    };
    TvFlightVertex wall[] = {
        {.25, -.35, .4, 0, 0}, {.25, .6, .4, 0, 0},
        {.25, .6, 2.4, 0, 0}, {.25, -.35, 2.4, 0, 0}
    };
    for (int corner = 0; corner < 2; ++corner) {
        for (int enabled = 0; enabled < 2; ++enabled) {
            CHECK(begin(renderer, &camera));
            if (enabled)
                CHECK(tv_gpu_scene_ambient_occlusion(camera.gpu, (float)tv_flight_projection(&camera).focal));
            CHECK(tv_flight_perspective_polygon(renderer, NULL, &camera, floor, 4,
                                               (SDL_Color){200, 200, 200, 255}));
            if (corner)
                CHECK(tv_flight_perspective_polygon(renderer, NULL, &camera, wall, 4,
                                                   (SDL_Color){160, 160, 160, 255}));
            CHECK(tv_gpu_scene_end(camera.gpu));
            CHECK(tv_render_read_rgba(renderer, NULL, enabled ? shaded : plain, 256 * 4));
        }
        if (!corner) CHECK(!memcmp(plain, shaded, sizeof(plain)));
        else {
            size_t ground_shaded = 0, wall_shaded = 0;
            for (size_t i = 0; i < sizeof(plain); i += 4) {
                CHECK(shaded[i] <= plain[i]);
                ground_shaded += plain[i] == 200 && shaded[i] + 2 <= plain[i];
                wall_shaded += plain[i] == 160 && shaded[i] + 2 <= plain[i];
            }
            printf("GPU AO corner: %zu floor pixels, %zu wall pixels darkened\n", ground_shaded, wall_shaded);
            CHECK(ground_shaded >= 20 && wall_shaded >= 20);
        }
    }
    return 1;
}

static int fog_capture(SDL_Renderer *renderer, TvFlightCamera camera, const TvGpuFog *fog,
                        double depth, int portal, unsigned char rgba[4])
{
    const double aperture[] = {0, 0, 1, .9};
    CHECK(begin(renderer, &camera));
    if (fog)
        CHECK(tv_gpu_scene_volumetric_fog(camera.gpu, (float)tv_flight_projection(&camera).focal, fog));
    if (portal) camera.depth_plane = aperture;
    if (depth > 0) CHECK(quad(renderer, &camera, NULL, depth, depth, (SDL_Color){200, 80, 30, 255}));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){camera.width / 2, camera.height / 2, 1, 1}, rgba, 4));
    return 1;
}

static int check_fog(SDL_Renderer *renderer, TvFlightCamera camera, SDL_Texture *masked)
{
    unsigned char rgba[4], near[4], high[4], first[4], translated[4];
    TvGpuFog fog = {
        .camera_density = {0, 0, 0, .4},
        .right_height = {1, 0, 0, -100}, .up_falloff = {0, 1, 0, 0},
        .forward_haze = {0, 0, 1, .25}, .color_distance = {.2, .4, .6, 8},
        .sky_variation = {1, 1, 1, 0}, .sun = {-.48, .8, .36, 0}
    };
    const unsigned char surface[] = {200, 80, 30};
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, rgba));
    double focal = tv_flight_projection(&camera).focal;
    double distance = 1.2 * sqrt(1 + .5 / (focal * focal));
    double transmittance = exp(-.5 * distance);
    for (int c = 0; c < 3; ++c) {
        int expected = (int)lround(surface[c] * transmittance + fog.color_distance[c] * 255 * (1 - transmittance));
        CHECK(abs((int)rgba[c] - expected) <= 1);
    }
    CHECK(rgba[3] == 255);
    CHECK(fog_capture(renderer, camera, &fog, .3, 0, near));
    CHECK(near[0] > rgba[0] && near[2] < rgba[2]);
    CHECK(fog_capture(renderer, camera, &fog, 0, 0, rgba));
    const unsigned char sky[] = {3, 5, 80};
    for (int c = 0; c < 3; ++c) {
        int expected = (int)lround(sky[c] * exp(-4) + fog.color_distance[c] * 255 * (1 - exp(-4)));
        CHECK(abs((int)rgba[c] - expected) <= 1);
    }
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 1, rgba));
    CHECK(!memcmp(rgba, surface, 3));
    fog.camera_density[3] = 0;
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, rgba));
    CHECK(!memcmp(rgba, surface, 3));
    CHECK(fog_capture(renderer, camera, NULL, 1.2, 0, rgba));
    CHECK(!memcmp(rgba, surface, 3));
    fog.camera_density[3] = .4;
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, masked, 1.2, 1.2, (SDL_Color){255, 255, 255, 255}));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){148, 96, 1, 1}, near, 4));
    CHECK(begin(renderer, &camera));
    CHECK(tv_gpu_scene_volumetric_fog(camera.gpu, (float)focal, &fog));
    CHECK(quad(renderer, &camera, masked, 1.2, 1.2, (SDL_Color){255, 255, 255, 255}));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){148, 96, 1, 1}, rgba, 4));
    double mask_distance = 1.2 * sqrt(1 + (20.5 * 20.5 + .25) / (focal * focal));
    for (int c = 0; c < 3; ++c) {
        int expected = (int)lround(near[c] * exp(-.5 * mask_distance)
            + fog.color_distance[c] * 255 * (1 - exp(-.5 * mask_distance)));
        CHECK(abs((int)rgba[c] - expected) <= 1);
    }
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){108, 96, 1, 1}, rgba, 4));
    for (int c = 0; c < 3; ++c) {
        int expected = (int)lround(sky[c] * exp(-4) + fog.color_distance[c] * 255 * (1 - exp(-4)));
        CHECK(abs((int)rgba[c] - expected) <= 1);
    }
    fog.up_falloff[3] = .65;
    fog.right_height[3] = 0;
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, near));
    fog.camera_density[1] = 4;
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, high));
    CHECK(high[0] > near[0] + 20);
    fog.camera_density[1] = -1;
    fog.forward_haze[1] = .8;
    fog.forward_haze[2] = .6;
    fog.up_falloff[1] = .6;
    fog.up_falloff[2] = -.8;
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, rgba));
    double optical_depth = 0, scattered[3] = {0}, transmission = 1;
    double view_x = .5 / focal, view_y = -.5 / focal;
    double view_length = sqrt(1 + view_x * view_x + view_y * view_y);
    double ray_y = (.6 * view_y + .8) / view_length;
    double step = distance / 4096;
    for (int i = 0; i < 4096; ++i) {
        double height = -1 + ray_y * (i + .5) * step;
        double extinction = .4 * (.25 + exp(fmax(-12, fmin(0, -height * .65))));
        double segment = exp(-extinction * step);
        double blend = fmax(0, fmin(1, (height + 1) / 4));
        double sky = .85 + .15 * blend * blend * (3 - 2 * blend);
        for (int c = 0; c < 3; ++c)
            scattered[c] += transmission * (1 - segment) * fog.color_distance[c] * sky;
        transmission *= segment;
        optical_depth += extinction * step;
    }
    for (int c = 0; c < 3; ++c) {
        int expected = (int)lround(surface[c] * exp(-optical_depth) + 255 * scattered[c]);
        CHECK(abs((int)rgba[c] - expected) <= 1);
    }
    fog.forward_haze[1] = 0; fog.forward_haze[2] = 1;
    fog.up_falloff[1] = 1; fog.up_falloff[2] = 0;
    fog.camera_density[1] = 0;
    fog.sky_variation[3] = .4;
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, first));
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, rgba));
    CHECK(!memcmp(rgba, first, 4));
    fog.camera_density[0] = 1.25;
    fog.camera_density[2] = .7;
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, translated));
    CHECK(memcmp(first, translated, 3));
    fog.camera_density[0] += 256;
    fog.camera_density[2] -= 256;
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, rgba));
    for (int c = 0; c < 3; ++c) CHECK(abs((int)rgba[c] - translated[c]) <= 1);
    fog.sun[3] = .2;
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, rgba));
    CHECK(rgba[0] >= translated[0] && rgba[2] > translated[2]);
    CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255)
        && SDL_RenderFillRect(renderer, &(SDL_FRect){120, 88, 16, 16}));
    CHECK(pixel(renderer, 128, 96, (SDL_Color){255, 255, 255, 255}));
    CHECK(!tv_gpu_scene_volumetric_fog(camera.gpu, (float)focal, &fog));
    CHECK(begin(renderer, &camera));
    CHECK(!tv_gpu_scene_volumetric_fog(camera.gpu, 0, &fog));
    CHECK(!tv_gpu_scene_volumetric_fog(camera.gpu, (float)focal, NULL));
    fog.camera_density[3] = NAN;
    CHECK(!tv_gpu_scene_volumetric_fog(camera.gpu, (float)focal, &fog));
    CHECK(tv_gpu_scene_end(camera.gpu));
    fog.camera_density[3] = .4;
    camera.width = 127; camera.height = 191;
    CHECK(SDL_SetRenderViewport(renderer, &(SDL_Rect){0, 0, 127, 191}));
    CHECK(fog_capture(renderer, camera, &fog, 1.2, 0, rgba));
    CHECK(rgba[0] < surface[0] && rgba[2] > surface[2]);
    CHECK(SDL_SetRenderViewport(renderer, NULL));
    camera.width = 128; camera.height = 192;
    for (int view = 0; view < 2; ++view) {
        CHECK(SDL_SetRenderViewport(renderer, &(SDL_Rect){view * 128, 0, 128, 192}));
        CHECK(tv_gpu_scene_begin(camera.gpu, 128, 192));
        CHECK(tv_gpu_scene_volumetric_fog(camera.gpu, (float)tv_flight_projection(&camera).focal, &fog));
        CHECK(tv_gpu_scene_ambient_occlusion(camera.gpu, (float)tv_flight_projection(&camera).focal));
        CHECK(quad(renderer, &camera, NULL, 1.2, 1.2, (SDL_Color){200, 80, 30, 255}));
        CHECK(tv_gpu_scene_end(camera.gpu));
    }
    CHECK(SDL_SetRenderViewport(renderer, NULL));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){64, 96, 1, 1}, rgba, 4));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){192, 96, 1, 1}, first, 4));
    CHECK(!memcmp(rgba, first, 4));
    puts("GPU fog: analytic Beer-Lambert extinction/scattering, ray termination, sky, height, spatial variation, "
         "world wrap, sun, zero density, reset, portal and HUD exclusion");
    return 1;
}

/* The particle quads follow the quad() helper: centred on the view axis at
   the given depth. */
static int particle_quad(SDL_Renderer *renderer, const TvFlightCamera *camera,
                          double depth, SDL_Color color)
{
    TvFlightVertex vertices[] = {
        {-depth * .2, -depth * .2, depth, 0, 1},
        {depth * .2, -depth * .2, depth, 1, 1},
        {depth * .2, depth * .2, depth, 1, 0},
        {-depth * .2, depth * .2, depth, 0, 0}
    };
    for (size_t i = 0; i < SDL_arraysize(vertices); ++i) {
        TvFlightVertex p = vertices[i];
        double right = p.x * cos(camera->roll) - p.y * sin(camera->roll);
        double up = p.x * sin(camera->roll) + p.y * cos(camera->roll);
        double forward = p.z * cos(camera->pitch) - up * sin(camera->pitch);
        vertices[i].x = camera->x + right * cos(camera->yaw) + forward * sin(camera->yaw);
        vertices[i].y = camera->y + up * cos(camera->pitch) + p.z * sin(camera->pitch);
        vertices[i].z = camera->z - right * sin(camera->yaw) + forward * cos(camera->yaw);
    }
    CHECK(tv_flight_particle_polygon(renderer, NULL, camera, vertices, 4, color));
    return 1;
}

static int check_particles(SDL_Renderer *renderer, TvFlightCamera camera)
{
    /* The same atmosphere as check_fog: density .4, the analytic centre
       transmittance exp(-.5 * distance). */
    TvGpuFog fog = {
        .camera_density = {0, 0, 0, .4},
        .right_height = {1, 0, 0, -100}, .up_falloff = {0, 1, 0, 0},
        .forward_haze = {0, 0, 1, .25}, .color_distance = {.2, .4, .6, 8},
        .sky_variation = {1, 1, 1, 0}, .sun = {-.48, .8, .36, 0}
    };
    const SDL_Color blue = {30, 60, 240, 255};
    const unsigned char green_rgb[3] = {green.r, green.g, green.b};
    double focal = tv_flight_projection(&camera).focal;
    /* The centre ray stays at height 0, so the extinction is .5 along it;
       the distance carries the half-pixel angular offset (the same model
       check_fog validates). */
    double distance = 2 * sqrt(1 + .5 / (focal * focal));
    double transmittance = exp(-.5 * distance);
    unsigned char fogged_center[4];
    CHECK(begin(renderer, &camera));
    CHECK(tv_gpu_scene_volumetric_fog(camera.gpu, (float)focal, &fog));
    CHECK(quad(renderer, &camera, NULL, 2, 2, green));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, fogged_center, 4));
    /* The particle draws after the fog into the composited target: its own
       colour, never the fog mix; the fogged quad shows around it. */
    CHECK(begin(renderer, &camera));
    CHECK(tv_gpu_scene_volumetric_fog(camera.gpu, (float)focal, &fog));
    CHECK(quad(renderer, &camera, NULL, 2, 2, green));
    CHECK(particle_quad(renderer, &camera, 1, blue));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(pixel(renderer, 128, 96, blue));
    for (int c = 0; c < 3; ++c) {
        int expected = (int)lround(green_rgb[c] * transmittance
            + fog.color_distance[c] * 255 * (1 - transmittance));
        CHECK(abs((int)fogged_center[c] - expected) <= 1);
    }
    /* A particle behind the geometry loses the depth test against the
       sampled scene depth and is discarded: the fogged quad shows. */
    CHECK(begin(renderer, &camera));
    CHECK(tv_gpu_scene_volumetric_fog(camera.gpu, (float)focal, &fog));
    CHECK(quad(renderer, &camera, NULL, 2, 2, green));
    CHECK(particle_quad(renderer, &camera, 3, blue));
    CHECK(tv_gpu_scene_end(camera.gpu));
    {
        unsigned char behind[4];
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, behind, 4));
        for (int c = 0; c < 3; ++c) CHECK(abs((int)behind[c] - (int)fogged_center[c]) <= 1);
    }
    puts("GPU particles: drawn after fog with pure colour, depth-tested against the scene");
    return 1;
}

static int check_bc7_atlas(SDL_Renderer *renderer, TvFlightCamera camera)
{
    if (!tv_gpu_supports_bc7(renderer)) {
        puts("GPU BC7: skipped (device does not expose BC7_RGBA_UNORM)");
        return 1;
    }
    SDL_Surface *left_tile = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    SDL_Surface *right_tile = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    TvBc7Image bc7_left = {0}, bc7_right = {0};
    SDL_Texture *atlas = NULL;
    unsigned char rgba[4];
    CHECK(left_tile && right_tile);
    CHECK(SDL_FillSurfaceRect(left_tile, NULL, SDL_MapSurfaceRGBA(left_tile, 220, 40, 20, 255)));
    CHECK(SDL_FillSurfaceRect(right_tile, NULL, SDL_MapSurfaceRGBA(right_tile, 20, 210, 40, 255)));
    CHECK(tv_bc7_encode_surface(left_tile, &bc7_left));
    CHECK(tv_bc7_encode_surface(right_tile, &bc7_right));
    {
        TvGpuBc7Region regions[2] = {
            {.x = 0, .y = 0, .width = 64, .height = 64, .blocks = bc7_left.blocks, .size = bc7_left.size},
            {.x = 64, .y = 0, .width = 64, .height = 64, .blocks = bc7_right.blocks, .size = bc7_right.size}
        };
        atlas = tv_gpu_texture_from_bc7_atlas(renderer, 128, 64, regions, 2);
    }
    SDL_DestroySurface(left_tile);
    SDL_DestroySurface(right_tile);
    tv_bc7_free(&bc7_left);
    tv_bc7_free(&bc7_right);
    CHECK(atlas != NULL);
    CHECK(begin(renderer, &camera));
    CHECK(quad(renderer, &camera, atlas, 1, 1, (SDL_Color){255, 255, 255, 255}));
    CHECK(tv_gpu_scene_end(camera.gpu));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){108, 96, 1, 1}, rgba, 4));
    CHECK(abs((int)rgba[0] - 220) <= 6 && abs((int)rgba[1] - 40) <= 6 && abs((int)rgba[2] - 20) <= 6);
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){148, 96, 1, 1}, rgba, 4));
    CHECK(abs((int)rgba[0] - 20) <= 6 && abs((int)rgba[1] - 210) <= 6 && abs((int)rgba[2] - 40) <= 6);
    SDL_DestroyTexture(atlas);
    puts("GPU BC7: multi-tile BC7_RGBA_UNORM atlas uploads and samples accurately");

    /* End-to-end terrain atlas test: single-tile orig_ and up_ BC7 .dds caching,
       no 16x fog-row duplication on GPU, and menu-toggle switching between both. */
    {
        char tmpdir[256], path[1024];
        TvTerrain *terrain = calloc(1, sizeof(*terrain));
        unsigned char *textures = calloc(2 * TV_TILE_SIZE * TV_TILE_SIZE, 1);
        TvTerrainAtlas *orig_atlas = NULL, *up_atlas = NULL;
        SDL_PathInfo info;
        snprintf(tmpdir, sizeof(tmpdir), "/tmp/velocitor-gpu-bc7-%llu",
                 (unsigned long long)SDL_GetPerformanceCounter());
        CHECK(SDL_CreateDirectory(tmpdir) && terrain && textures && tv_texture_init(tmpdir));
        terrain->textures = textures;
        terrain->texture_count = 2;
        strcpy(terrain->texture_names[0], "ART\\TILEA.RAW");
        strcpy(terrain->texture_names[1], "ART\\TILEB.RAW");
        /* Palette index 1 = red, index 2 = green. */
        terrain->palette[1 * 3 + 0] = 220; terrain->palette[1 * 3 + 1] = 30; terrain->palette[1 * 3 + 2] = 20;
        terrain->palette[2 * 3 + 0] = 20;  terrain->palette[2 * 3 + 1] = 210; terrain->palette[2 * 3 + 2] = 40;
        memset(textures, 1, TV_TILE_SIZE * TV_TILE_SIZE);
        memset(textures + TV_TILE_SIZE * TV_TILE_SIZE, 2, TV_TILE_SIZE * TV_TILE_SIZE);

        /* First load (orig_): encodes and caches single mipmapped 64x64 BC7 .dds tiles
           into one 2D_ARRAY GPU texture. */
        orig_atlas = tv_terrain_atlas(renderer, terrain, 1, 0);
        CHECK(orig_atlas && orig_atlas->array_texture && orig_atlas->array_layers == 2
              && orig_atlas->array_mips == 7 && orig_atlas->fog_levels == 1
              && orig_atlas->cell == TV_TILE_SIZE);
        /* A complete disk set is optional when no AI models are installed. */
        for (int i = 0; i < 2; ++i) {
            TvPoolEntry *tile = tv_pool_open(terrain->texture_names[i], 0, TV_TILE,
                textures + i * 4096, 4096, terrain->palette, 64);
            snprintf(path, sizeof(path), "%s/textures-cache/%s.dds", tmpdir, tv_pool_key(tile));
            if (orig_atlas->normal_array && orig_atlas->height_array && orig_atlas->roughness_array)
                CHECK(SDL_GetPathInfo(path, &info) && info.size == (Sint64)(148 + tv_bc7_total_size(64, 64, 7)));
            tv_pool_close(tile);
        }

        /* 1) Render tile 1 via TvFlightBatch (DRAW_POLYGON_ARRAY path, used by caves/F9-off). */
        {
            TvFlightBatch batch = {0};
            TvFlightVertex tri[3] = {
                {-1, -1, 1, 0, 0}, {1, -1, 1, 1, 0}, {0, 1, 1, .5f, 1}
            };
            CHECK(begin(renderer, &camera));
            CHECK(tv_flight_batch_init_terrain(&batch, renderer, orig_atlas));
            CHECK(tv_flight_fog_atlas_polygon(&batch, 1, &camera, tri));
            CHECK(tv_flight_batch_flush(&batch));
            CHECK(tv_gpu_scene_end(camera.gpu));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, rgba, 4));
            CHECK(abs((int)rgba[0] - 20) <= 6 && abs((int)rgba[1] - 210) <= 6 && abs((int)rgba[2] - 40) <= 6);
        }
        /* 2) Render tile 0 via GPU terrain vertex buffer (DRAW_TERRAIN_ARRAY path). */
        {
            TvGpuTerrainVertex verts[3] = {
                {{-1, -1, 1}, {0, 0, 0}, {255, 255, 255, 255}},
                {{1, -1, 1}, {1, 0, 0}, {255, 255, 255, 255}},
                {{0, 1, 1}, {.5f, 1, 0}, {255, 255, 255, 255}}
            };
            TvFlightProjection proj = tv_flight_projection(&camera);
            TvGpuTerrainCamera gpu_cam = {
                {0, 0, 0, .15f}, {0, 1, 0, 1}, {0, 1, (float)proj.focal, 0},
                {(float)proj.width, (float)proj.height, 0, 0}
            };
            CHECK(tv_gpu_scene_terrain_upload(camera.gpu, verts, 3));
            CHECK(begin(renderer, &camera));
            CHECK(tv_gpu_scene_terrain_camera(camera.gpu, &gpu_cam));
            CHECK(tv_gpu_scene_terrain_tile_array(camera.gpu, orig_atlas->array_texture, 0, 3));
            CHECK(tv_gpu_scene_end(camera.gpu));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, rgba, 4));
            CHECK(abs((int)rgba[0] - 220) <= 6 && abs((int)rgba[1] - 30) <= 6 && abs((int)rgba[2] - 20) <= 6);
            tv_gpu_scene_terrain_clear(camera.gpu);
        }
        tv_terrain_atlas_free(orig_atlas);

        /* Pre-populate cached 64x64 orig_ PBR maps (normal, roughness, height)
           and verify tv_terrain_atlas loads all 3 2D_ARRAYs and shades with them. */
        {
            SDL_Surface *nsurf = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
            SDL_Surface *rsurf = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
            SDL_Surface *hsurf = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
            TvBc7Image nimg = {0}, rimg = {0}, himg = {0};
            unsigned char base_rgba[4], pbr_rgba[4];
            CHECK(nsurf && rsurf && hsurf);
            /* Normal tilted toward camera/sun, glossy roughness (0.15), mid height. */
            CHECK(SDL_FillSurfaceRect(nsurf, NULL, SDL_MapSurfaceRGBA(nsurf, 128, 128, 255, 255)));
            CHECK(SDL_FillSurfaceRect(rsurf, NULL, SDL_MapSurfaceRGBA(rsurf, 38, 38, 38, 255)));
            CHECK(SDL_FillSurfaceRect(hsurf, NULL, SDL_MapSurfaceRGBA(hsurf, 192, 192, 192, 255)));
            CHECK(tv_bc7_encode_surface_normal_mips(nsurf, &nimg));
            CHECK(tv_bc7_encode_surface_linear_mips(rsurf, &rimg));
            CHECK(tv_bc7_encode_surface_linear_mips(hsurf, &himg));
            for (int i = 0; i < 2; ++i) {
                TvPoolEntry *tile = tv_pool_open(terrain->texture_names[i], 0, TV_TILE,
                    textures + i * 4096, 4096, terrain->palette, 64);
                TvBc7Image color = {0};
                SDL_Surface *surface = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
                unsigned char *rgb = terrain->palette + (i + 1) * 3;
                CHECK(surface && SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, rgb[0], rgb[1], rgb[2], 255)));
                CHECK(tv_bc7_encode_surface_mips(surface, &color));
                tv_pool_put(tile, 0, &color);
                tv_pool_put(tile, 1, &nimg);
                tv_pool_put(tile, 2, &rimg);
                tv_pool_put(tile, 3, &himg);
                tv_bc7_free(&color);
                SDL_DestroySurface(surface);
                tv_pool_close(tile);
            }
            SDL_DestroySurface(nsurf); SDL_DestroySurface(rsurf); SDL_DestroySurface(hsurf);
            tv_bc7_free(&nimg); tv_bc7_free(&rimg); tv_bc7_free(&himg);

            orig_atlas = tv_terrain_atlas(renderer, terrain, 1, 0);
            CHECK(orig_atlas && orig_atlas->array_texture
                  && orig_atlas->normal_array && orig_atlas->roughness_array
                  && orig_atlas->height_array);

            TvGpuTerrainVertex verts[3] = {
                {{-1, -1, 1}, {0, 0, 0}, {160, 160, 160, 255}},
                {{1, -1, 1}, {1, 0, 0}, {160, 160, 160, 255}},
                {{0, 1, 1}, {.5f, 1, 0}, {160, 160, 160, 255}}
            };
            TvFlightProjection proj = tv_flight_projection(&camera);
            TvGpuTerrainCamera gpu_cam = {
                {0, 0, 0, .15f}, {0, 1, 0, 1}, {0, 1, (float)proj.focal, 0},
                {(float)proj.width, (float)proj.height, 0, 0}
            };
            CHECK(tv_gpu_scene_terrain_upload(camera.gpu, verts, 3));
            /* Baseline without PBR */
            CHECK(begin(renderer, &camera));
            CHECK(tv_gpu_scene_terrain_camera(camera.gpu, &gpu_cam));
            CHECK(tv_gpu_scene_terrain_tile_array(camera.gpu, orig_atlas->array_texture, 0, 3));
            CHECK(tv_gpu_scene_end(camera.gpu));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, base_rgba, 4));
            /* With PBR maps + sun aligned along -Z (direct specular highlight) */
            {
                TvGpuPbrMaps maps = {
                    orig_atlas->normal_array,
                    orig_atlas->roughness_array,
                    orig_atlas->height_array
                };
                TvGpuPbrLight pbr_light = {
                    .sun_view = {0.f, 0.f, -1.f, 0.6f},
                    .up_view = {0.f, 1.f, 0.f, 1.f},
                    .sky_color = {0.8f, 0.85f, 1.f, 1.f},
                    .ground_color = {0.3f, 0.3f, 0.3f, 0.f}
                };
                CHECK(begin(renderer, &camera));
                CHECK(tv_gpu_scene_terrain_camera(camera.gpu, &gpu_cam));
                CHECK(tv_gpu_scene_pbr(camera.gpu, &maps, &pbr_light));
                CHECK(tv_gpu_scene_terrain_tile_array(camera.gpu, orig_atlas->array_texture, 0, 3));
                CHECK(tv_gpu_scene_end(camera.gpu));
                CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, pbr_rgba, 4));
            }
            /* Direct specular highlight from low roughness must visibly brighten green/blue. */
            CHECK(pbr_rgba[1] > base_rgba[1] + 20 && pbr_rgba[2] > base_rgba[2] + 20);

            /* Smooth terrain normal + mountain shadow (sun_vis=0 vs sun_vis=1) + dynamic point light. */
            {
                TvGpuTerrainVertex lit_verts[3] = {
                    {{-1, -1, 1}, {0, 0, 0}, {255, 255, 255, 255}, {0, 0, -1, 1.0f}},
                    {{1, -1, 1}, {1, 0, 0}, {255, 255, 255, 255}, {0, 0, -1, 1.0f}},
                    {{0, 1, 1}, {.5f, 1, 0}, {255, 255, 255, 255}, {0, 0, -1, 1.0f}}
                };
                TvGpuTerrainVertex sh_verts[3] = {
                    {{-1, -1, 1}, {0, 0, 0}, {255, 255, 255, 255}, {0, 0, -1, 0.0f}},
                    {{1, -1, 1}, {1, 0, 0}, {255, 255, 255, 255}, {0, 0, -1, 0.0f}},
                    {{0, 1, 1}, {.5f, 1, 0}, {255, 255, 255, 255}, {0, 0, -1, 0.0f}}
                };
                TvGpuPbrMaps no_maps = {NULL, NULL, NULL};
                TvGpuPbrLight sun_light = {
                    .sun_view = {0.f, 0.f, -1.f, 0.35f},
                    .up_view = {0.f, 1.f, 0.f, 1.f},
                    .sky_color = {0.9f, 0.92f, 1.f, 1.f},
                    .ground_color = {0.55f, 0.55f, 0.55f, 0.f}
                };
                unsigned char sunlit_px[4], shadow_px[4], dyn_px[4];
                CHECK(tv_gpu_scene_terrain_upload(camera.gpu, lit_verts, 3));
                CHECK(begin(renderer, &camera));
                CHECK(tv_gpu_scene_terrain_camera(camera.gpu, &gpu_cam));
                CHECK(tv_gpu_scene_pbr(camera.gpu, &no_maps, &sun_light));
                CHECK(tv_gpu_scene_terrain_tile_array(camera.gpu, orig_atlas->array_texture, 0, 3));
                CHECK(tv_gpu_scene_end(camera.gpu));
                CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, sunlit_px, 4));

                CHECK(tv_gpu_scene_terrain_upload(camera.gpu, sh_verts, 3));
                CHECK(begin(renderer, &camera));
                CHECK(tv_gpu_scene_terrain_camera(camera.gpu, &gpu_cam));
                CHECK(tv_gpu_scene_pbr(camera.gpu, &no_maps, &sun_light));
                CHECK(tv_gpu_scene_terrain_tile_array(camera.gpu, orig_atlas->array_texture, 0, 3));
                CHECK(tv_gpu_scene_end(camera.gpu));
                CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, shadow_px, 4));
                /* Mountain shadow visibly darkens sunlit tile while keeping sky ambient. */
                CHECK(shadow_px[0] + 30 < sunlit_px[0] && shadow_px[0] > 40);

                /* Dynamic warm explosion light in front of shadowed red tile visibly brightens it. */
                TvGpuPointLight dyn = {{0.f, 0.f, 0.5f, 4.f}, {1.0f, 0.55f, 0.2f, 2.5f}};
                CHECK(begin(renderer, &camera));
                CHECK(tv_gpu_scene_terrain_camera(camera.gpu, &gpu_cam));
                CHECK(tv_gpu_scene_pbr(camera.gpu, &no_maps, &sun_light));
                CHECK(tv_gpu_scene_lights(camera.gpu, &dyn, 1));
                CHECK(tv_gpu_scene_terrain_tile_array(camera.gpu, orig_atlas->array_texture, 0, 3));
                CHECK(tv_gpu_scene_end(camera.gpu));
                CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, dyn_px, 4));
                CHECK(dyn_px[0] > shadow_px[0] + 40);
            }
            tv_gpu_scene_terrain_clear(camera.gpu);
            tv_terrain_atlas_free(orig_atlas);
        }

        /* Pre-populate mipmapped 256x256 up_ BC7 cache tiles (distinct blue colour) and verify
           ai_textures=1 loads them directly as a 9-mip 2D_ARRAY without ncnn inference. */
        {
            SDL_Surface *up_surf = SDL_CreateSurface(256, 256, SDL_PIXELFORMAT_RGBA32);
            TvBc7Image up_img = {0};
            CHECK(up_surf && SDL_FillSurfaceRect(up_surf, NULL, SDL_MapSurfaceRGBA(up_surf, 30, 80, 230, 255)));
            CHECK(tv_bc7_encode_surface_mips(up_surf, &up_img));
            CHECK(up_img.mip_levels == 9);
            for (int i = 0; i < 2; ++i) {
                TvPoolEntry *tile = tv_pool_open(terrain->texture_names[i], 1, TV_TILE,
                    textures + i * 4096, 4096, terrain->palette, 256);
                for (int map = 0; map < 4; ++map) tv_pool_put(tile, map, &up_img);
                tv_pool_close(tile);
            }
            SDL_DestroySurface(up_surf);
            tv_bc7_free(&up_img);
        }
        up_atlas = tv_terrain_atlas(renderer, terrain, 1, 1);
        TvTerrainAtlas *again = tv_terrain_atlas(renderer, terrain, 1, 1);
        CHECK(again && again == up_atlas);
        tv_terrain_atlas_free(again);
        CHECK(up_atlas && up_atlas->array_texture && up_atlas->array_layers == 2
              && up_atlas->array_mips == 9 && up_atlas->fog_levels == 1
              && up_atlas->cell == TV_TILE_SIZE * 4
              && up_atlas->normal_array && up_atlas->roughness_array
              && up_atlas->height_array);
        {
            TvFlightBatch batch = {0};
            TvFlightVertex tri[3] = {
                {-1, -1, 1, 0, 0}, {1, -1, 1, 1, 0}, {0, 1, 1, .5f, 1}
            };
            CHECK(begin(renderer, &camera));
            CHECK(tv_flight_batch_init_terrain(&batch, renderer, up_atlas));
            CHECK(tv_flight_fog_atlas_polygon(&batch, 1, &camera, tri));
            CHECK(tv_flight_batch_flush(&batch));
            CHECK(tv_gpu_scene_end(camera.gpu));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, rgba, 4));
            CHECK(abs((int)rgba[0] - 30) <= 6 && abs((int)rgba[1] - 80) <= 6 && abs((int)rgba[2] - 230) <= 6);
        }
        tv_terrain_atlas_free(up_atlas);

        /* Pre-populate mipmapped 512x512 ultra_ BC7 cache tiles (distinct green colour) and
           verify ai_textures=2 loads them separately as a 10-mip 2D_ARRAY + PBR arrays. */
        {
            SDL_Surface *ultra_src = SDL_CreateSurface(1024, 1024, SDL_PIXELFORMAT_RGBA32);
            SDL_Surface *ultra_512 = NULL;
            TvBc7Image ultra_img = {0};
            TvTerrainAtlas *ultra_atlas = NULL;
            CHECK(ultra_src && SDL_FillSurfaceRect(ultra_src, NULL, SDL_MapSurfaceRGBA(ultra_src, 40, 210, 70, 255)));
            ultra_512 = tv_ai_scale_downsample_half(ultra_src);
            CHECK(ultra_512 && ultra_512->w == 512 && ultra_512->h == 512);
            CHECK(tv_bc7_encode_surface_mips(ultra_512, &ultra_img));
            CHECK(ultra_img.mip_levels == 10);
            for (int i = 0; i < 2; ++i) {
                TvPoolEntry *tile = tv_pool_open(terrain->texture_names[i], 2, TV_TILE,
                    textures + i * 4096, 4096, terrain->palette, 512);
                for (int map = 0; map < 4; ++map) tv_pool_put(tile, map, &ultra_img);
                tv_pool_close(tile);
            }
            SDL_DestroySurface(ultra_512);
            SDL_DestroySurface(ultra_src);
            tv_bc7_free(&ultra_img);

            ultra_atlas = tv_terrain_atlas(renderer, terrain, 1, 2);
            CHECK(ultra_atlas && ultra_atlas->array_texture && ultra_atlas->array_layers == 2
                  && ultra_atlas->array_mips == 10 && ultra_atlas->fog_levels == 1
                  && ultra_atlas->cell == TV_TILE_SIZE * 8
                  && ultra_atlas->normal_array && ultra_atlas->roughness_array
                  && ultra_atlas->height_array);
            {
                TvFlightBatch batch = {0};
                TvFlightVertex tri[3] = {
                    {-1, -1, 1, 0, 0}, {1, -1, 1, 1, 0}, {0, 1, 1, .5f, 1}
                };
                CHECK(begin(renderer, &camera));
                CHECK(tv_flight_batch_init_terrain(&batch, renderer, ultra_atlas));
                CHECK(tv_flight_fog_atlas_polygon(&batch, 1, &camera, tri));
                CHECK(tv_flight_batch_flush(&batch));
                CHECK(tv_gpu_scene_end(camera.gpu));
                CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, rgba, 4));
                CHECK(abs((int)rgba[0] - 40) <= 6 && abs((int)rgba[1] - 210) <= 6 && abs((int)rgba[2] - 70) <= 6);
            }
            tv_terrain_atlas_free(ultra_atlas);
        }

        tv_texture_shutdown();
        const char *tiers[] = {"original", "high", "ultra"};
        for (int i = 0; i < 3; ++i) {
            snprintf(path, sizeof(path), "%s/textures-cache/schema_v1/%s", tmpdir, tiers[i]);
            int count = 0;
            char **files = SDL_GlobDirectory(path, "*.dds", 0, &count);
            CHECK(count == 8);
            for (int j = 0; j < count; ++j) {
                char file[1024];
                snprintf(file, sizeof file, "%s/%s", path, files[j]);
                SDL_RemovePath(file);
            }
            SDL_free(files);
            SDL_RemovePath(path);
        }
        snprintf(path, sizeof(path), "%s/textures-cache/schema_v1", tmpdir); SDL_RemovePath(path);
        snprintf(path, sizeof(path), "%s/textures-cache", tmpdir); SDL_RemovePath(path);
        SDL_RemovePath(tmpdir);
        free(textures);
        free(terrain);
        puts("GPU BC7 2D_ARRAY terrain & PBR: orig_ (64x64, 7 mips) and up_ (256x256, 9 mips) render with PBR maps");
    }

    /* Option 1+ Hybrid Raytracing: dynamic sun shadows, SSR + heightfield fallback
       reflections, 1-bounce emissive GI, and cave/tunnel modes (Off / Medium / High). */
    {
        SDL_Surface *s_grey = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA32);
        SDL_Surface *s_white = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA32);
        SDL_Surface *s_cyan = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA32);
        CHECK(s_grey && s_white && s_cyan);
        SDL_FillSurfaceRect(s_grey, NULL, SDL_MapSurfaceRGBA(s_grey, 200, 200, 200, 255));
        SDL_FillSurfaceRect(s_white, NULL, SDL_MapSurfaceRGBA(s_white, 220, 220, 220, 255));
        SDL_FillSurfaceRect(s_cyan, NULL, SDL_MapSurfaceRGBA(s_cyan, 30, 235, 255, 255));
        SDL_Texture *grey = tv_gpu_texture_from_surface(renderer, s_grey);
        SDL_Texture *white_tex = tv_gpu_texture_from_surface(renderer, s_white);
        SDL_Texture *cyan = tv_gpu_texture_from_surface(renderer, s_cyan);
        SDL_DestroySurface(s_grey);
        SDL_DestroySurface(s_white);
        SDL_DestroySurface(s_cyan);
        TvFlightProjection proj = tv_flight_projection(&camera);
        TvOutdoorLight light = {.sky = {0.85, 0.90, 1.0}, .ground = {0.35, 0.35, 0.40},
                                .sunlight = 0.9, .enabled = 1};
        TvFlightCamera rt_cam = camera;
        rt_cam.y = 1.5;
        rt_cam.light = &light;
        CHECK(grey && white_tex && cyan);
        /* RGBA textures default to alpha blending, but these fixtures are solid. */
        CHECK(SDL_SetTextureBlendMode(grey, SDL_BLENDMODE_NONE));
        CHECK(SDL_SetTextureBlendMode(white_tex, SDL_BLENDMODE_NONE));
        CHECK(SDL_SetTextureBlendMode(cyan, SDL_BLENDMODE_NONE));

        /* 1. Dynamic Sun Shadow Map: elevated occluder casts shadow onto left floor,
           leaving right floor sunlit (Medium & High vs Off). */
        {
            TvFlightVertex floor_quad[4] = {
                {-5, 0, 2.5, 0, 0}, {5, 0, 2.5, 1, 0},
                {5, 0, 9.5, 1, 1}, {-5, 0, 9.5, 0, 1}
            };
            TvFlightVertex occluder[4] = {
                {-3.8, 1.25, 4.8, 0, 0}, {-0.2, 1.25, 4.8, 1, 0},
                {-0.2, 1.25, 7.2, 1, 1}, {-3.8, 1.25, 7.2, 0, 1}
            };
            TvGpuPbrLight pbr_light = {
                .sun_view = {0.f, 1.f, 0.f, 0.9f},
                .up_view = {0.f, 1.f, 0.f, 1.f},
                .sky_color = {0.85f, 0.90f, 1.f, 1.f},
                .ground_color = {0.35f, 0.35f, 0.40f, 0.f}
            };
            TvGpuHybridRt rt = {
                .quality = 1, .space_mode = 0, .focal = (float)proj.focal,
                .camera_pos = {0.f, 1.5f, 0.f},
                .right = {1.f, 0.f, 0.f}, .up = {0.f, 1.f, 0.f}, .forward = {0.f, 0.f, 1.f},
                .sun_world = {0.f, 1.f, 0.f}, .sun_weight = 0.9f,
                .sky_horizon = {0.7f, 0.8f, 0.95f}, .sky_zenith = {0.35f, 0.55f, 0.95f},
                .ground_tint = {0.35f, 0.35f, 0.40f}
            };
            /* Floor points (-1.5, 0, 6) and (+1.5, 0, 6) project to screen X = 128 +/- 1.5*focal/6,
               Y = 96 + 1.5*focal/6. */
            int px_dx = (int)(1.5 * proj.focal / 6.0);
            int px_y = 96 + (int)(1.5 * proj.focal / 6.0);
            SDL_Rect left_pt = {128 - px_dx, px_y, 1, 1};
            SDL_Rect right_pt = {128 + px_dx, px_y, 1, 1};
            unsigned char off_l[4], off_r[4], med_l[4], med_r[4], hi_l[4], hi_r[4];

            /* OFF: no dynamic shadow */
            CHECK(begin(renderer, &rt_cam));
            CHECK(tv_gpu_scene_pbr(rt_cam.gpu, NULL, &pbr_light));
            CHECK(tv_flight_polygon(renderer, white_tex, &rt_cam, floor_quad, 4, (SDL_Color){220, 220, 220, 255}));
            CHECK(tv_flight_polygon(renderer, white_tex, &rt_cam, occluder, 4, (SDL_Color){220, 220, 220, 255}));
            CHECK(tv_gpu_scene_end(rt_cam.gpu));
            CHECK(tv_render_read_rgba(renderer, &left_pt, off_l, 4));
            CHECK(tv_render_read_rgba(renderer, &right_pt, off_r, 4));
            CHECK(abs((int)off_l[0] - (int)off_r[0]) <= 3);

            /* MEDIUM: left shadowed, right sunlit */
            rt.quality = 1;
            CHECK(begin(renderer, &rt_cam));
            CHECK(tv_gpu_scene_pbr(rt_cam.gpu, NULL, &pbr_light));
            CHECK(tv_gpu_scene_hybrid_rt(rt_cam.gpu, &rt));
            CHECK(tv_flight_polygon(renderer, white_tex, &rt_cam, floor_quad, 4, (SDL_Color){220, 220, 220, 255}));
            CHECK(tv_flight_polygon(renderer, white_tex, &rt_cam, occluder, 4, (SDL_Color){220, 220, 220, 255}));
            CHECK(tv_gpu_scene_end(rt_cam.gpu));
            CHECK(tv_render_read_rgba(renderer, &left_pt, med_l, 4));
            CHECK(tv_render_read_rgba(renderer, &right_pt, med_r, 4));
            CHECK(med_l[0] + 25 < med_r[0]);

            /* HIGH: left shadowed, right sunlit */
            rt.quality = 2;
            CHECK(begin(renderer, &rt_cam));
            CHECK(tv_gpu_scene_pbr(rt_cam.gpu, NULL, &pbr_light));
            CHECK(tv_gpu_scene_hybrid_rt(rt_cam.gpu, &rt));
            CHECK(tv_flight_polygon(renderer, white_tex, &rt_cam, floor_quad, 4, (SDL_Color){220, 220, 220, 255}));
            CHECK(tv_flight_polygon(renderer, white_tex, &rt_cam, occluder, 4, (SDL_Color){220, 220, 220, 255}));
            CHECK(tv_gpu_scene_end(rt_cam.gpu));
            CHECK(tv_render_read_rgba(renderer, &left_pt, hi_l, 4));
            CHECK(tv_render_read_rgba(renderer, &right_pt, hi_r, 4));
            CHECK(hi_l[0] + 25 < hi_r[0]);

            /* Shadow-only caster (used for player ship in 1st & 3rd person): casts
               shadow onto floor while staying invisible in the visible scene pass. */
            {
                TvGpuVertex sh_quad[4] = {
                    {.position = {0, 0, 0, 1}, .view_position = {-3.8f, -0.25f, 4.8f, 1.f}},
                    {.position = {0, 0, 0, 1}, .view_position = {-0.2f, -0.25f, 4.8f, 1.f}},
                    {.position = {0, 0, 0, 1}, .view_position = {-0.2f, -0.25f, 7.2f, 1.f}},
                    {.position = {0, 0, 0, 1}, .view_position = {-3.8f, -0.25f, 7.2f, 1.f}}
                };
                unsigned char sh_l[4], sh_r[4];
                CHECK(begin(renderer, &rt_cam));
                CHECK(tv_gpu_scene_pbr(rt_cam.gpu, NULL, &pbr_light));
                CHECK(tv_gpu_scene_hybrid_rt(rt_cam.gpu, &rt));
                CHECK(tv_flight_polygon(renderer, white_tex, &rt_cam, floor_quad, 4, (SDL_Color){220, 220, 220, 255}));
                CHECK(tv_gpu_scene_shadow_polygon(rt_cam.gpu, NULL, sh_quad, 4));
                CHECK(tv_gpu_scene_end(rt_cam.gpu));
                CHECK(tv_render_read_rgba(renderer, &left_pt, sh_l, 4));
                CHECK(tv_render_read_rgba(renderer, &right_pt, sh_r, 4));
                CHECK(sh_l[0] + 25 < sh_r[0]);
            }
        }

        /* 2. Screen-Space Reflection (SSR): dark smooth floor reflects bright cyan wall. */
        {
            TvFlightVertex floor_quad[4] = {
                {-5, 0, 1.5, 0, 0}, {5, 0, 1.5, 1, 0},
                {5, 0, 6.0, 1, 1}, {-5, 0, 6.0, 0, 1}
            };
            TvFlightVertex cyan_wall[4] = {
                {-4, 0, 5.5, 0, 0}, {4, 0, 5.5, 1, 0},
                {4, 3.5, 5.5, 1, 1}, {-4, 3.5, 5.5, 0, 1}
            };
            TvGpuPbrLight pbr_light = {
                .sun_view = {0.f, 1.f, 0.f, 0.2f},
                .up_view = {0.f, 1.f, 0.f, 1.f},
                .sky_color = {0.05f, 0.05f, 0.05f, 1.f},
                .ground_color = {0.05f, 0.05f, 0.05f, 0.f}
            };
            TvGpuHybridRt rt = {
                .quality = 2, .space_mode = 0, .focal = (float)proj.focal,
                .camera_pos = {0.f, 1.0f, 0.f},
                .right = {1.f, 0.f, 0.f}, .up = {0.f, 1.f, 0.f}, .forward = {0.f, 0.f, 1.f},
                .sun_world = {0.f, 1.f, 0.f}, .sun_weight = 0.0f,
                .sky_horizon = {0.0f, 0.0f, 0.0f}, .sky_zenith = {0.0f, 0.0f, 0.0f},
                .ground_tint = {0.0f, 0.0f, 0.0f}
            };
            TvFlightCamera ssr_cam = rt_cam;
            ssr_cam.y = 1.0;
            /* Sample floor pixel at (0, 0, 3.2) looking at grazing angle toward cyan wall. */
            int fy = 96 + (int)(1.0 * proj.focal / 3.2);
            SDL_Rect floor_pt = {128, fy, 1, 1};
            unsigned char off_px[4], ssr_px[4];

            CHECK(begin(renderer, &ssr_cam));
            CHECK(tv_gpu_scene_pbr(ssr_cam.gpu, NULL, &pbr_light));
            CHECK(tv_flight_polygon(renderer, grey, &ssr_cam, floor_quad, 4, (SDL_Color){45, 45, 45, 255}));
            CHECK(tv_flight_polygon(renderer, cyan, &ssr_cam, cyan_wall, 4, (SDL_Color){255, 255, 255, 255}));
            CHECK(tv_gpu_scene_end(ssr_cam.gpu));
            CHECK(tv_render_read_rgba(renderer, &floor_pt, off_px, 4));

            CHECK(begin(renderer, &ssr_cam));
            CHECK(tv_gpu_scene_pbr(ssr_cam.gpu, NULL, &pbr_light));
            CHECK(tv_gpu_scene_hybrid_rt(ssr_cam.gpu, &rt));
            CHECK(tv_flight_polygon(renderer, grey, &ssr_cam, floor_quad, 4, (SDL_Color){45, 45, 45, 255}));
            CHECK(tv_flight_polygon(renderer, cyan, &ssr_cam, cyan_wall, 4, (SDL_Color){255, 255, 255, 255}));
            CHECK(tv_gpu_scene_end(ssr_cam.gpu));
            CHECK(tv_render_read_rgba(renderer, &floor_pt, ssr_px, 4));
            /* Reflected cyan wall visibly adds cyan/blue radiance onto the dark floor. */
            CHECK(ssr_px[2] > off_px[2] + 15 && ssr_px[1] > off_px[1] + 12);
        }

        /* A translucent tint still blends over opaque geometry in the RT pass. */
        {
            TvFlightCamera unlit = camera;
            unlit.light = NULL;
            TvGpuHybridRt rt = {
                .quality = 2, .focal = (float)proj.focal,
                .right = {1, 0, 0}, .up = {0, 1, 0}, .forward = {0, 0, 1}, .sun_world = {0, 1, 0}
            };
            unsigned char rgba[4];
            CHECK(begin(renderer, &unlit));
            CHECK(tv_gpu_scene_hybrid_rt(unlit.gpu, &rt));
            CHECK(quad(renderer, &unlit, white_tex, 3, 3, (SDL_Color){255, 0, 0, 255}));
            CHECK(quad(renderer, &unlit, grey, 2, 2, (SDL_Color){0, 0, 255, 128}));
            CHECK(tv_gpu_scene_end(unlit.gpu));
            CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){128, 96, 1, 1}, rgba, 4));
            CHECK(abs((int)rgba[0] - 110) <= 1 && rgba[1] == 0 && abs((int)rgba[2] - 100) <= 1);
        }

        /* 3. Heightfield Emissive 1-Bounce GI (Lava glow onto overhanging underside)
           + Cave & Tunnel mode smoke checks. */
        {
            Uint16 hf_data[16 * 16 * 4];
            Uint8 hf_albedo[16 * 16 * 4];
            for (int i = 0; i < 16 * 16; ++i) {
                hf_data[i * 4 + 0] = 0x0000; /* height = 0.0 */
                hf_data[i * 4 + 1] = 0x0000; /* nx = 0.0 */
                hf_data[i * 4 + 2] = 0x0000; /* nz = 0.0 */
                hf_data[i * 4 + 3] = 0x3c00; /* sun_vis = 1.0 */
                hf_albedo[i * 4 + 0] = 255;
                hf_albedo[i * 4 + 1] = 100;
                hf_albedo[i * 4 + 2] = 10;
                hf_albedo[i * 4 + 3] = 255; /* strong lava emissive */
            }
            CHECK(tv_gpu_scene_heightfield(rt_cam.gpu, 16, 16, hf_data, hf_albedo));

            /* Tilted overhanging grey panel at y ~ 1.4 facing downward toward lava floor y = 0. */
            TvFlightVertex overhang[4] = {
                {-2.5, 0.8, 3.8, 0, 0}, {2.5, 0.8, 3.8, 1, 0},
                {2.5, 2.2, 2.6, 1, 1}, {-2.5, 2.2, 2.6, 0, 1}
            };
            TvGpuPbrLight pbr_light = {
                .sun_view = {0.f, 1.f, 0.f, 0.5f},
                .up_view = {0.f, 1.f, 0.f, 1.f},
                .sky_color = {0.4f, 0.4f, 0.45f, 1.f},
                .ground_color = {0.2f, 0.2f, 0.2f, 0.f}
            };
            TvGpuHybridRt rt = {
                .quality = 2, .space_mode = 0, .focal = (float)proj.focal,
                .camera_pos = {0.f, 1.5f, 0.f},
                .right = {1.f, 0.f, 0.f}, .up = {0.f, 1.f, 0.f}, .forward = {0.f, 0.f, 1.f},
                .sun_world = {0.f, 1.f, 0.f}, .sun_weight = 0.5f,
                .sky_horizon = {0.2f, 0.2f, 0.2f}, .sky_zenith = {0.2f, 0.2f, 0.25f},
                .ground_tint = {0.2f, 0.2f, 0.2f}
            };
            SDL_Rect center_pt = {128, 96, 1, 1};
            unsigned char off_px[4], gi_px[4];

            CHECK(begin(renderer, &rt_cam));
            CHECK(tv_gpu_scene_pbr(rt_cam.gpu, NULL, &pbr_light));
            CHECK(tv_flight_polygon(renderer, grey, &rt_cam, overhang, 4, (SDL_Color){140, 140, 140, 255}));
            CHECK(tv_gpu_scene_end(rt_cam.gpu));
            CHECK(tv_render_read_rgba(renderer, &center_pt, off_px, 4));

            CHECK(begin(renderer, &rt_cam));
            CHECK(tv_gpu_scene_pbr(rt_cam.gpu, NULL, &pbr_light));
            CHECK(tv_gpu_scene_hybrid_rt(rt_cam.gpu, &rt));
            CHECK(tv_flight_polygon(renderer, grey, &rt_cam, overhang, 4, (SDL_Color){140, 140, 140, 255}));
            CHECK(tv_gpu_scene_end(rt_cam.gpu));
            CHECK(tv_render_read_rgba(renderer, &center_pt, gi_px, 4));
            /* Glowing orange lava heightfield visibly bounces warm red/orange light upward. */
            CHECK(gi_px[0] > off_px[0] + 15 && gi_px[0] > gi_px[2] + 15);

            /* Smoke-check cave (space_mode=1) and tunnel (space_mode=2) modes. */
            rt.space_mode = 1;
            rt.cave_ceiling = 510.f / 32.f;
            rt.quality = 1;
            CHECK(begin(renderer, &rt_cam));
            CHECK(tv_gpu_scene_pbr(rt_cam.gpu, NULL, &pbr_light));
            CHECK(tv_gpu_scene_hybrid_rt(rt_cam.gpu, &rt));
            CHECK(tv_flight_polygon(renderer, grey, &rt_cam, overhang, 4, (SDL_Color){140, 140, 140, 255}));
            CHECK(tv_gpu_scene_end(rt_cam.gpu));

            rt.space_mode = 2;
            rt.cave_ceiling = 0.f;
            rt.quality = 2;
            CHECK(begin(renderer, &rt_cam));
            CHECK(tv_gpu_scene_pbr(rt_cam.gpu, NULL, &pbr_light));
            CHECK(tv_gpu_scene_hybrid_rt(rt_cam.gpu, &rt));
            CHECK(tv_flight_polygon(renderer, grey, &rt_cam, overhang, 4, (SDL_Color){140, 140, 140, 255}));
            CHECK(tv_gpu_scene_end(rt_cam.gpu));

            tv_gpu_scene_terrain_clear(rt_cam.gpu);
        }

        SDL_DestroyTexture(grey);
        SDL_DestroyTexture(white_tex);
        SDL_DestroyTexture(cyan);
        puts("GPU Hybrid RT (Option 1+): dynamic sun shadows, SSR reflections, heightfield emissive GI, and cave/tunnel passes verified");
    }

    /* 3D Perspective Sky, Cloud Deck & Above-the-Clouds Dome verification: */
    {
        SDL_Surface *sky_surf = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
        CHECK(sky_surf);
        for (int y = 0; y < 64; ++y) {
            unsigned char *row = (unsigned char *)sky_surf->pixels + (size_t)y * sky_surf->pitch;
            for (int x = 0; x < 64; ++x) {
                /* High-contrast periodic cloud pattern. */
                double s = 0.5 + 0.5 * sin(x * 6.28318530718 / 32.0) * cos(y * 6.28318530718 / 32.0);
                row[x * 4 + 0] = (unsigned char)(140 + s * 105);
                row[x * 4 + 1] = (unsigned char)(155 + s * 95);
                row[x * 4 + 2] = (unsigned char)(195 + s * 60);
                row[x * 4 + 3] = 255;
            }
        }
        SDL_Texture *sky_tex = tv_gpu_texture_from_surface_mips(renderer, sky_surf);
        SDL_DestroySurface(sky_surf);
        CHECK(sky_tex);

        TvFlightCamera sky_cam = {.width = 256, .height = 192, .gpu = camera.gpu};
        TvFlightProjection proj = tv_flight_projection(&sky_cam);
        unsigned char img[256 * 192 * 4];

        /* 1. Below clouds: upper half shows textured 3D cloud ceiling, lower half horizon color. */
        TvGpuSky sk = {
            .focal = (float)proj.focal,
            .camera_pos = {10.f, 2.f, 10.f},
            .cloud_altitude = 8.f,
            .right = {1.f, 0.f, 0.f}, .up = {0.f, 1.f, 0.f}, .forward = {0.f, 0.f, 1.f},
            .sun_world = {-0.48f, 0.80f, 0.36f}, .sun_weight = 0.35f,
            .zenith = {0.75f, 0.75f, 1.0f},
            .horizon = {0.87f, 0.87f, 0.88f},
            .tile_scale = 20.f,
            .cloud_mist = 0.f,
            .draw_stars = 0,
            .star_only = 0
        };
        CHECK(begin(renderer, &sky_cam));
        CHECK(tv_gpu_scene_sky(sky_cam.gpu, sky_tex, &sk));
        CHECK(tv_gpu_scene_end(sky_cam.gpu));
        CHECK(tv_render_read_rgba(renderer, NULL, img, 256 * 4));
        int top_min = 255, top_max = 0;
        for (int x = 16; x < 240; ++x) {
            int r = img[(16 * 256 + x) * 4 + 0];
            if (r < top_min) top_min = r;
            if (r > top_max) top_max = r;
        }
        CHECK(top_max - top_min >= 20); /* perspective cloud texture visible overhead */
        /* Below horizon row is smooth horizon tint. */
        CHECK(abs((int)img[(160 * 256 + 128) * 4 + 0] - (int)lround(0.87 * 255)) <= 3);

        /* 2. Cloud immersion transition right at y = 8.0 (cloud_mist = 1.0). */
        sk.camera_pos[1] = 8.0f;
        sk.cloud_mist = 1.0f;
        CHECK(begin(renderer, &sky_cam));
        CHECK(tv_gpu_scene_sky(sky_cam.gpu, sky_tex, &sk));
        CHECK(tv_gpu_scene_end(sky_cam.gpu));
        CHECK(tv_render_read_rgba(renderer, NULL, img, 256 * 4));
        CHECK(abs((int)img[(16 * 256 + 128) * 4 + 0] - (int)lround(0.87 * 255)) <= 3);
        CHECK(abs((int)img[(170 * 256 + 128) * 4 + 0] - (int)lround(0.87 * 255)) <= 3);

        /* 3. Above clouds: lower half shows textured 3D cloud sea, upper half shows horizon->zenith gradient. */
        sk.camera_pos[1] = 11.5f;
        sk.cloud_mist = 0.0f;
        CHECK(begin(renderer, &sky_cam));
        CHECK(tv_gpu_scene_sky(sky_cam.gpu, sky_tex, &sk));
        CHECK(tv_gpu_scene_end(sky_cam.gpu));
        CHECK(tv_render_read_rgba(renderer, NULL, img, 256 * 4));
        int bot_min = 255, bot_max = 0;
        for (int x = 16; x < 240; ++x) {
            int r = img[(176 * 256 + x) * 4 + 0];
            if (r < bot_min) bot_min = r;
            if (r > bot_max) bot_max = r;
        }
        CHECK(bot_max - bot_min >= 20); /* cloud sea texture visible below */
        /* Upper sky grades cleanly toward blue zenith (B > R near top). */
        CHECK(img[(10 * 256 + 128) * 4 + 2] > img[(10 * 256 + 128) * 4 + 0] + 30);

        /* 4. Above clouds on black-zenith level (LAVA): stars visible above crimson horizon. */
        sk.zenith[0] = 0.f; sk.zenith[1] = 0.f; sk.zenith[2] = 0.f;
        sk.horizon[0] = 0.36f; sk.horizon[1] = 0.05f; sk.horizon[2] = 0.0f;
        sk.draw_stars = 1;
        CHECK(begin(renderer, &sky_cam));
        CHECK(tv_gpu_scene_sky(sky_cam.gpu, sky_tex, &sk));
        CHECK(tv_gpu_scene_end(sky_cam.gpu));
        CHECK(tv_render_read_rgba(renderer, NULL, img, 256 * 4));
        int dark_px = 0, star_px = 0;
        for (int y = 0; y < 56; ++y) for (int x = 0; x < 256; ++x) {
            const unsigned char *p = img + (y * 256 + x) * 4;
            if (p[0] < 12 && p[1] < 12 && p[2] < 12) ++dark_px;
            if (p[0] > 90 && p[1] > 90 && p[2] > 90) ++star_px;
        }
        CHECK(dark_px > 5000 && star_px >= 5);

        /* 5. Space level (star_only): stars across full sphere on black background. */
        sk.star_only = 1;
        CHECK(begin(renderer, &sky_cam));
        CHECK(tv_gpu_scene_sky(sky_cam.gpu, sky_tex, &sk));
        CHECK(tv_gpu_scene_end(sky_cam.gpu));
        CHECK(tv_render_read_rgba(renderer, NULL, img, 256 * 4));
        int space_stars = 0;
        for (int i = 0; i < 256 * 192; ++i) {
            const unsigned char *p = img + i * 4;
            if (p[0] > 90 && p[1] > 90 && p[2] > 90) ++space_stars;
        }
        CHECK(space_stars >= 15);

        SDL_DestroyTexture(sky_tex);
        puts("GPU 3D Sky & Clouds: below-cloud ceiling, cloud-layer immersion, above-cloud sea + zenith gradient, LAVA stars, and space starfield verified");
    }
    return 1;
}

#ifdef TV_TEST_GPU_ALLOCATION_FAILURE
/* Fail the last attachment so every retry must release a partial set. */
static SDL_GPUSampleCount sample_limit = SDL_GPU_SAMPLECOUNT_8;
static int rejected;
static SDL_GPUSampleCount observed;
SDL_GPUTexture *__real_SDL_CreateGPUTexture(SDL_GPUDevice *, const SDL_GPUTextureCreateInfo *);
SDL_GPUTexture *__wrap_SDL_CreateGPUTexture(SDL_GPUDevice *device, const SDL_GPUTextureCreateInfo *info)
{
    if (info->width == 256 && info->sample_count > sample_limit
        && info->format == SDL_GPU_TEXTUREFORMAT_D32_FLOAT) {
        ++rejected;
        SDL_SetError("Simulated GPU memory exhaustion");
        return NULL;
    }
    SDL_GPUTexture *texture = __real_SDL_CreateGPUTexture(device, info);
    if (texture && info->format == SDL_GPU_TEXTUREFORMAT_D32_FLOAT && info->height == 192)
        observed = info->sample_count;
    return texture;
}

static int check_msaa_fallback(SDL_Renderer *renderer, TvFlightCamera camera)
{
    /* check_composition ends at full size. The next smaller viewport and
       subsequent growth exercise both downgrades on the same live scene. */
    SDL_GPUSampleCount initial = observed;
    sample_limit = SDL_GPU_SAMPLECOUNT_4;
    CHECK(check_composition(renderer, camera));
    CHECK(observed <= sample_limit);
    CHECK(rejected == (initial > sample_limit));
    SDL_GPUSampleCount intermediate = observed;
    int first = rejected;
    sample_limit = SDL_GPU_SAMPLECOUNT_1;
    CHECK(check_composition(renderer, camera));
    CHECK((rejected > first) == (intermediate > sample_limit));
    int total = rejected;
    CHECK(check_composition(renderer, camera));
    CHECK(rejected == total);
    CHECK(observed == SDL_GPU_SAMPLECOUNT_1);
    printf("GPU MSAA: %d retries above 4x, %d more down to 1x\n", first, total - first);
    sample_limit = SDL_GPU_SAMPLECOUNT_8;
    return 1;
}
#endif

int main(void)
{
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    TvGpuScene *scene = NULL;
    SDL_Texture *strip = NULL, *masked = NULL;
    int ok = 0;
    if (!SDL_Init(SDL_INIT_VIDEO) || !SDL_SetHint(SDL_HINT_GPU_DRIVER, "vulkan")) goto done;
    window = SDL_CreateWindow("GPU scene test", 256, 192, SDL_WINDOW_HIDDEN);
    if (!window) goto done;
    renderer = SDL_CreateRenderer(window, "gpu");
    if (!renderer) goto done;
    scene = tv_gpu_scene_create(renderer);
    if (!scene) goto done;
    strip = strip_texture(renderer, 0); masked = strip_texture(renderer, 1);
    if (!strip || !masked) goto done;
    TvFlightCamera camera = {.width = 256, .height = 192, .gpu = scene};
    TvFlightCamera rotated = camera;
    rotated.x = 255.9; rotated.y = 2; rotated.z = .05;
    rotated.yaw = .7; rotated.pitch = -.23; rotated.roll = .4;
    ok = check_frames_in_flight(renderer, camera)
        && check_depth(renderer, camera)
        && check_perspective(renderer, camera, strip)
        && check_mask(renderer, camera, masked) && check_portal(renderer, camera)
        && check_clipping(renderer, camera) && check_composition(renderer, camera)
        && check_depth(renderer, rotated) && check_ao(renderer, camera)
        && check_ao_corner(renderer, camera) && check_fog(renderer, camera, masked)
        && check_particles(renderer, camera) && check_bc7_atlas(renderer, camera);
    for (int samples = SDL_GPU_SAMPLECOUNT_2; ok && samples <= SDL_GPU_SAMPLECOUNT_8; ++samples) {
        tv_gpu_scene_destroy(scene);
        tv_gpu_scene_preset(samples, 0);
        scene = tv_gpu_scene_create(renderer);
        camera.gpu = scene;
        ok = scene && check_composition(renderer, camera);
    }
#ifdef TV_TEST_GPU_ALLOCATION_FAILURE
    if (ok) ok = check_msaa_fallback(renderer, camera);
#endif
done:
    if (!ok) fprintf(stderr, "GPU scene test failed: %s\n", SDL_GetError());
    SDL_DestroyTexture(strip); SDL_DestroyTexture(masked);
    tv_gpu_scene_destroy(scene);
    SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window);
    SDL_Quit();
    return ok ? 0 : 1;
}
