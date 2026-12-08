/* ScaleFX research preview: render one terrain texture four ways at 4x -
   nearest (the original pixels), bilinear (what the GPU sampler does by
   default), a ScaleFX-style edge-directed pass (blend along edges, never
   across them) and the xBRZ reference (GPL-3.0, Zenju). Usage:
   scalefx_preview <pod> <level> <texture base name> <out.png>
   Example: scalefx_preview TV/CDROM.POD artic.lvl MARK0 build/scalefx.png */
#include "terrain.h"
#include "tv_data.h"
#include "text_resource.h"

#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct {
    unsigned char *rgba;
    int width, height;
} Image;

static int scale_factor = 4;  /* xBRZ supports 2-6; the others any positive */

static Image load_tile(const char *pod_path, const char *level, const char *texture)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    Image image = {NULL, 0, 0};
    size_t index = terrain->texture_count;
    size_t i;
    if (!tv_terrain_load_level(pod_path, level, terrain)) exit(1);
    for (i = 0; i < terrain->texture_count; ++i) {
        const char *name = terrain->texture_names[i];
        const char *base = strrchr(name, '\\');
        if (base && !strcasecmp(base + 1, texture)) { index = i; break; }
        if (!strncasecmp(name + 4, texture, strlen(texture))) { index = i; break; }
    }
    if (index == terrain->texture_count) {
        fprintf(stderr, "Texture %s not found in %s\n", texture, level);
        exit(1);
    }
    if (terrain->texture_sources[index]) {
        /* The 256x256 native source: the AI path uses this too. */
        image.width = image.height = 256;
        image.rgba = malloc(256 * 256 * 4);
        for (i = 0; i < 256 * 256; ++i) {
            unsigned char index_value = terrain->texture_sources[index][i];
            image.rgba[i * 4] = terrain->palette[index_value * 3];
            image.rgba[i * 4 + 1] = terrain->palette[index_value * 3 + 1];
            image.rgba[i * 4 + 2] = terrain->palette[index_value * 3 + 2];
            image.rgba[i * 4 + 3] = 255;
        }
    } else {
        const unsigned char *indices = terrain->textures + index * 4096;
        image.width = image.height = 64;
        image.rgba = malloc(64 * 64 * 4);
        for (i = 0; i < 64 * 64; ++i) {
            unsigned char index_value = indices[i];
            image.rgba[i * 4] = terrain->palette[index_value * 3];
            image.rgba[i * 4 + 1] = terrain->palette[index_value * 3 + 1];
            image.rgba[i * 4 + 2] = terrain->palette[index_value * 3 + 2];
            image.rgba[i * 4 + 3] = 255;
        }
    }
    tv_terrain_free(terrain);
    free(terrain);
    return image;
}

static double luma(const Image *image, int x, int y)
{
    const unsigned char *p;
    x = (x + image->width) % image->width;
    y = (y + image->height) % image->height;
    p = image->rgba + ((size_t)y * image->width + x) * 4;
    return 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
}

static const unsigned char *pixel(const Image *image, int x, int y)
{
    x = (x + image->width) % image->width;
    y = (y + image->height) % image->height;
    return image->rgba + ((size_t)y * image->width + x) * 4;
}

static void sample_bilinear(const Image *image, double sx, double sy, unsigned char *out)
{
    int x = (int)floor(sx), y = (int)floor(sy);
    double fx = sx - x, fy = sy - y;
    int c;
    for (c = 0; c < 4; ++c) {
        double value = 0;
        int row, col;
        for (row = 0; row < 2; ++row)
            for (col = 0; col < 2; ++col) {
                const unsigned char *p = pixel(image, x + col, y + row);
                double weight = (col ? fx : 1 - fx) * (row ? fy : 1 - fy);
                value += p[c] * weight;
            }
        out[c] = (unsigned char)(value < 0 ? 0 : value > 255 ? 255 : value + .5);
    }
}

/* ScaleFX-style edge-directed upscale: detect the dominant edge per source
   pixel, then blend along that edge and snap across it. */
static void scalefx(const Image *source, Image *out)
{
    int X, Y;
    int factor = scale_factor;
    out->width = source->width * factor;
    out->height = source->height * factor;
    out->rgba = malloc((size_t)out->width * out->height * 4);
    for (Y = 0; Y < out->height; ++Y)
        for (X = 0; X < out->width; ++X) {
            /* The sample position in source space, centred on pixel centres. */
            double sx = (X + .5) / factor - .5, sy = (Y + .5) / factor - .5;
            int x = (int)floor(sx), y = (int)floor(sy);
            double fx = sx - x, fy = sy - y;
            /* The edge strengths around the base pixel (wrapped, tiles tile). */
            double ex = fabs(luma(source, x + 1, y) - luma(source, x - 1, y));
            double ey = fabs(luma(source, x, y + 1) - luma(source, x, y - 1));
            double ed = fabs(luma(source, x + 1, y + 1) - luma(source, x - 1, y - 1));
            double en = fabs(luma(source, x + 1, y - 1) - luma(source, x - 1, y + 1));
            unsigned char color[4];
            double threshold = 10.0;
            if (ex > threshold && ex >= ey && ex >= ed && ex >= en) {
                /* A vertical edge: snap across it, blend along it. */
                sample_bilinear(source, x + (fx < .5 ? 0 : 1) + (fx - .5) * 0, sy, color);
                sample_bilinear(source, x + (fx < .5 ? 0 : 1), sy, color);
            } else if (ey > threshold && ey >= ed && ey >= en) {
                /* A horizontal edge: snap across it, blend along it. */
                sample_bilinear(source, sx, y + (fy < .5 ? 0 : 1), color);
            } else if (ed > threshold && ed >= en) {
                /* A NW-SE edge: blend along the NE-SW diagonal. */
                double along = (fx + fy) / 2;
                unsigned char a[4], b[4];
                sample_bilinear(source, x - 1 + 2 * along, y - 1 + 2 * along, a);
                sample_bilinear(source, x + 2 - 2 * along, y + 2 - 2 * along, b);
                memcpy(color, along < .5 ? a : b, 4);
            } else if (en > threshold) {
                /* A NE-SW edge: blend along the NW-SE diagonal. */
                double along = (fx + (1 - fy)) / 2;
                unsigned char a[4], b[4];
                sample_bilinear(source, x - 1 + 2 * along, y + 2 - 2 * along, a);
                sample_bilinear(source, x + 2 - 2 * along, y - 1 + 2 * along, b);
                memcpy(color, along < .5 ? a : b, 4);
            } else {
                /* No dominant edge: plain bilinear. */
                sample_bilinear(source, sx, sy, color);
            }
            memcpy(out->rgba + ((size_t)Y * out->width + X) * 4, color, 4);
        }
}

