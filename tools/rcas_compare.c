/* RCAS sharpness comparison: render terrain tiles at 4x xBRZ with several
   RCAS sharpness settings in one labelled sheet, so the optimal strength can
   be picked visually. The rows carry the strength in the label; the columns
   are the requested textures. Usage:
   rcas_compare <pod> <level> <out.png> [texture ...]
   Example: rcas_compare TV/CDROM.POD artic.lvl build/rcas-compare.png
            MARK0.RAW GOODSAND.RAW CNOMTNL.RAW */
#include "terrain.h"
#include "tv_data.h"

#include <png.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern unsigned char *tv_texture_xbrz_enhance(const unsigned char *source, int width,
                                              int height, int factor,
                                              const unsigned char palette[768], int masked);
extern void tv_texture_rcas_sharpness(double stops);

enum { FACTOR = 4, PANEL = 256, LABEL_H = 16, MARGIN = 8 };
/* The RCAS sharpness in stops runs INVERTED: 0 is the FSR maximum and
   higher is milder (the kernel scales the lobe by 2^-stops). The rows go
   from mild to sharp; a negative sharpness pushes past the FSR default and
   -1 renders the plain xBRZ result (no RCAS pass at all). */
static const double strengths[] = {-1, 1.0, 0.75, 0.5, 0.25, 0.0, -0.5};
static const char *const strength_names[] = {
    "RCAS UIT", "RCAS 1.00", "RCAS 0.75", "RCAS 0.50 NU", "RCAS 0.25",
    "RCAS 0.00 MAX", "RCAS -0.50"};
/* The row carrying the shipping default (0.5 stops) is highlighted. */
enum { DEFAULT_ROW = 3 };

/* The status-bar glyph set from the HUD: 5x5 bitmaps, column-major bits. */
static const char *const font_chars = "0123456789,-.TGCUNXIDOSHKB RPAFLY";
static const unsigned char font_glyphs[][5] = {
    {31,17,17,17,31},{0,18,31,16,0},{29,21,21,21,23},{17,21,21,21,31},
    {7,4,4,4,31},{23,21,21,21,29},{31,21,21,21,29},{1,1,1,1,31},
    {31,21,21,21,31},{23,21,21,21,31},{0,16,8,0,0},{4,4,4,4,4},
    {0,16,16,0,0},{1,1,31,1,1},{31,17,21,21,29},{14,17,17,17,17},
    {31,16,16,16,31},{31,2,4,8,31},{17,10,4,10,17},{0,17,31,17,0},
    {31,17,17,10,4},        {31,17,17,17,31},{23,21,21,21,29},{31,4,4,4,31},{31,4,10,17,0},
    {31,21,21,21,10},{0,0,0,0,0},{31,5,13,21,18},
    {31,5,5,5,2},{30,5,5,5,30},{31,5,5,5,1},{31,16,16,16,16},{3,4,24,4,3}
};

typedef struct {
    unsigned char *rgba;   /* the 4x xBRZ result for the current strength */
    unsigned char *reference;  /* the plain xBRZ result (no RCAS) */
    unsigned char indices[65536];
    unsigned char palette[768];
    int width, height, native;
} Tile;

static int load_tile(const char *pod_path, const char *level, const char *texture, Tile *tile)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    size_t index = 0, i;
    int found = 0;
    if (!terrain || !tv_terrain_load_level(pod_path, level, terrain)) return 0;
    for (i = 0; i < terrain->texture_count && !found; ++i) {
        const char *name = terrain->texture_names[i];
        const char *base = strrchr(name, '\\');
        if ((base && !strcasecmp(base + 1, texture))
            || !strncasecmp(name + 4, texture, strlen(texture))) {
            index = i;
            found = 1;
        }
    }
    if (!found) {
        fprintf(stderr, "Texture %s not found in %s\n", texture, level);
        tv_terrain_free(terrain);
        free(terrain);
        return 0;
    }
    memcpy(tile->palette, terrain->palette, 768);
    if (terrain->texture_sources[index]) {
        tile->native = 1;
        tile->width = tile->height = 256;
        memcpy(tile->indices, terrain->texture_sources[index], 65536);
    } else {
        tile->native = 0;
        tile->width = tile->height = 64;
        memcpy(tile->indices, terrain->textures + index * 4096, 4096);
    }
    tv_terrain_free(terrain);
    free(terrain);
    return 1;
}

