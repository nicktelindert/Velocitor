#include "terrain.h"
#include "mission.h"
#include "objects.h"
#include "model_render.h"

#include <SDL.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAP_SIZE = TV_MAP_SIZE, WIDTH = 1024, HEIGHT = 768,
       ATLAS_COLUMNS = 16, ATLAS_SIZE = ATLAS_COLUMNS * TV_TILE_SIZE };

static SDL_Texture *make_atlas(SDL_Renderer *renderer, const TvTerrain *terrain)
{
    SDL_Surface *surface;
    SDL_Texture *texture;
    size_t i;
    int x, y;
    surface = SDL_CreateRGBSurfaceWithFormat(0, ATLAS_SIZE, ATLAS_SIZE, 32, SDL_PIXELFORMAT_RGBA32);
    if (surface == NULL) {
        fprintf(stderr, "Cannot allocate texture atlas: %s\n", SDL_GetError());
        return NULL;
    }
    for (i = 0; i < terrain->texture_count; ++i) {
        for (y = 0; y < TV_TILE_SIZE; ++y) {
            unsigned char *row = (unsigned char *)surface->pixels
                + ((i / ATLAS_COLUMNS) * TV_TILE_SIZE + y) * surface->pitch;
            for (x = 0; x < TV_TILE_SIZE; ++x) {
                unsigned char index = terrain->textures[i * TV_TILE_SIZE * TV_TILE_SIZE
                                                        + y * TV_TILE_SIZE + x];
                unsigned char *pixel = row + ((i % ATLAS_COLUMNS) * TV_TILE_SIZE + x) * 4;
                pixel[0] = terrain->palette[index * 3];
                pixel[1] = terrain->palette[index * 3 + 1];
                pixel[2] = terrain->palette[index * 3 + 2];
                pixel[3] = 255;
            }
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    if (texture == NULL) {
        fprintf(stderr, "Cannot create texture atlas: %s\n", SDL_GetError());
        return NULL;
    }
    if (SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest) != 0) {
        fprintf(stderr, "Cannot configure texture filtering: %s\n", SDL_GetError());
        SDL_DestroyTexture(texture);
        return NULL;
    }
    return texture;
}

typedef struct {
    float zoom;
    float pan_x;
    float pan_y;
} View;

static SDL_Vertex vertex(const unsigned char *map, int x, int z, float u, float v,
                         const View *view)
{
    unsigned char h = map[z * MAP_SIZE + x];
    SDL_Vertex result = {
        { WIDTH / 2.0f + view->zoom * (x - z) * 1.6f + view->pan_x,
          HEIGHT / 2.0f + view->zoom * (90.0f + (x + z) * 1.05f
                                      - h * 0.075f - HEIGHT / 2.0f) + view->pan_y },
        { 255, 255, 255, 255 },
        { u, v }
    };
    return result;
}

static int draw(SDL_Renderer *renderer, const TvTerrain *terrain, SDL_Texture *atlas,
                const View *view)
{
    const int count = (MAP_SIZE - 1) * (MAP_SIZE - 1) * 6;
    SDL_Vertex *vertices = malloc((size_t)count * sizeof(*vertices));
    int sum, x, n = 0, result;
    if (vertices == NULL) {
        fprintf(stderr, "Cannot allocate terrain mesh\n");
        return 0;
    }
    for (sum = 0; sum <= 2 * (MAP_SIZE - 2); ++sum) {
        for (x = 0; x < MAP_SIZE - 1; ++x) {
            int z = sum - x;
            int tile;
            float u0, v0, u1, v1;
            SDL_Vertex a, b, c, d;
            if (z < 0 || z >= MAP_SIZE - 1) continue;
            tile = terrain->tiles[z * MAP_SIZE + x];
            u0 = ((tile % ATLAS_COLUMNS) * TV_TILE_SIZE + 0.5f) / ATLAS_SIZE;
            v0 = ((tile / ATLAS_COLUMNS) * TV_TILE_SIZE + 0.5f) / ATLAS_SIZE;
            u1 = ((tile % ATLAS_COLUMNS) * TV_TILE_SIZE + TV_TILE_SIZE - 0.5f) / ATLAS_SIZE;
            v1 = ((tile / ATLAS_COLUMNS) * TV_TILE_SIZE + TV_TILE_SIZE - 0.5f) / ATLAS_SIZE;
            a = vertex(terrain->heights, x, z, u0, v0, view);
            b = vertex(terrain->heights, x + 1, z, u0, v1, view);
            c = vertex(terrain->heights, x, z + 1, u1, v0, view);
            d = vertex(terrain->heights, x + 1, z + 1, u1, v1, view);
            vertices[n++] = a; vertices[n++] = b; vertices[n++] = c;
            vertices[n++] = b; vertices[n++] = d; vertices[n++] = c;
        }
    }
    result = SDL_SetRenderDrawColor(renderer, 12, 18, 30, 255);
    if (result == 0) result = SDL_RenderClear(renderer);
    if (result == 0) result = SDL_RenderGeometry(renderer, atlas, vertices, n, NULL, 0);
    free(vertices);
    if (result != 0) {
        fprintf(stderr, "Terrain rendering failed: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}

static int draw_markers(SDL_Renderer *renderer, const TvTerrain *terrain,
                        const TvMission *mission, const View *view)
{
    static const unsigned short digits[10] = {
        0x7b6f, 0x2492, 0x73e7, 0x73cf, 0x5bc9,
        0x79cf, 0x79ef, 0x7249, 0x7bef, 0x7bcf
    };
    size_t i;
    for (i = 0; i < mission->waypoint_count; ++i) {
        const TvWaypoint *w = &mission->waypoints[i];
        double x = tv_world_to_map(w->x), z = tv_world_to_map(w->z);
        unsigned char h = terrain->heights[(int)z * MAP_SIZE + (int)x];
        int sx = (int)(WIDTH / 2.0f + view->zoom * (x - z) * 1.6f + view->pan_x);
        int sy = (int)(HEIGHT / 2.0f + view->zoom * (90.0f + (x + z) * 1.05f
                                                    - h * 0.075f - HEIGHT / 2.0f) + view->pan_y);
        SDL_Rect box = { sx - 5, sy - 5, 11, 11 };
        char number[24];
        int digit_x = sx + 8;
        const char *digit;
        if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) != 0
            || SDL_RenderFillRect(renderer, &box) != 0) goto fail;
        box = (SDL_Rect){ sx - 3, sy - 3, 7, 7 };
        if (SDL_SetRenderDrawColor(renderer, 255, 215, 0, 255) != 0
            || SDL_RenderFillRect(renderer, &box) != 0) goto fail;
        snprintf(number, sizeof(number), "%zu", i + 1);
        for (digit = number; *digit; ++digit) {
            unsigned short bits = digits[*digit - '0'];
            int row, col;
            for (row = 0; row < 5; ++row)
                for (col = 0; col < 3; ++col)
                    if (bits & (1u << (14 - row * 3 - col))) {
                        SDL_Rect pixel = {digit_x + col * 2, sy - 5 + row * 2, 2, 2};
                        if (SDL_RenderFillRect(renderer, &pixel) != 0) goto fail;
                    }
            digit_x += 8;
        }
    }
    return 1;
fail:
    fprintf(stderr, "Cannot render navigation markers: %s\n", SDL_GetError());
    return 0;
}

static int draw_objects(SDL_Renderer *renderer, const TvTerrain *terrain,
                        const TvMission *mission, const TvObjects *objects,
                        const View *view, int show_all)
{
    size_t i, j;
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *object = &objects->objects[i];
        const TvObjectDefinition *def = &objects->definitions[object->definition];
        int target = 0, sx, sy;
        double x, z;
        unsigned char height;
        SDL_Rect rect;
        for (j = 0; j < mission->waypoint_count && !target; ++j) {
            size_t k;
            for (k = 0; k < mission->waypoints[j].target_count; ++k)
                if ((size_t)mission->waypoints[j].target_ids[k] == i) target = 1;
        }
        if (!object->strength || (!show_all && !target)) continue;
        x = tv_world_offset_to_map(object->x, def->offset_x);
        z = tv_world_offset_to_map(object->z, def->offset_z);
        height = terrain->heights[(int)z * MAP_SIZE + (int)x];
        sx = (int)(WIDTH / 2.0 + view->zoom * (x - z) * 1.6 + view->pan_x);
        sy = (int)(HEIGHT / 2.0 + view->zoom * (90.0 + (x + z) * 1.05
                                               - height * 0.075 - HEIGHT / 2.0) + view->pan_y);
        rect = (SDL_Rect){sx - (target ? 3 : 1), sy - (target ? 3 : 1),
                          target ? 7 : 3, target ? 7 : 3};
        if (SDL_SetRenderDrawColor(renderer, target ? 255 : 0, target ? 50 : 220,
                                   target ? 30 : 255, 255) != 0
            || SDL_RenderDrawRect(renderer, &rect) != 0) {
            fprintf(stderr, "Cannot render object markers: %s\n", SDL_GetError());
            return 0;
        }
    }
    return 1;
}

static void print_mission(const TvMission *mission, const TvObjects *objects)
{
    size_t i, j;
    printf("\n--- Arctic briefing ---\n%s\n--- Navigation points (numbered on map) ---\n",
           mission->briefing);
    for (i = 0; i < mission->waypoint_count; ++i) {
        const TvWaypoint *w = &mission->waypoints[i];
        printf("%zu: %s (map %.2f, %.2f)", i + 1, tv_waypoint_type_name(w->type),
               tv_world_to_map(w->x), tv_world_to_map(w->z));
        if (w->destination[0]) printf(" -> %s", w->destination);
        if (w->target_count) {
            printf("; target IDs:");
            for (j = 0; j < w->target_count; ++j) {
                int32_t id = w->target_ids[j];
                const TvObject *object = &objects->objects[id];
                const TvObjectDefinition *def = &objects->definitions[object->definition];
                printf(" %d (%s: %s; %s)", (int)id, def->model, def->description,
                       object->strength ? "active" : "empty slot");
            }
        }
        putchar('\n');
    }
    printf("Loaded %zu object definitions and %zu placement slots.\n", objects->definition_count,
           objects->object_count);
    puts("Yellow: NAV points. Red: active target object positions. O: all objects, M: toggle markers.\n");
}

static int check_pixels(SDL_Renderer *renderer, int show_all_objects)
{
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, WIDTH, HEIGHT, 32, SDL_PIXELFORMAT_RGBA32);
    size_t changed = 0, colored = 0, markers = 0, targets = 0, objects = 0;
    int x, y;
    if (surface == NULL) {
        fprintf(stderr, "Cannot allocate test image: %s\n", SDL_GetError());
        return 0;
    }
    if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32,
                             surface->pixels, surface->pitch) != 0) {
        fprintf(stderr, "Cannot read rendered pixels: %s\n", SDL_GetError());
        SDL_FreeSurface(surface);
        return 0;
    }
    for (y = 0; y < HEIGHT; ++y) {
        const unsigned char *row = (const unsigned char *)surface->pixels + y * surface->pitch;
        for (x = 0; x < WIDTH; ++x) {
            if (row[x * 4] != 12 || row[x * 4 + 1] != 18 || row[x * 4 + 2] != 30) {
                ++changed;
                if (row[x * 4] != row[x * 4 + 1] || row[x * 4 + 1] != row[x * 4 + 2])
                    ++colored;
                if (row[x * 4] == 255 && row[x * 4 + 1] == 215 && row[x * 4 + 2] == 0)
                    ++markers;
                if (row[x * 4] == 255 && row[x * 4 + 1] == 50 && row[x * 4 + 2] == 30)
                    ++targets;
                if (row[x * 4] == 0 && row[x * 4 + 1] == 220 && row[x * 4 + 2] == 255)
                    ++objects;
            }
        }
    }
    SDL_FreeSurface(surface);
    printf("Rendered %zu terrain pixels, %zu colored pixels, %zu nav, %zu target and %zu object pixels\n",
           changed, colored, markers, targets, objects);
    if (changed < 10000 || colored < 1000 || markers < 100 || targets < 20
        || (show_all_objects && objects < 100)) {
        fprintf(stderr, "Terrain render produced too few visible terrain or marker pixels\n");
        return 0;
    }
    return 1;
}