extern void xbrz_scale_rgba(const unsigned char *src, int width, int height, int factor,
                            unsigned char *dst);

static void scale_xbrz(const Image *source, Image *out)
{
    out->width = source->width * scale_factor;
    out->height = source->height * scale_factor;
    out->rgba = malloc((size_t)out->width * out->height * 4);
    xbrz_scale_rgba(source->rgba, source->width, source->height, scale_factor, out->rgba);
}

static void scale_nearest(const Image *source, Image *out)
{
    int X, Y;
    out->width = source->width * scale_factor;
    out->height = source->height * scale_factor;
    out->rgba = malloc((size_t)out->width * out->height * 4);
    for (Y = 0; Y < out->height; ++Y)
        for (X = 0; X < out->width; ++X)
            memcpy(out->rgba + ((size_t)Y * out->width + X) * 4,
                   pixel(source, X / scale_factor, Y / scale_factor), 4);
}

static void scale_bilinear(const Image *source, Image *out)
{
    int X, Y;
    out->width = source->width * scale_factor;
    out->height = source->height * scale_factor;
    out->rgba = malloc((size_t)out->width * out->height * 4);
    for (Y = 0; Y < out->height; ++Y)
        for (X = 0; X < out->width; ++X)
            sample_bilinear(source, (X + .5) / scale_factor - .5, (Y + .5) / scale_factor - .5,
                            out->rgba + ((size_t)Y * out->width + X) * 4);
}

int main(int argc, char **argv)
{
    const char *pod = argc > 1 ? argv[1] : "TV/CDROM.POD";
    const char *level = argc > 2 ? argv[2] : "artic.lvl";
    const char *texture = argc > 3 ? argv[3] : "MARK0.RAW";
    const char *output = argc > 4 ? argv[4] : "build/scalefx.png";
    Image source = load_tile(pod, level, texture);
    if (argc > 5) scale_factor = atoi(argv[5]);
    if (scale_factor < 2) scale_factor = 2;
    if (scale_factor > 6) scale_factor = 6;  /* the xBRZ range */
    Image nearest, bilinear, fx, xbrz;
    FILE *file;
    png_structp png;
    png_infop info;
    int panel, x, y;
    Image panels[4];
    scale_nearest(&source, &nearest);
    scale_bilinear(&source, &bilinear);
    scalefx(&source, &fx);
    scale_xbrz(&source, &xbrz);
    panels[0] = nearest;
    panels[1] = bilinear;
    panels[2] = fx;
    panels[3] = xbrz;
    file = fopen(output, "wb");
    if (!file) return 1;
    png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    info = png_create_info_struct(png);
    if (!png || !info || setjmp(png_jmpbuf(png))) return 1;
    png_init_io(png, file);
    /* The legend strip above each panel: red = nearest, green = bilinear,
       blue = ScaleFX, yellow = xBRZ. */
    png_set_IHDR(png, info, nearest.width * 4 + 12, nearest.height, 8, PNG_COLOR_TYPE_RGBA,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    {
        const unsigned char legend[4][4] = {
            {255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 0, 255}};
        unsigned char *row = malloc((size_t)(nearest.width * 4 + 12) * 4);
        for (panel = 0; panel < 4; ++panel)
            for (x = 0; x < nearest.width; ++x)
                memcpy(row + ((size_t)(panel * nearest.width + x + panel * 4)) * 4,
                       legend[panel], 4);
        png_write_row(png, row);
        free(row);
    }
    for (y = 0; y < nearest.height; ++y) {
        unsigned char *row = malloc((size_t)(nearest.width * 4 + 12) * 4);
        for (panel = 0; panel < 4; ++panel)
            for (x = 0; x < nearest.width; ++x)
                memcpy(row + ((size_t)(panel * nearest.width + x + panel * 4)) * 4,
                       panels[panel].rgba + ((size_t)y * nearest.width + x) * 4, 4);
        png_write_row(png, row);
        free(row);
    }
    png_write_end(png, info);
    fclose(file);
    printf("%s: %s %dx%d -> four %dx panels (nearest, bilinear, scalefx, xbrz)\n",
           output, texture, source.width, source.height, scale_factor);
    return 0;
}