static void render_tile(Tile *tile, double strength)
{
    unsigned char *pixels;
    tv_texture_rcas_sharpness(strength);
    pixels = tv_texture_xbrz_enhance(tile->indices, tile->width, tile->height,
                                     FACTOR, tile->palette, 0);
    if (!pixels) { fprintf(stderr, "Cannot enhance the tile\n"); exit(1); }
    free(tile->rgba);
    tile->rgba = pixels;
}

/* One sheet pixel: nearest-sample the 4x panel down to PANEL when the source
   is a 256x256 native (its 4x result is 1024 wide). */
static void panel_pixel(const Tile *tile, int x, int y, unsigned char *out)
{
    int side = tile->width * FACTOR;
    int sx = x * side / PANEL, sy = y * side / PANEL;
    memcpy(out, tile->rgba + ((size_t)sy * side + sx) * 4, 3);
    out[3] = 255;
}

/* Draw a label into the sheet: y is the top of the label strip, the text is
   clipped to [origin_x, max_x). */
static void draw_text(unsigned char *sheet, int stride, int origin_x, int max_x,
                      int y, int scale, const char *text, const unsigned char color[3])
{
    size_t i;
    for (i = 0; text[i]; ++i) {
        const char *found = strchr(font_chars, text[i]);
        int col, bit;
        if (!found) continue;
        for (col = 0; col < 5; ++col)
            for (bit = 0; bit < 5; ++bit)
                if ((font_glyphs[found - font_chars][col] >> bit) & 1) {
                    int dx, dy;
                    for (dy = 0; dy < scale; ++dy)
                        for (dx = 0; dx < scale; ++dx) {
                            int px = origin_x + (int)i * 6 * scale + col * scale + dx;
                            int py = y + bit * scale + dy;
                            if (px >= 0 && px < max_x)
                                memcpy(sheet + ((size_t)py * stride + px) * 4,
                                       (unsigned char[]){color[0], color[1], color[2], 255}, 4);
                        }
                }
    }
}

