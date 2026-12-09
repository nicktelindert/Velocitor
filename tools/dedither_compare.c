/* De-dither comparison: the DOS art builds its colour ramps from 2x2
   checkerboards, which read as noise to the scaler. This sheet shows one
   texture per column and the pipeline variants per row, so the value of the
   de-dither pre-pass before xBRZ can be judged visually:
   ORIGINEEL 4X  - the raw pixels, nearest-scaled
   XBRZ          - the shipping chain (no de-dither, RCAS 0.5)
   DD+XBRZ       - de-dither before xBRZ, no RCAS
   DD+XBRZ+RCAS  - de-dither before xBRZ plus the RCAS sharpening
   Usage: dedither_compare <pod> <level> <out.png> [texture ...] */
#include "terrain.h"
#include "tv_data.h"

#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern unsigned char *tv_texture_xbrz_enhance(const unsigned char *source, int width,
                                              int height, int factor,
                                              const unsigned char palette[768], int masked);
extern void tv_texture_rcas_sharpness(double stops);
extern void tv_texture_rcas_before(int before);
extern void tv_texture_dedither(int mode);

enum { FACTOR = 4, PANEL = 256, LABEL_H = 16, MARGIN = 8, ROW_COUNT = 5 };
static const char *const row_names[ROW_COUNT] = {
    "ORIGINEEL 4X", "XBRZ NU", "SM50 R-NA 0.25", "SM50 R-IN 0.25", "SM50 R-IN NA 0.25"};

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
    unsigned char *rgba;   /* the PANEL-source 4x result for the current row */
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

static int side(const Tile *tile) { return tile->width * FACTOR; }

static void render_row(Tile *tile, int row)
{
    int w = side(tile);
    size_t count = (size_t)w * w;
    free(tile->rgba);
    tile->rgba = malloc(count * 4);
    if (!tile->rgba) { fprintf(stderr, "Cannot allocate the panel\n"); exit(1); }
    if (row == 0) {
        /* The raw pixels, nearest-scaled. */
        for (int y = 0; y < w; ++y)
            for (int x = 0; x < w; ++x) {
                unsigned index = tile->indices[y / FACTOR * tile->width + x / FACTOR];
                unsigned char *pixel = tile->rgba + ((size_t)y * w + x) * 4;
                memcpy(pixel, tile->palette + index * 3, 3);
                pixel[3] = 255;
            }
        return;
    }
    /* Row 1 is the old shipping chain; rows 2-4 are the new default (50%
       denoise + RCAS 0.25 after the scale), with the RCAS pass moved before
       the scaler in rows 3-4 (row 4 runs it in both places). */
    tv_texture_dedither(row >= 2 ? 3 : 0);
    tv_texture_rcas_before(row >= 3);
    tv_texture_rcas_sharpness(row == 1 ? 0.5 : 0.25);
    {
        unsigned char *pixels = tv_texture_xbrz_enhance(tile->indices, tile->width,
                                                        tile->height, FACTOR,
                                                        tile->palette, 0);
        if (!pixels) { fprintf(stderr, "Cannot enhance the tile\n"); exit(1); }
        memcpy(tile->rgba, pixels, count * 4);
        free(pixels);
    }
}

static void panel_pixel(const Tile *tile, int x, int y, unsigned char *out)
{
    int w = side(tile);
    int sx = x * w / PANEL, sy = y * w / PANEL;
    memcpy(out, tile->rgba + ((size_t)sy * w + sx) * 4, 3);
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
    const char *output = argc > 3 ? argv[3] : "build/dedither-compare.png";
    static const char *const default_textures[] = {"MARK0.RAW", "ICEG0.RAW", "MARK16.RAW"};
    const char *textures[8];
    Tile tiles[8];
    int texture_count = argc > 4 ? argc - 4 : 3;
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
    sheet_width = MARGIN + texture_count * (PANEL + MARGIN);
    sheet_height = MARGIN + LABEL_H + ROW_COUNT * (LABEL_H + PANEL + MARGIN);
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
    /* The whole sheet is composed first: the glyphs span several rows. */
    {
        unsigned char *sheet = malloc((size_t)sheet_width * sheet_height * 4);
        if (!sheet) return 1;
        for (y = 0; y < sheet_height; ++y) {
            unsigned char *line = sheet + (size_t)y * sheet_width * 4;
            for (x = 0; x < sheet_width; ++x) {
                line[4 * x] = line[4 * x + 1] = line[4 * x + 2] = 24;
                line[4 * x + 3] = 255;
            }
        }
        for (column = 0; column < texture_count; ++column)
            draw_text(sheet, sheet_width, MARGIN + column * (PANEL + MARGIN),
                      MARGIN + (column + 1) * (PANEL + MARGIN) - MARGIN,
                      MARGIN, 2, textures[column], (unsigned char[]){172, 216, 164});
        for (row = 0; row < ROW_COUNT; ++row) {
            int top = MARGIN + LABEL_H + row * (LABEL_H + PANEL + MARGIN);
            draw_text(sheet, sheet_width, MARGIN, sheet_width - MARGIN, top, 2,
                      row_names[row],
                      row == 1 ? (unsigned char[]){226, 137, 65}
                               : (unsigned char[]){255, 255, 255});
            for (column = 0; column < texture_count; ++column) {
                render_row(&tiles[column], row);
                for (y = 0; y < PANEL; ++y)
                    for (x = 0; x < PANEL; ++x)
                        panel_pixel(&tiles[column], x, y,
                                    sheet + ((size_t)(top + LABEL_H + y) * sheet_width
                                             + MARGIN + column * (PANEL + MARGIN) + x) * 4);
            }
        }
        for (y = 0; y < sheet_height; ++y)
            png_write_row(png, sheet + (size_t)y * sheet_width * 4);
        free(sheet);
    }
    png_write_end(png, info);
    fclose(file);
    printf("%s: %d textures x %d pipeline rows (ORIGINEEL, XBRZ NU, SM50 R-NA 0.25,"
           " SM50 R-IN 0.25, SM50 R-IN NA 0.25; R-IN = RCAS vóór de scaler)\n",
           output, texture_count, ROW_COUNT);
    return 0;
}
