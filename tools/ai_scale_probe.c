/* ai_scale_probe: run the load-time AI 2x upscaler over one frontend
   artwork and save the original (nearest 2x) next to the AI result as PNGs
   in the build directory, for the visual quality check.
   Usage: ai_scale_probe [pod] [resource] [palette] [out-prefix] [width] [height] */
#include <SDL3/SDL_main.h>
#include "ai_scale.h"
#include "tv_data.h"

#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int write_png(const char *path, int width, int height, const unsigned char *rgba)
{
    FILE *file = fopen(path, "wb");
    png_structp png;
    png_infop info;
    int ok = 0;
    if (!file) return 0;
    png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info || setjmp(png_jmpbuf(png))) goto done;
    png_init_io(png, file);
    png_set_IHDR(png, info, (png_uint_32)width, (png_uint_32)height, 8,
                 PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    for (int y = 0; y < height; ++y)
        png_write_row(png, rgba + (size_t)y * width * 4);
    png_write_end(png, info);
    ok = 1;
done:
    if (png) png_destroy_write_struct(&png, info ? &info : NULL);
    fclose(file);
    return ok;
}

/* Nearest-neighbour 2x, the baseline the AI result is judged against. */
static unsigned char *nearest_2x(const unsigned char *rgba, int width, int height)
{
    int wide = width * 2;
    unsigned char *out = malloc((size_t)wide * height * 2 * 4);
    if (!out) return NULL;
    for (int y = 0; y < height * 2; ++y) {
        const unsigned char *row = rgba + (size_t)(y / 2) * width * 4;
        unsigned char *out_row = out + (size_t)y * wide * 4;
        for (int x = 0; x < wide; ++x) {
            const unsigned char *px = row + (size_t)(x / 2) * 4;
            memcpy(out_row + (size_t)x * 4, px, 4);
        }
    }
    return out;
}

int main(int argc, char **argv)
{
    const char *pod_path = argc > 1 ? argv[1] : "TV/STARTUP.POD";
    const char *resource = argc > 2 ? argv[2] : "ART\\TITLE.RAW";
    const char *palette_name = argc > 3 ? argv[3] : "ART\\VGA.ACT";
    const char *prefix = argc > 4 ? argv[4] : "build/ai-scale";
    int width = argc > 5 ? atoi(argv[5]) : 320;
    int height = argc > 6 ? atoi(argv[6]) : 200;
    TvPod pod = {0};
    const TvPodEntry *entry;
    unsigned char *pixels = NULL, palette[768];
    SDL_Surface *surface = NULL, *scaled = NULL;
    unsigned char *baseline = NULL;
    int ok = 1;
    if (width <= 0 || height <= 0) { fprintf(stderr, "Invalid size\n"); return 1; }
    if (!tv_pod_read(pod_path, &pod)) { fprintf(stderr, "Cannot open %s\n", pod_path); return 1; }
    entry = tv_pod_find(&pod, resource);
    if (!entry || entry->size != (unsigned)width * height) {
        fprintf(stderr, "Resource %s is missing or not %dx%d\n", resource, width, height);
        return 1;
    }
    pixels = malloc(entry->size);
    {
        const TvPodEntry *palette_entry = tv_pod_find(&pod, palette_name);
        if (!pixels || !palette_entry || palette_entry->size != 768
            || !tv_pod_read_entry(pod_path, entry, pixels, entry->size)
            || !tv_pod_read_entry(pod_path, palette_entry, palette, 768)) {
            fprintf(stderr, "Cannot read %s or %s\n", resource, palette_name);
            return 1;
        }
    }
    surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) { fprintf(stderr, "Cannot allocate surface\n"); return 1; }
    for (int i = 0; i < width * height; ++i) {
        unsigned char *px = (unsigned char *)surface->pixels + (size_t)i * 4;
        memcpy(px, palette + (size_t)pixels[i] * 3, 3);
        /* Palette index 0 is the transparent mask colour in the UI bitmaps
           (the HUD dial interior); the artwork itself is fully opaque. */
        px[3] = pixels[i] ? 255 : 0;
    }
    baseline = nearest_2x(surface->pixels, width, height);
    if (!baseline) { fprintf(stderr, "Cannot allocate baseline\n"); return 1; }
    {
        char path[1024];
        snprintf(path, sizeof(path), "%s-original.png", prefix);
        if (!write_png(path, width * 2, height * 2, baseline)) { fprintf(stderr, "Cannot write %s\n", path); ok = 0; }
        else printf("Original (nearest 2x): %s\n", path);
    }
    scaled = tv_ai_scale_2x(surface);
    if (!scaled) {
        fprintf(stderr, "AI upscaler unavailable; no comparison written\n");
        return 1;
    }
    {
        char path[1024];
        snprintf(path, sizeof(path), "%s-ai.png", prefix);
        if (!write_png(path, width * 2, height * 2, scaled->pixels)) { fprintf(stderr, "Cannot write %s\n", path); ok = 0; }
        else printf("AI 2x: %s\n", path);
    }
    printf("AI upscaler: %dx%d -> %dx%d\n", width, height, scaled->w, scaled->h);
    SDL_DestroySurface(scaled);
    SDL_DestroySurface(surface);
    free(baseline);
    free(pixels);
    tv_pod_free(&pod);
    tv_ai_shutdown();
    return ok ? 0 : 1;
}
