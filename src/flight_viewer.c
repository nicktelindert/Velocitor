#include "flight.h"
#include "mission.h"
#include "model_render.h"
#include "objects.h"
#include "terrain.h"
#include "text_resource.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 1024, HEIGHT = 768, RANGE = 18 };

static SDL_Texture *indexed_texture(SDL_Renderer *renderer, const unsigned char *data,
                                    int size, const unsigned char *palette)
{
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture;
    int x, y;
    if (!surface) { fprintf(stderr, "Cannot create texture surface: %s\n", SDL_GetError()); return NULL; }
    for (y = 0; y < size; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (x = 0; x < size; ++x) {
            unsigned index = data[y * size + x];
            memcpy(row + 4 * x, palette + index * 3, 3);
            row[4 * x + 3] = 255;
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    if (!texture) { fprintf(stderr, "Cannot create texture: %s\n", SDL_GetError()); return NULL; }
    if (SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest)) {
        fprintf(stderr, "Cannot set texture filtering: %s\n", SDL_GetError());
        SDL_DestroyTexture(texture);
        return NULL;
    }
    return texture;
}

static int sky_load(const char *path, SDL_Renderer *renderer, SDL_Texture **sky)
{
    TvPod pod = {0};
    TextFile level = {0};
    char name[33], line[128], sky_name[33] = {0}, palette_name[33] = {0};
    unsigned char pixels[4096], palette[768];
    const TvPodEntry *entry;
    int i, ok = 0;
    if (!tv_pod_read(path, &pod)) { fprintf(stderr, "Cannot open sky archive: %s\n", path); goto done; }
    if (!tv_read_text(path, &pod, "LEVELS\\ARTIC.LVL", &level)) goto done;
    for (i = 0; i <= 11; ++i) {
        if (!tv_next_line(&level, line, sizeof(line))) {
            fprintf(stderr, "Invalid level sky descriptor\n");
            goto done;
        }
        if (i == 10 && !tv_resource_name(sky_name, "ART\\", line)) goto done;
        if (i == 11 && !tv_resource_name(palette_name, "ART\\", line)) goto done;
    }
    strcpy(name, sky_name);
    entry = tv_pod_find(&pod, name);
    if (!entry || entry->size != sizeof(pixels)
        || !tv_pod_read_entry(path, entry, pixels, sizeof(pixels))) {
        fprintf(stderr, "Cannot load sky texture: %s\n", name); goto done;
    }
    entry = tv_pod_find(&pod, palette_name);
    if (!entry || entry->size != sizeof(palette)
        || !tv_pod_read_entry(path, entry, palette, sizeof(palette))) {
        fprintf(stderr, "Cannot load sky palette: %s\n", palette_name); goto done;
    }
    memcpy(palette + 240 * 3, palette + 192 * 3, 16 * 3);
    *sky = indexed_texture(renderer, pixels, 64, palette);
    ok = *sky != NULL;
done:
    free(level.data);
    tv_pod_free(&pod);
    return ok;
}

static int draw_flight(SDL_Renderer *renderer, const TvTerrain *terrain,
                       SDL_Texture *const *textures, SDL_Texture *sky,
                       TvModelScene *models, const TvObjects *objects, const TvFlightCamera *camera)
{
    const size_t tile_count = (2 * RANGE + 1) * (2 * RANGE + 1);
    TvFlightDrawItem *items;
    size_t count = 0, i;
    int x, z, ok = 0;
    int sky_offset = (int)floor((camera->yaw / 6.283185307179586
                                  - floor(camera->yaw / 6.283185307179586)) * WIDTH);
    SDL_Rect sky_rect = {-sky_offset, 0, WIDTH, HEIGHT};
    SDL_Rect sky_repeat = {WIDTH - sky_offset, 0, WIDTH, HEIGHT};
    SDL_Color white = {255,255,255,255};
    if (SDL_RenderCopy(renderer, sky, NULL, &sky_rect) != 0
        || SDL_RenderCopy(renderer, sky, NULL, &sky_repeat) != 0) {
        fprintf(stderr, "Cannot draw sky: %s\n", SDL_GetError()); return 0;
    }
    if (objects->object_count > SIZE_MAX / sizeof(*items) - tile_count) {
        fprintf(stderr, "Too many objects to render\n");
        return 0;
    }
    items = malloc((tile_count + objects->object_count) * sizeof(*items));
    if (!items) {
        fprintf(stderr, "Cannot allocate flight draw order\n");
        return 0;
    }
    for (z = (int)floor(camera->z) - RANGE; z <= (int)floor(camera->z) + RANGE; ++z) {
        for (x = (int)floor(camera->x) - RANGE; x <= (int)floor(camera->x) + RANGE; ++x) {
            double dx = x + 0.5 - camera->x, dz = z + 0.5 - camera->z;
            items[count++] = (TvFlightDrawItem){dx * dx + dz * dz, x, z, 0, 0};
        }
    }
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        const TvObjectDefinition *def = &objects->definitions[obj->definition];
        double dx = tv_world_offset_to_map(obj->x, def->offset_x) - camera->x;
        double dz = tv_world_offset_to_map(obj->z, def->offset_z) - camera->z;
        int tile_x, tile_z;
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        tile_x = (int)floor(camera->x + dx);
        tile_z = (int)floor(camera->z + dz);
        if (!obj->strength || abs(tile_x - (int)floor(camera->x)) > RANGE
            || abs(tile_z - (int)floor(camera->z)) > RANGE) continue;
        dx = tile_x + 0.5 - camera->x;
        dz = tile_z + 0.5 - camera->z;
        items[count++] = (TvFlightDrawItem){dx * dx + dz * dz, 0, 0, i, 1};
    }
    tv_flight_sort_items(items, count);
    for (i = 0; i < count; ++i) {
        int x0 = items[i].x, z0 = items[i].z;
        if (items[i].is_object) {
            if (!tv_model_scene_draw_flight_object(models, renderer, terrain, objects,
                                                   items[i].object_index, camera)) goto done;
            continue;
        }
        unsigned tx = (unsigned)x0 & 255, tz = (unsigned)z0 & 255;
        unsigned tx1 = (tx + 1) & 255, tz1 = (tz + 1) & 255;
        double h00 = terrain->heights[tz * 256 + tx] / 32.0;
        double h10 = terrain->heights[tz * 256 + tx1] / 32.0;
        double h01 = terrain->heights[tz1 * 256 + tx] / 32.0;
        double h11 = terrain->heights[tz1 * 256 + tx1] / 32.0;
        TvFlightVertex a = {x0,h00,z0,0,0}, b = {x0+1,h10,z0,0,1};
        TvFlightVertex c = {x0,h01,z0+1,1,0}, d = {x0+1,h11,z0+1,1,1};
        TvFlightVertex t1[3] = {a,b,c}, t2[3] = {b,d,c};
        SDL_Texture *tex = textures[terrain->tiles[tz * 256 + tx]];
        if (!tv_flight_polygon(renderer, tex, camera, t1, 3, white)
            || !tv_flight_polygon(renderer, tex, camera, t2, 3, white)) goto done;
    }
    ok = 1;
done:
    free(items);
    return ok;
}

