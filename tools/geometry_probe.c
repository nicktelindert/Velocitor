/* Diagnostic: how does the GPU renderer sample SDL_RenderGeometry textures?
   Draws the same textured triangles with a software and a GPU renderer and
   dumps the sampled colours, so 2D-geometry differences between the backends
   show up without launching the full game.
   Usage: geometry_probe */
#include "render_readback.h"

#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SIDE = 64 };

static int fill_texture(SDL_Surface *surface)
{
    /* Quadrants with distinct colours plus a white column at x 28..31, so a
       sampled texel identifies its source position. */
    for (int y = 0; y < surface->h; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (int x = 0; x < surface->w; ++x) {
            row[4 * x] = x < 32 ? 0 : 255;          /* R: left black, right white */
            row[4 * x + 1] = y < 32 ? 0 : 255;      /* G: top black, bottom white */
            row[4 * x + 2] = (x / 8 % 2) ? 255 : 0; /* B: 8px stripes */
            row[4 * x + 3] = 255;
        }
    }
    return 1;
}

static int run(SDL_Renderer *renderer, const char *name)
{
    SDL_Surface *source = SDL_CreateSurface(SIDE, SIDE, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture;
    SDL_Vertex quad[4] = {
        {{8, 8}, {1, 1, 1, 1}, {0, 0}},
        {{56, 8}, {1, 1, 1, 1}, {1, 0}},
        {{8, 56}, {1, 1, 1, 1}, {0, 1}},
        {{56, 56}, {1, 1, 1, 1}, {1, 1}}
    };
    int indices[6] = {0, 1, 2, 2, 1, 3};
    unsigned char pixels[SIDE * SIDE * 4];
    SDL_Surface *target = SDL_CreateSurface(SIDE, SIDE, SDL_PIXELFORMAT_RGBA32);
    int ok = 1;
    (void)name;
    if (!source || !target) return 0;
    fill_texture(source);
    texture = SDL_CreateTextureFromSurface(renderer, source);
    SDL_DestroySurface(source);
    if (!texture || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)) return 0;
    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)) return 0;
    /* Full [0,1] UV quad. */
    if (!SDL_RenderGeometry(renderer, texture, quad, 4, indices, 6)) return 0;
    /* Two triangles sampling sub-ranges like the nav marker does: a small
       region around (0.46, 0.44) and one spanning most of the texture. */
    {
        SDL_Vertex tri[3] = {
            {{8, 8}, {1, 1, 1, 1}, {0.460938f, 0.441406f}},
            {{24, 8}, {1, 1, 1, 1}, {0.054688f, 0.925781f}},
            {{8, 24}, {1, 1, 1, 1}, {0.937500f, 0.023438f}}
        };
        if (!SDL_RenderGeometry(renderer, texture, tri, 3, NULL, 3)) return 0;
    }
    if (!SDL_RenderPresent(renderer)) return 0;
    if (!tv_render_read_rgba(renderer, NULL, pixels, SIDE * 4)) return 0;
    for (int i = 0; i < SIDE * SIDE; ++i)
        memcpy((unsigned char *)target->pixels + i * 4, pixels + i * 4, 4);
    SDL_SaveBMP(target, SDL_GetRendererName(renderer)[0] == 'g' ? "build/geometry-gpu.bmp"
                                                                : "build/geometry-sw.bmp");
    SDL_DestroyTexture(texture);
    SDL_DestroySurface(target);
    return ok;
}

int main(void)
{
    SDL_Surface *surface;
    SDL_Renderer *software;
    SDL_Window *window = NULL;
    SDL_Renderer *gpu = NULL;
    int ok = 1;
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    surface = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    software = surface ? SDL_CreateSoftwareRenderer(surface) : NULL;
    if (!software) return 1;
    if (!run(software, "software")) { fprintf(stderr, "software run failed\n"); ok = 0; }
    SDL_DestroyRenderer(software);
    SDL_DestroySurface(surface);
    {
        SDL_Window *w = SDL_CreateWindow("probe", 64, 64, SDL_WINDOW_HIDDEN);
        gpu = w ? SDL_CreateRenderer(w, "gpu") : NULL;
        if (!gpu) { fprintf(stderr, "GPU renderer unavailable\n"); ok = 0; }
        else {
            if (!run(gpu, "gpu")) { fprintf(stderr, "gpu run failed\n"); ok = 0; }
            SDL_DestroyRenderer(gpu);
        }
        SDL_DestroyWindow(w);
    }
    SDL_Quit();
    printf("probe done (ok %d)\n", ok);
    return !ok;
}