int main(int argc, char **argv)
{
    const char *pod = argc > 1 ? argv[1] : "TV/CDROM.POD";
    const char *level = argc > 2 ? argv[2] : "artic.lvl";
    const char *output = argc > 3 ? argv[3] : "build/rcas-compare.png";
    static const char *const default_textures[] = {"MARK0.RAW", "GOODSAND.RAW", "CNOMTNL.RAW"};
    const char *textures[8];
    Tile tiles[8];
    int texture_count = argc > 4 ? argc - 4 : 3;
    int rows = (int)(sizeof(strengths) / sizeof(*strengths));
    int sheet_width, sheet_height, row, column, x, y;
    FILE *file;
    png_structp png;
    png_infop info;
    if (argc > 4) for (int i = 0; i < texture_count; ++i) textures[i] = argv[4 + i];
    else for (int i = 0; i < texture_count; ++i) textures[i] = default_textures[i];
    if (texture_count > 8) texture_count = 8;
    for (int i = 0; i < texture_count; ++i) {
        memset(&tiles[i], 0, sizeof(tiles[i]));
        if (!load_tile(pod, level, textures[i], &tiles[i])) return 1;
        if (tiles[i].native)
            fprintf(stderr, "%s is a 256x256 native; its panel shows the 4x result at 1:4\n",
                    textures[i]);
    }
    /* The reference row: plain xBRZ without RCAS, kept per tile so every
       row's visual change is measurable against it. */
    for (column = 0; column < texture_count; ++column) {
        Tile *tile = &tiles[column];
        size_t size = (size_t)tile->width * FACTOR * tile->height * FACTOR * 4;
        render_tile(tile, -1);
        tile->reference = malloc(size);
        if (!tile->reference) return 1;
        memcpy(tile->reference, tile->rgba, size);
    }
    sheet_width = MARGIN + texture_count * (PANEL + MARGIN);
    sheet_height = MARGIN + LABEL_H + rows * (LABEL_H + PANEL + MARGIN);
    file = fopen(output, "wb");
    if (!file) return 1;
    png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    info = png_create_info_struct(png);
    if (!png || !info || setjmp(png_jmpbuf(png))) return 1;
    png_init_io(png, file);
    png_set_IHDR(png, info, (png_uint_32)sheet_width, (png_uint_32)sheet_height, 8,
                 PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    /* The whole sheet is composed first: the glyphs span several rows, so a
       per-row buffer cannot hold them. */
    {
        unsigned char *sheet = malloc((size_t)sheet_width * sheet_height * 4);
        char labels[rows][40];
        if (!sheet) return 1;
        for (y = 0; y < sheet_height; ++y) {
            unsigned char *line = sheet + (size_t)y * sheet_width * 4;
            for (x = 0; x < sheet_width; ++x) {
                line[4 * x] = line[4 * x + 1] = line[4 * x + 2] = 24;
                line[4 * x + 3] = 255;
            }
        }
        /* The texture names above the first panel row. */
        for (column = 0; column < texture_count; ++column)
            draw_text(sheet, sheet_width, MARGIN + column * (PANEL + MARGIN),
                      MARGIN + (column + 1) * (PANEL + MARGIN) - MARGIN,
                      MARGIN, 2, textures[column], (unsigned char[]){172, 216, 164});
        /* Each strength row is rendered right before it is composed: the
           tiles share one buffer, so rows cannot be pre-rendered. The label
           carries the measured mean change against the plain xBRZ row. */
        for (row = 0; row < rows; ++row) {
            int top = MARGIN + LABEL_H + row * (LABEL_H + PANEL + MARGIN);
            double delta = 0;
            if (row) {
                size_t counted = 0;
                for (column = 0; column < texture_count; ++column) {
                    Tile *tile = &tiles[column];
                    size_t pixels = (size_t)tile->width * FACTOR * tile->height * FACTOR;
                    render_tile(tile, strengths[row]);
                    for (size_t i = 0; i < pixels; ++i)
                        delta += fabs(tile->rgba[i * 4] - tile->reference[i * 4])
                              + fabs(tile->rgba[i * 4 + 1] - tile->reference[i * 4 + 1])
                              + fabs(tile->rgba[i * 4 + 2] - tile->reference[i * 4 + 2]);
                    counted += pixels;
                }
                delta = delta / (counted * 3.0);
            }
            snprintf(labels[row], sizeof(labels[row]), row ? "%s D%.1f" : "%s",
                     strength_names[row], delta);
            printf("%s: mean change %.2f per channel\n", labels[row], delta);
            draw_text(sheet, sheet_width, MARGIN, sheet_width - MARGIN, top, 2,
                      labels[row],
                      row == DEFAULT_ROW ? (unsigned char[]){226, 137, 65}
                                         : (unsigned char[]){255, 255, 255});
            for (column = 0; column < texture_count; ++column)
                for (y = 0; y < PANEL; ++y)
                    for (x = 0; x < PANEL; ++x)
                        panel_pixel(&tiles[column], x, y,
                                    sheet + ((size_t)(top + LABEL_H + y) * sheet_width
                                             + MARGIN + column * (PANEL + MARGIN) + x) * 4);
        }
        for (y = 0; y < sheet_height; ++y)
            png_write_row(png, sheet + (size_t)y * sheet_width * 4);
        free(sheet);
    }
    png_write_end(png, info);
    fclose(file);
    printf("%s: %d textures x %d strengths at %dx (rows mild -> sharp, stops are"
           " inverted: 0 = maximum)\n", output, texture_count, rows, FACTOR);
    return 0;
}
