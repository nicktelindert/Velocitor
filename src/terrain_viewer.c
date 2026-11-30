#include "terrain.h"

#include <SDL.h>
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

static int check_pixels(SDL_Renderer *renderer)
{
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, WIDTH, HEIGHT, 32, SDL_PIXELFORMAT_RGBA32);
    size_t changed = 0, colored = 0;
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
            }
        }
    }
    SDL_FreeSurface(surface);
    printf("Rendered %zu terrain pixels, including %zu colored pixels\n", changed, colored);
    if (changed < 10000 || colored < 1000) {
        fprintf(stderr, "Terrain render produced too few visible or colored pixels\n");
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

int main(int argc, char **argv)
{
    const char *path = "TV/CDROM.POD";
    const char *output = NULL;
    int check = 0, ok = 0, running = 1, i;
    TvTerrain *terrain;
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *atlas = NULL;
    SDL_Event event;
    View view = { 1.0f, 0.0f, 0.0f };
    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--check") == 0) check = 1;
        else if (strcmp(argv[i], "--pod") == 0 && i + 1 < argc) path = argv[++i];
        else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) output = argv[++i];
        else {
            fprintf(stderr, "Usage: %s [--pod FILE] [--check] [--output FILE.bmp]\n", argv[0]);
            return 1;
        }
    }
    terrain = calloc(1, sizeof(*terrain));
    if (terrain == NULL) {
        fprintf(stderr, "Cannot allocate terrain\n");
        return 1;
    }
    if (!tv_terrain_load(path, terrain)) goto done;
    printf("Loaded Arctic terrain and %zu textures from %s\n", terrain->texture_count, path);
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
    if (atlas == NULL || !draw(renderer, terrain, atlas, &view)) goto done;
    if (output && !save_image(renderer, output)) goto done;
    if (check) {
        ok = check_pixels(renderer);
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
            default: break;
            }
        }
        if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_EXPOSED)
            redraw = 1;
        if (redraw && running) {
            if (!draw(renderer, terrain, atlas, &view)) goto done;
            SDL_RenderPresent(renderer);
        }
    }
    ok = 1;
done:
    if (atlas != NULL) SDL_DestroyTexture(atlas);
    if (renderer != NULL) SDL_DestroyRenderer(renderer);
    if (window != NULL) SDL_DestroyWindow(window);
    SDL_Quit();
    tv_terrain_free(terrain);
    free(terrain);
    return ok ? 0 : 1;
}