int main(int argc, char **argv)
{
    const char *path = "TV/CDROM.POD", *output = NULL;
    int check = 0, i, running = 1, ok = 0;
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvMission mission = {0};
    TvObjects objects = {0};
    TvFlightCamera camera;
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *textures[TV_MAX_TEXTURES] = {0}, *sky = NULL;
    TvModelScene *models = NULL;
    unsigned char *before = NULL, *after = NULL;
    double speed = 3.0;
    Uint64 last;
    if (!terrain) { fprintf(stderr, "Cannot allocate terrain\n"); return 1; }
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--check")) check = 1;
        else if (!strcmp(argv[i], "--pod") && i + 1 < argc) path = argv[++i];
        else if (!strcmp(argv[i], "--output") && i + 1 < argc) output = argv[++i];
        else { fprintf(stderr, "Usage: %s [--pod FILE] [--check] [--output FILE.bmp]\n", argv[0]); goto done; }
    }
    if (!tv_terrain_load(path, terrain) || !tv_mission_load(path, "ARTIC.LVL", &mission)
        || !tv_objects_load(path, "ARTIC.LVL", &objects)) goto done;
    if (!mission.waypoint_count || mission.waypoints[0].type != 6) {
        fprintf(stderr, "Missing level spawn position\n"); goto done;
    }
    camera.x = tv_world_to_map(mission.waypoints[0].x);
    camera.z = tv_world_to_map(mission.waypoints[0].z);
    camera.y = tv_terrain_height(terrain, camera.x, camera.z) + 1.5;
    camera.yaw = mission.waypoints[0].yaw * 6.283185307179586 / 65536.0;
    camera.pitch = -0.12;
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SDL init: %s\n", SDL_GetError()); goto done; }
    window = SDL_CreateWindow("Velocitor - Arctic flight experiment", SDL_WINDOWPOS_CENTERED,
                              SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT,
                              (check || output) ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN);
    if (!window) { fprintf(stderr, "Cannot create window: %s\n", SDL_GetError()); goto done; }
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) { fprintf(stderr, "Cannot create renderer: %s\n", SDL_GetError()); goto done; }
    for (i = 0; (size_t)i < terrain->texture_count; ++i) {
        textures[i] = indexed_texture(renderer, terrain->textures + i * 4096, 64, terrain->palette);
        if (!textures[i]) goto done;
    }
    if (!sky_load(path, renderer, &sky)) goto done;
    models = tv_model_scene_create(path, renderer, terrain, &objects);
    if (!models || !draw_flight(renderer, terrain, textures, sky, models, &objects, &camera)) goto done;
    if (output) {
        SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, WIDTH, HEIGHT, 32, SDL_PIXELFORMAT_RGBA32);
        if (!surface) { fprintf(stderr, "Cannot allocate screenshot: %s\n", SDL_GetError()); goto done; }
        if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, surface->pixels, surface->pitch)
            || SDL_SaveBMP(surface, output)) {
            fprintf(stderr, "Cannot save screenshot: %s\n", SDL_GetError()); SDL_FreeSurface(surface); goto done;
        }
        SDL_FreeSurface(surface);
    }
    if (check) {
        size_t p, changed = 0;
        before = malloc(WIDTH * HEIGHT * 4); after = malloc(WIDTH * HEIGHT * 4);
        if (!before || !after) { fprintf(stderr, "Cannot allocate test buffers\n"); goto done; }
        if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, before, WIDTH * 4)) {
            fprintf(stderr, "Cannot read first frame: %s\n", SDL_GetError()); goto done;
        }
        if (before[0] == 0 && before[1] == 0 && before[2] == 0) {
            fprintf(stderr, "Sky palette rendered black at the top of the frame\n"); goto done;
        }
        tv_flight_advance(&camera, terrain, 1.0, 0.3, 0.0, 3.0);
        if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera)) goto done;
        if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
            fprintf(stderr, "Cannot read second frame: %s\n", SDL_GetError()); goto done;
        }
        for (p = 0; p < WIDTH * HEIGHT; ++p)
            if (memcmp(before + p * 4, after + p * 4, 4)) ++changed;
        printf("Flight movement changed %zu pixels\n", changed);
        if (changed < 10000) { fprintf(stderr, "Flight movement did not update the scene\n"); goto done; }
        ok = 1; goto done;
    }
    if (output) { ok = 1; goto done; }
    last = SDL_GetPerformanceCounter();
    while (running) {
        SDL_Event event;
        const Uint8 *keys;
        Uint64 now = SDL_GetPerformanceCounter();
        double dt = (double)(now - last) / SDL_GetPerformanceFrequency();
        last = now;
        if (dt > 0.1) dt = 0.1;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT || (event.type == SDL_KEYDOWN
                && (event.key.keysym.sym == SDLK_ESCAPE || event.key.keysym.sym == SDLK_q))) running = 0;
        }
        if (!running) break;
        keys = SDL_GetKeyboardState(NULL);
        speed += ((int)keys[SDL_SCANCODE_W] - (int)keys[SDL_SCANCODE_S]) * dt * 3.0;
        if (speed < 0) speed = 0;
        if (speed > 8) speed = 8;
        tv_flight_advance(&camera, terrain, dt, ((int)keys[SDL_SCANCODE_RIGHT] - (int)keys[SDL_SCANCODE_LEFT]),
                ((int)keys[SDL_SCANCODE_UP] - (int)keys[SDL_SCANCODE_DOWN]) * 0.8, speed);
        if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera)) goto done;
        SDL_RenderPresent(renderer);
        SDL_Delay(1);
    }
    ok = 1;
done:
    free(before); free(after);
    tv_model_scene_free(models);
    if (sky) SDL_DestroyTexture(sky);
    for (i = 0; i < TV_MAX_TEXTURES; ++i) if (textures[i]) SDL_DestroyTexture(textures[i]);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    tv_objects_free(&objects);
    tv_mission_free(&mission);
    tv_terrain_free(terrain);
    free(terrain);
    return ok ? 0 : 1;
}
