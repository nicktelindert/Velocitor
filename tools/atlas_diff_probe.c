/* atlas_diff_probe: measure what the AI texture mode actually changed in the
   atlas the game renders. Dumps three PNGs side by side and prints pixel
   statistics: the nearest-2x original, a fresh AI upscale and the session's
   cached atlas (if present). Run locally with game data; never in the suite.
   Usage: atlas_diff_probe [pod] [level] [cache.png] [out-prefix] */
#include <SDL3/SDL_main.h>
#include "../src/TV/render/terrain_atlas.h"
#include "../src/photex/render/ai_scale.h"
#include "../src/photex/render/texture.h"
#include "../src/photex/world/terrain.h"

#include <png.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

static int write_png(const char *path, const SDL_Surface *surface)
{
    FILE *file = fopen(path, "wb");
    png_structp png;
    png_infop info;
    png_bytep *rows;
    int ok = 0, y;
    if (!file) { fprintf(stderr, "Cannot create %s\n", path); return 0; }
    png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info || setjmp(png_jmpbuf(png))) goto done;
    png_init_io(png, file);
    png_set_IHDR(png, info, (png_uint_32)surface->w, (png_uint_32)surface->h, 8,
                 PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    rows = malloc((size_t)surface->h * sizeof(*rows));
    if (!rows) goto done;
    for (y = 0; y < surface->h; ++y)
        rows[y] = (png_bytep)((const unsigned char *)surface->pixels + (size_t)y * surface->pitch);
    png_write_image(png, rows);
    png_write_end(png, info);
    free(rows);
    ok = 1;
done:
    if (png) png_destroy_write_struct(&png, info ? &info : NULL);
    fclose(file);
    return ok;
}

/* Pixel statistics of one surface against another: the comparison covers
   the overlapping region (the cached atlas is the whole grid, the probes
   are single cells at the origin). */
static void compare(const char *label, const SDL_Surface *a, const SDL_Surface *b)
{
    int width = a->w < b->w ? a->w : b->w, height = a->h < b->h ? a->h : b->h;
    size_t pixels = (size_t)width * (size_t)height, differ = 0, total_delta = 0, max_delta = 0;
    for (int y = 0; y < height; ++y) {
        const unsigned char *arow = (const unsigned char *)a->pixels + (size_t)y * a->pitch;
        const unsigned char *brow = (const unsigned char *)b->pixels + (size_t)y * b->pitch;
        for (int x = 0; x < width; ++x) {
            size_t i = (size_t)x;
        int channel_delta = 0;
        for (int c = 0; c < 3; ++c) {
            int d = abs((int)arow[i * 4 + c] - (int)brow[i * 4 + c]);
            if (d > channel_delta) channel_delta = d;
            total_delta += (size_t)d;
        }
        if (channel_delta) ++differ;
        if ((size_t)channel_delta > max_delta) max_delta = (size_t)channel_delta;
        }
    }
    printf("%s (%dx%d overlap): %zu/%zu pixels differ, average %.2f per channel, max %zu\n",
           label, width, height, differ, pixels,
           pixels ? (double)total_delta / (double)pixels / 3.0 : 0.0, max_delta);
}

int main(int argc, char **argv)
{
    const char *pod = argc > 1 ? argv[1] : "TV/CDROM.POD";
    const char *level = argc > 2 ? argv[2] : "ARTIC.LVL";
    const char *cache = argc > 3 ? argv[3] : NULL;
    const char *prefix = argc > 4 ? argv[4] : "build/atlas";
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    const int tile = TV_TILE_SIZE, pad = tv_terrain_atlas_strip_pad();
    const int stride = tv_terrain_atlas_strip_stride();
    SDL_Surface *original = NULL, *ai = NULL, *cached = NULL;
    char path[1024];
    CHECK(terrain);
    CHECK(tv_terrain_load_level(pod, level, terrain));

    /* The nearest-2x original: what the atlas would be without the AI. */
    original = tv_terrain_atlas_strip(terrain, 0, 1, 0);  /* one cell window */
    CHECK(original);
    /* ...but the atlas original is the plain tile: build it directly. */
    {
        SDL_Surface *plain = SDL_CreateSurface(tile * 2, tile * 2, SDL_PIXELFORMAT_RGBA32);
        const unsigned char *indices = terrain->textures;
        CHECK(plain);
        for (int y = 0; y < tile * 2; ++y) {
            unsigned char *row = (unsigned char *)plain->pixels + (size_t)y * plain->pitch;
            const unsigned char *source = indices + (size_t)(y / 2) * tile;
            for (int x = 0; x < tile * 2; ++x) {
                memcpy(row + 4 * x, terrain->palette + source[x / 2] * 3, 3);
                row[4 * x + 3] = 255;
            }
        }
        SDL_DestroySurface(original);
        original = plain;
    }

    /* The fresh AI upscale of the same cell (standalone): the level 4x model
        the atlas runs, one pass. */
    {
        SDL_Surface *window = tv_terrain_atlas_strip(terrain, 0, 1, 0);
        SDL_Rect interior = tv_terrain_atlas_strip_interior(0);
        SDL_Surface *upscaled = NULL;
        CHECK(window);
        upscaled = tv_ai_scale_level_4x(window);
        if (upscaled) {
            /* The 4x interior of cell 0: pad tiles in, quadrupled. */
            SDL_Rect src = tv_terrain_atlas_strip_interior_4x(0);
            ai = SDL_CreateSurface(tile * 4, tile * 4, SDL_PIXELFORMAT_RGBA32);
            CHECK(ai);
            CHECK(SDL_BlitSurface(upscaled, &src, ai, NULL));
            SDL_DestroySurface(upscaled);
        } else puts("AI upscaler unavailable (needs assets/ai/level-4x.*)");
        SDL_DestroySurface(window);
    }
    CHECK(ai);

    /* The session's cached tile or atlas, if any (.dds or .png). */
    if (cache) {
        size_t clen = strlen(cache);
        if (clen > 4 && !SDL_strcasecmp(cache + clen - 4, ".dds")) {
            TvBc7Image img = {0};
            if (tv_bc7_read_dds(cache, &img)) {
                cached = tv_bc7_decode_surface(&img);
                tv_bc7_free(&img);
            }
        } else {
            cached = tv_surface_from_png(cache);
        }
        if (!cached) printf("No cached atlas/tile at %s\n", cache);
    }

    snprintf(path, sizeof(path), "%s-original.png", prefix);
    CHECK(write_png(path, original));
    printf("Original (nearest 4x): %s\n", path);
    snprintf(path, sizeof(path), "%s-ai.png", prefix);
    CHECK(write_png(path, ai));
    printf("AI 4x: %s\n", path);
    if (cached) {
        snprintf(path, sizeof(path), "%s-cached.png", prefix);
        CHECK(write_png(path, cached));
        printf("Cached atlas: %s\n", path);
        /* The cache is the whole atlas; the first cell sits at the origin. */
        compare("cached cell 0 vs AI cell 0", cached, ai);
        compare("cached cell 0 vs original cell 0", cached, original);
    }
    compare("AI cell 0 vs original cell 0", ai, original);
    (void)pad; (void)stride;
    SDL_DestroySurface(original);
    SDL_DestroySurface(ai);
    SDL_DestroySurface(cached);
    free(terrain);
    puts("Atlas comparison written.");
    return 0;
}