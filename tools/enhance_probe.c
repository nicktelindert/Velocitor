/* GPU enhancement probe: mimics the real game's texture path (a GPU scene
   plus tv_texture_indexed) and captures the original and resolved textures
   to BMP files for visual inspection. Usage:
   enhance_probe <out-original.bmp> <out-enhanced.bmp> */
#include "gpu_scene.h"
#include "texture.h"
#include "render_readback.h"

#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *original_out = argc > 1 ? argv[1] : "/tmp/probe-original.bmp";
    const char *enhanced_out = argc > 2 ? argv[2] : "/tmp/probe-enhanced.bmp";
    char directory[] = "/tmp/velocitor-enhance-probe-XXXXXX";
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    TvGpuScene *scene = NULL;
    unsigned char source[64 * 64], palette[768];
    unsigned char pixels[256 * 256 * 4];
    SDL_Surface *surface = NULL;
    SDL_Texture *texture = NULL, *resolved = NULL;
    int ok = 0;
    /* A structured test tile: colour bars, a dark checker and a bright disc,
       so edge behaviour and brightness are easy to judge. */
    for (int i = 0; i < 256; ++i) {
        palette[i * 3] = (unsigned char)(i * 7 % 256);
        palette[i * 3 + 1] = (unsigned char)(i * 13 % 256);
        palette[i * 3 + 2] = (unsigned char)(i * 29 % 256);
    }
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
        int index;
        if (y < 16) index = (unsigned char)(x * 4);              /* horizontal ramp */
        else if (y < 32) index = (unsigned char)((x / 8 % 2) * 200 + 20); /* vertical bars */
        else if (y < 48) {                                       /* checker */
            int dx = x % 8 < 4, dy = (y - 32) % 8 < 4;
            index = (unsigned char)(dx != dy ? 30 : 220);
        } else {                                                 /* disc */
            int dx = x - 32, dy = y - 40;
            index = dx * dx + dy * dy < 100 ? 250 : 5;
        }
        source[y * 64 + x] = (unsigned char)index;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) goto done;
    window = SDL_CreateWindow("enhance probe", 256, 256, SDL_WINDOW_HIDDEN);
    if (!window) goto done;
    renderer = SDL_CreateRenderer(window, "gpu");
    if (!renderer) goto done;
    if (argc > 3 && !strcmp(argv[3], "present-first")) {
        /* Mimic the real game: render and present a frame before any
           texture enhancement runs. */
        if (!SDL_SetRenderDrawColor(renderer, 40, 40, 40, 255) || !SDL_RenderClear(renderer)
            || !SDL_RenderPresent(renderer)) goto done;
        SDL_Delay(100);
    }
    scene = tv_gpu_scene_create(renderer);
    if (!scene) goto done;
    if (!mkdtemp(directory) || !tv_texture_init(directory)) goto done;
    if (!tv_texture_select(1)) goto done;
    texture = tv_texture_indexed(renderer, source, 64, 64, palette, 0, 0);
    if (!texture) goto done;
    resolved = tv_texture_resolve(texture);
    {
        SDL_PropertiesID props = SDL_GetTextureProperties(resolved);
        printf("resolved %s the original; size %dx%d\n", resolved != texture ? "differs from" : "is",
            (int)SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_WIDTH_NUMBER, -1),
            (int)SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_HEIGHT_NUMBER, -1));
    }
    /* Capture the resolved (enhanced) texture. */
    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)
        || !SDL_RenderTexture(renderer, resolved, NULL, NULL)
        || !tv_render_read_rgba(renderer, NULL, pixels, 256 * 4)) goto done;
    surface = SDL_CreateSurface(256, 256, SDL_PIXELFORMAT_RGBA32);
    if (!surface) goto done;
    memcpy(surface->pixels, pixels, 256 * 256 * 4);
    if (!SDL_SaveBMP(surface, enhanced_out)) goto done;
    /* Capture the original texture scaled up by the same factor for comparison. */
    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)
        || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)
        || !SDL_RenderTexture(renderer, texture, NULL, NULL)
        || !tv_render_read_rgba(renderer, NULL, pixels, 256 * 4)) goto done;
    memcpy(surface->pixels, pixels, 256 * 256 * 4);
    if (!SDL_SaveBMP(surface, original_out)) goto done;
    printf("saved %s and %s\n", original_out, enhanced_out);
    ok = 1;
done:
    if (!ok) fprintf(stderr, "probe failed: %s\n", SDL_GetError());
    SDL_DestroySurface(surface);
    SDL_DestroyTexture(texture);
    tv_gpu_scene_destroy(scene);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return ok ? 0 : 1;
}