static int save_image(SDL_Renderer *renderer, const char *path)
{
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, WIDTH, HEIGHT, 32, SDL_PIXELFORMAT_RGBA32);
    int ok;
    if (surface == NULL) {
        fprintf(stderr, "Cannot allocate image: %s\n", SDL_GetError());
        return 0;
    }
    ok = SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32,
                              surface->pixels, surface->pitch) == 0;
    if (ok) ok = SDL_SaveBMP(surface, path) == 0;
    if (!ok) fprintf(stderr, "Cannot save image %s: %s\n", path, SDL_GetError());
    SDL_FreeSurface(surface);
    return ok;
}

static int snapshot(SDL_Renderer *renderer, unsigned char *pixels)
{
    if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, pixels, WIDTH * 4) != 0) {
        fprintf(stderr, "Cannot read terrain pixels: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    const char *path = "TV/CDROM.POD";
    const char *output = NULL;
    int check = 0, ok = 0, running = 1, i;
    TvTerrain *terrain;
    TvMission mission = {0};
    TvObjects objects = {0};
    int show_all_objects = 0;
    int show_markers = 1;
    long focus = -1;
    unsigned char *before = NULL, *after = NULL;
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *atlas = NULL;
    TvModelScene *model_scene = NULL;
    SDL_Event event;
    View view = { 1.0f, 0.0f, 0.0f };
    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--check") == 0) check = 1;
        else if (strcmp(argv[i], "--show-objects") == 0) show_all_objects = 1;
        else if (strcmp(argv[i], "--hide-markers") == 0) show_markers = 0;
        else if (strcmp(argv[i], "--focus-object") == 0 && i + 1 < argc) {
            char *end;
            const char *value = argv[++i];
            errno = 0;
            focus = strtol(value, &end, 10);
            if (value == end || *end != '\0' || errno || focus < 0) {
                fprintf(stderr, "Invalid object index: %s\n", value);
                return 1;
            }
        }
        else if (strcmp(argv[i], "--pod") == 0 && i + 1 < argc) path = argv[++i];
        else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) output = argv[++i];
        else {
            fprintf(stderr, "Usage: %s [--pod FILE] [--check] [--show-objects] [--hide-markers] [--focus-object ID] [--output FILE.bmp]\n", argv[0]);
            return 1;
        }
    }
    if (check && (!show_markers || focus >= 0)) {
        fprintf(stderr, "--check requires the default view and visible markers\n");
        return 1;
    }
    terrain = calloc(1, sizeof(*terrain));
    if (terrain == NULL) {
        fprintf(stderr, "Cannot allocate terrain\n");
        return 1;
    }
    if (!tv_terrain_load(path, terrain)) goto done;
    if (!tv_mission_load(path, "ARTIC.LVL", &mission)) goto done;
    if (!tv_objects_load(path, "ARTIC.LVL", &objects)
        || !tv_objects_validate_targets(&objects, &mission)) goto done;
    if (focus >= 0) {
        const TvObject *obj;
        const TvObjectDefinition *def;
        double x, z, h;
        if ((unsigned long)focus >= objects.object_count || !objects.objects[focus].strength) {
            fprintf(stderr, "Object index %ld is missing or inactive\n", focus);
            goto done;
        }
        obj = &objects.objects[focus];
        def = &objects.definitions[obj->definition];
        x = tv_world_offset_to_map(obj->x, def->offset_x);
        z = tv_world_offset_to_map(obj->z, def->offset_z);
        h = terrain->heights[(int)z * MAP_SIZE + (int)x];
        view.zoom = 8.0f;
        view.pan_x = (float)(-view.zoom * (x - z) * 1.6);
        view.pan_y = (float)(-view.zoom * (90.0 + (x + z) * 1.05 - h * 0.075 - HEIGHT / 2.0));
    }
    printf("Loaded Arctic terrain and %zu textures from %s\n", terrain->texture_count, path);
    print_mission(&mission, &objects);
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL initialization failed: %s\n", SDL_GetError());
        goto done;
    }
    window = SDL_CreateWindow("Velocitor - Arctic terrain experiment",
                              SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              WIDTH, HEIGHT, (check || output) ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN);
    if (window == NULL) {
        fprintf(stderr, "Cannot create window: %s\n", SDL_GetError());
        goto done;
    }
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (renderer == NULL) {
        fprintf(stderr, "Cannot create renderer: %s\n", SDL_GetError());
        goto done;
    }
    atlas = make_atlas(renderer, terrain);
    if (atlas == NULL) goto done;
    model_scene = tv_model_scene_create(path, renderer, terrain, &objects);
    if (model_scene == NULL) goto done;
    if (!draw(renderer, terrain, atlas, &view)) goto done;
    if (check) {
        before = malloc(WIDTH * HEIGHT * 4);
        after = malloc(WIDTH * HEIGHT * 4);
        if (!before || !after) { fprintf(stderr, "Cannot allocate model test images\n"); goto done; }
        if (!snapshot(renderer, before)) goto done;
    }
    if (!tv_model_scene_draw(model_scene, renderer, terrain, &objects,
                             view.zoom, view.pan_x, view.pan_y)) goto done;
    if (check) {
        size_t pixel, changed = 0;
        if (!snapshot(renderer, after)) goto done;
        for (pixel = 0; pixel < WIDTH * HEIGHT; ++pixel)
            if (memcmp(before + pixel * 4, after + pixel * 4, 4) != 0) ++changed;
        printf("Models changed %zu pixels\n", changed);
        if (changed < 100) { fprintf(stderr, "Too few model pixels rendered\n"); goto done; }
    }
    if (show_markers && (!draw_markers(renderer, terrain, &mission, &view)
        || !draw_objects(renderer, terrain, &mission, &objects, &view, show_all_objects))) goto done;
    if (output && !save_image(renderer, output)) goto done;
    if (check) {
        ok = check_pixels(renderer, show_all_objects);
        goto done;
    }
    if (output) {
        ok = 1;
        goto done;
    }
    SDL_RenderPresent(renderer);
    while (running) {
        int redraw = 0;
        if (!SDL_WaitEvent(&event)) {
            fprintf(stderr, "SDL event error: %s\n", SDL_GetError());
            goto done;
        }
        if (event.type == SDL_QUIT || (event.type == SDL_KEYDOWN
            && (event.key.keysym.sym == SDLK_ESCAPE || event.key.keysym.sym == SDLK_q)))
            running = 0;
        if (event.type == SDL_KEYDOWN) {
            switch (event.key.keysym.sym) {
            case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS:
                if (view.zoom < 8.0f) { view.zoom *= 2.0f; redraw = 1; }
                break;
            case SDLK_MINUS: case SDLK_KP_MINUS:
                if (view.zoom > 1.0f) { view.zoom *= 0.5f; redraw = 1; }
                break;
            case SDLK_LEFT: view.pan_x += 80; redraw = 1; break;
            case SDLK_RIGHT: view.pan_x -= 80; redraw = 1; break;
            case SDLK_UP: view.pan_y += 80; redraw = 1; break;
            case SDLK_DOWN: view.pan_y -= 80; redraw = 1; break;
            case SDLK_0: view = (View){ 1.0f, 0.0f, 0.0f }; redraw = 1; break;
            case SDLK_o: show_all_objects = !show_all_objects; redraw = 1; break;
            case SDLK_m: show_markers = !show_markers; redraw = 1; break;
            default: break;
            }
        }
        if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_EXPOSED)
            redraw = 1;
        if (redraw && running) {
            if (!draw(renderer, terrain, atlas, &view)
                || !tv_model_scene_draw(model_scene, renderer, terrain, &objects,
                                        view.zoom, view.pan_x, view.pan_y)
                || (show_markers && (!draw_markers(renderer, terrain, &mission, &view)
                    || !draw_objects(renderer, terrain, &mission, &objects, &view, show_all_objects)))) goto done;
            SDL_RenderPresent(renderer);
        }
    }
    ok = 1;
done:
    free(before);
    free(after);
    tv_model_scene_free(model_scene);
    if (atlas != NULL) SDL_DestroyTexture(atlas);
    if (renderer != NULL) SDL_DestroyRenderer(renderer);
    if (window != NULL) SDL_DestroyWindow(window);
    SDL_Quit();
    tv_mission_free(&mission);
    tv_objects_free(&objects);
    tv_terrain_free(terrain);
    free(terrain);
    return ok ? 0 : 1;
}
