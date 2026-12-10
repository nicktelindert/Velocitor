/* Dither analysis: measures the spatial structure of the palette jitter in
   terrain textures, so the right de-dither strategy can be picked. The
   decisive question is whether the dither is periodic (an ordered/Bayer
   pattern, which a filter can invert) or aperiodic (error diffusion, which
   only responds to edge-preserving denoising).
   Usage: dither_analyze <pod> <level> <texture> [...] */
#include "terrain.h"
#include "tv_data.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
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

static int rgb_distance(const unsigned char *palette, int a, int b)
{
    int d[3], max = 0, c;
    for (c = 0; c < 3; ++c) {
        d[c] = abs(palette[a * 3 + c] - palette[b * 3 + c]);
        if (d[c] > max) max = d[c];
    }
    return max;
}

static void analyze(const char *texture, const Tile *tile)
{
    int w = tile->width, h = tile->height;
    const unsigned char *ix = tile->indices;
    int used[256] = {0}, distinct = 0;
    size_t x, y, lag;
    /* Horizontal/vertical alternation and the ramp-jitter share. */
    size_t h_pairs = 0, h_diff = 0, h_ramp = 0, v_pairs = 0, v_diff = 0, v_ramp = 0;
    /* 2x2 checkerboards per phase, and any two-colour 2x2 block. */
    size_t checker[2][2] = {{0, 0}, {0, 0}}, two_colour = 0, blocks = 0;
    /* Aligned 4x4 blocks with exactly two colours, split by the colour ratio. */
    size_t quad_blocks = 0, quad_two = 0, quad_checker = 0;
    /* The differ-map autocorrelation at lags 1..8 (periodicity test). */
    double h_corr[8] = {0}, v_corr[8] = {0};
    unsigned char *h_map = malloc((size_t)w * h), *v_map = malloc((size_t)w * h);
    double h_mean, v_mean;

    for (size_t i = 0; i < (size_t)w * h; ++i) used[ix[i]] = 1;
    for (int i = 0; i < 256; ++i) distinct += used[i];
    for (y = 0; y < (size_t)h; ++y)
        for (x = 0; x + 1 < (size_t)w; ++x) {
            int a = ix[y * w + x], b = ix[y * w + x + 1];
            ++h_pairs;
            if (a != b) {
                ++h_diff;
                if (rgb_distance(tile->palette, a, b) <= 48) ++h_ramp;
            }
        }
    for (y = 0; y + 1 < (size_t)h; ++y)
        for (x = 0; x < (size_t)w; ++x) {
            int a = ix[y * w + x], b = ix[(y + 1) * w + x];
            ++v_pairs;
            if (a != b) {
                ++v_diff;
                if (rgb_distance(tile->palette, a, b) <= 48) ++v_ramp;
            }
        }
    for (y = 0; y + 1 < (size_t)h; ++y)
        for (x = 0; x + 1 < (size_t)w; ++x) {
            int a = ix[y * w + x], b = ix[y * w + x + 1];
            int c = ix[(y + 1) * w + x], d = ix[(y + 1) * w + x + 1];
            ++blocks;
            if (a == d && b == c && a != b) ++checker[y & 1][x & 1];
            if ((a == d && b == c && a != b) || (a == b && c == d && a != c)
                || (a == c && b == d && a != b))
                ++two_colour;
        }
    for (y = 0; y + 3 < (size_t)h; y += 4)
        for (x = 0; x + 3 < (size_t)w; x += 4) {
            int colours[16], count = 0, i, j;
            ++quad_blocks;
            for (i = 0; i < 16; ++i) {
                int value = ix[(y + i / 4) * w + x + i % 4];
                for (j = 0; j < count && colours[j] != value; ++j) {}
                if (j == count) colours[count++] = value;
            }
            if (count != 2) continue;
            ++quad_two;
            /* The checkerboard split inside the 4x4 block. */
            {
                int a = 0, b = 0;
                for (i = 0; i < 16; ++i) {
                    int value = ix[(y + i / 4) * w + x + i % 4];
                    if (value == colours[0]) a += (i + i / 4) & 1;
                    else b += (i + i / 4) & 1;
                }
                if ((a == 0 && b == 8) || (b == 0 && a == 8)) ++quad_checker;
            }
        }
    /* The differ maps and their autocorrelation: a periodic dither keeps
       correlating at its period, error diffusion does not. */
    for (y = 0; y < (size_t)h; ++y)
        for (x = 0; x + 1 < (size_t)w; ++x)
            h_map[y * w + x] = ix[y * w + x] != ix[y * w + x + 1];
    for (y = 0; y + 1 < (size_t)h; ++y)
        for (x = 0; x < (size_t)w; ++x)
            v_map[y * w + x] = ix[y * w + x] != ix[(y + 1) * w + x];
    h_mean = (double)h_diff / ((size_t)h * (w - 1));
    v_mean = (double)v_diff / ((size_t)(h - 1) * w);
    for (lag = 1; lag < 8; ++lag) {
        double hs = 0, vs = 0;
        size_t hn = 0, vn = 0;
        for (y = 0; y < (size_t)h; ++y)
            for (x = 0; x + 1 + (ptrdiff_t)lag < (size_t)w; ++x) {
                hs += (double)h_map[y * w + x] * h_map[y * w + x + lag];
                ++hn;
            }
        for (y = 0; y + 1 + (ptrdiff_t)lag < (size_t)h; ++y)
            for (x = 0; x < (size_t)w; ++x) {
                vs += (double)v_map[y * w + x] * v_map[(y + lag) * w + x];
                ++vn;
            }
        h_corr[lag - 1] = hn ? hs / hn / (h_mean * h_mean + 1e-9) - 1.0 : 0;
        v_corr[lag - 1] = vn ? vs / vn / (v_mean * v_mean + 1e-9) - 1.0 : 0;
    }
    printf("%s (%dx%d%s): %d colours\n", texture, w, h, tile->native ? ", native" : "",
           distinct);
    printf("  alternation: horizontal %.1f%% (ramp-pairs %.1f%% of all), vertical %.1f%%"
           " (ramp %.1f%%)\n", 100.0 * h_diff / h_pairs, 100.0 * h_ramp / h_pairs,
           100.0 * v_diff / v_pairs, 100.0 * v_ramp / v_pairs);
    printf("  2x2 checkerboards: %zu of %zu blocks (%.2f%%); per phase"
           " even/even %zu, odd/even %zu, even/odd %zu, odd/odd %zu\n",
           checker[0][0] + checker[0][1] + checker[1][0] + checker[1][1], blocks,
           100.0 * (checker[0][0] + checker[0][1] + checker[1][0] + checker[1][1]) / blocks,
           checker[0][0], checker[1][0], checker[0][1], checker[1][1]);
    printf("  two-colour 2x2 blocks (any layout): %zu (%.2f%%)\n", two_colour,
           100.0 * two_colour / blocks);
    printf("  aligned 4x4 blocks: %zu, exactly two colours %zu, checker split %zu\n",
           quad_blocks, quad_two, quad_checker);
    printf("  differ autocorrelation (normalised excess, ~0 = aperiodic):\n");
    printf("    horizontal:");
    for (lag = 0; lag < 8; ++lag) printf(" L%zu %+ .2f", lag + 1, h_corr[lag]);
    printf("\n    vertical:  ");
    for (lag = 0; lag < 8; ++lag) printf(" L%zu %+ .2f", lag + 1, v_corr[lag]);
    printf("\n");
    free(h_map);
    free(v_map);
}

int main(int argc, char **argv)
{
    const char *pod = argc > 1 ? argv[1] : "TV/CDROM.POD";
    const char *level = argc > 2 ? argv[2] : "artic.lvl";
    static const char *const default_textures[] = {
        "MARK0.RAW", "ICEG0.RAW", "MARK16.RAW", "ICEBASE1.RAW"};
    const char *textures[16];
    int texture_count = argc > 3 ? argc - 3 : 4;
    if (argc > 3) for (int i = 0; i < texture_count; ++i) textures[i] = argv[3 + i];
    else for (int i = 0; i < texture_count; ++i) textures[i] = default_textures[i];
    if (texture_count > 16) texture_count = 16;
    for (int i = 0; i < texture_count; ++i) {
        Tile tile = {0};
        if (!load_tile(pod, level, textures[i], &tile)) return 1;
        analyze(textures[i], &tile);
    }
    return 0;
}
