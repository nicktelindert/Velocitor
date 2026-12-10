#include <SDL3/SDL_main.h>
#include "flight.h"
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

static int check_ui_sharp(SDL_Renderer *renderer, TvFlightCamera camera)
{
    /* The sharp-bilinear UI pass renders 320x200 content and upscales it
       with the integer-prescaled 4-tap filter onto the destination
       rectangle at window resolution. */
    CHECK(tv_gpu_ui_begin(camera.gpu));
    CHECK(SDL_SetRenderDrawColor(renderer, red.r, red.g, red.b, 255)
        && SDL_RenderFillRect(renderer, &(SDL_FRect){0, 0, 100, 100}));
    CHECK(tv_gpu_ui_end(camera.gpu, camera.width, camera.height,
                        &(SDL_FRect){0, 0, 128, 96}, 1));
    /* The UI block maps to (0,0)-(40,48); outside the destination the
       cleared background shows. */
    CHECK(pixel(renderer, 20, 24, red));
    CHECK(pixel(renderer, 200, 150, (SDL_Color){0, 0, 0, 255}));
    /* Without the clear, the previous background survives outside the
       destination rectangle. */
    CHECK(SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255)
        && SDL_RenderFillRect(renderer, &(SDL_FRect){100, 140, 60, 40}));
    CHECK(tv_gpu_ui_begin(camera.gpu));
    CHECK(SDL_SetRenderDrawColor(renderer, red.r, red.g, red.b, 255)
        && SDL_RenderFillRect(renderer, &(SDL_FRect){0, 0, 100, 100}));
    CHECK(tv_gpu_ui_end(camera.gpu, camera.width, camera.height,
                        &(SDL_FRect){0, 0, 128, 96}, 0));
    CHECK(pixel(renderer, 20, 24, red));
    CHECK(pixel(renderer, 130, 160, (SDL_Color){255, 255, 255, 255}));
    puts("GPU UI: sharp-bilinear 4x upscale with destination clip and background preservation");
    return 1;
}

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
    ok = check_ui_sharp(renderer, camera) && check_depth(renderer, camera)
        && check_perspective(renderer, camera, strip)
        && check_mask(renderer, camera, masked) && check_portal(renderer, camera)
        && check_clipping(renderer, camera) && check_composition(renderer, camera)
        && check_depth(renderer, rotated) && check_ao(renderer, camera)
        && check_ao_corner(renderer, camera) && check_fog(renderer, camera, masked)
        && check_particles(renderer, camera);
done:
    if (!ok) fprintf(stderr, "GPU scene test failed: %s\n", SDL_GetError());
    SDL_DestroyTexture(strip); SDL_DestroyTexture(masked);
    tv_gpu_scene_destroy(scene);
    SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window);
    SDL_Quit();
    return ok ? 0 : 1;
}
