#include <SDL3/SDL_main.h>
#include "texture.h"
#include "campaign.h"

#include <png.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static double original_component(const TvTerrain *terrain, size_t tile, int x, int y, int c)
{
    double sx = fmax(0, fmin(63, (x + .5) / 4 - .5));
    double sy = fmax(0, fmin(63, (y + .5) / 4 - .5));
    int x0 = (int)sx, y0 = (int)sy, x1 = x0 < 63 ? x0 + 1 : x0, y1 = y0 < 63 ? y0 + 1 : y0;
    const unsigned char *source = terrain->textures + tile * 4096;
    double fx = sx - x0, fy = sy - y0;
    double a = terrain->palette[source[y0 * 64 + x0] * 3 + c] * (1 - fx)
        + terrain->palette[source[y0 * 64 + x1] * 3 + c] * fx;
    double b = terrain->palette[source[y1 * 64 + x0] * 3 + c] * (1 - fx)
        + terrain->palette[source[y1 * 64 + x1] * 3 + c] * fx;
    return a * (1 - fy) + b * fy;
}

static unsigned char *detail_sample(const TvTerrain *terrain, size_t tile)
{
    unsigned char *rgba = malloc(256 * 256 * 4);
    if (!rgba) { fprintf(stderr, "Cannot allocate terrain detail sample\n"); return NULL; }
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        int edge = x < y ? x : y;
        if (255 - x < edge) edge = 255 - x;
        if (255 - y < edge) edge = 255 - y;
        double weight = edge < 8 ? ((8 - edge) * 100 / 8) / 100.0 : 0;
        for (int c = 0; c < 3; ++c) {
            double original = original_component(terrain, tile, x, y, c);
            double base = terrain->texture_sources[tile]
                ? terrain->palette[terrain->texture_sources[tile][y * 256 + x] * 3 + c] : original;
            rgba[(y * 256 + x) * 4 + c] = (unsigned char)lround(base * (1 - weight) + original * weight);
        }
        rgba[(y * 256 + x) * 4 + 3] = 255;
    }
    if (!tv_texture_terrain_detail(terrain, tile, rgba)) { free(rgba); return NULL; }
    return rgba;
}

static int check_pixels(const TvTerrain *terrain, size_t tile, const unsigned char *rgba)
{
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        CHECK(rgba[(y * 256 + x) * 4 + 3] == 255);
        if (!x || !y || x == 255 || y == 255)
            for (int c = 0; c < 3; ++c)
                CHECK(rgba[(y * 256 + x) * 4 + c]
                    == (unsigned char)lround(original_component(terrain, tile, x, y, c)));
    }
    return 0;
}

static uint64_t source_hash(const unsigned char *pixels, size_t count)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < count; ++i) hash = (hash ^ pixels[i]) * UINT64_C(1099511628211);
    return hash;
}

static int synthetic_checks(void)
{
    const struct { const char *name; unsigned char rgb[3]; } samples[] = {
        {"MARK0", {80, 120, 55}}, {"MARK1", {80, 120, 55}}, {"MARK16", {100, 95, 90}},
        {"MARK32", {210, 210, 210}}, {"CANYON0", {150, 110, 75}}, {"CANYON16", {50, 105, 50}},
        {"GOODSAND", {175, 140, 105}}, {"LAVA0", {85, 85, 85}}, {"LAVA16", {235, 90, 8}},
        {"TEXT16", {15, 100, 105}}, {"TEXT32", {140, 110, 70}}, {"TEXT48", {60, 110, 50}},
        {"ICEBASE1", {60, 110, 50}}, {"ASTROD", {150, 100, 25}}, {"FORT-FL", {175, 140, 105}},
        {"APANEL1", {120, 120, 120}}, {"TRI1", {120, 120, 120}}, {"CUSTOM", {120, 120, 120}}
    };
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    CHECK(terrain);
    terrain->texture_count = 1;
    terrain->textures = malloc(4096);
    CHECK(terrain->textures);
    memset(terrain->textures, 96, 4096);
    unsigned char *grass = NULL, *rock = NULL;
    for (size_t s = 0; s < sizeof(samples) / sizeof(samples[0]); ++s) {
        snprintf(terrain->texture_names[0], sizeof(terrain->texture_names[0]), "ART\\%s.RAW", samples[s].name);
        memcpy(terrain->palette + 96 * 3, samples[s].rgb, 3);
        unsigned char *first = detail_sample(terrain, 0), *second = detail_sample(terrain, 0);
        CHECK(first && second && !memcmp(first, second, 256 * 256 * 4));
        CHECK(!check_pixels(terrain, 0, first));
        unsigned differences = 0;
        double mean[3] = {0};
        for (int i = 0; i < 256 * 256; ++i) {
            differences += memcmp(first + i * 4, samples[s].rgb, 3) != 0;
            for (int c = 0; c < 3; ++c) mean[c] += first[i * 4 + c] / 65536.0;
        }
        if (!strcmp(samples[s].name, "TRI1")) CHECK(!differences);
        else CHECK(differences > 65536 / 4);
        for (int c = 0; c < 3; ++c) CHECK(fabs(mean[c] - samples[s].rgb[c]) < 8);
        if (s == 0) grass = first;
        else if (s == 1) {
            CHECK(!memcmp(grass, first, 256 * 256 * 4)); free(first);
        } else if (s == 2) rock = first;
        else free(first);
        free(second);
    }
    CHECK(grass && rock && memcmp(grass, rock, 256 * 256 * 4));
    free(grass); free(rock);
    const struct { const char *name; unsigned char rgb[3]; } profiles[] = {
        {"MARK16", {150, 150, 150}}, {"GOODSAND", {150, 150, 150}},
        {"MARK32", {220, 220, 220}}, {"TEXT16", {20, 120, 120}},
        {"LAVA16", {230, 80, 10}}, {"MINETEX0", {55, 130, 55}},
        {"ASTROD", {150, 100, 25}}, {"FORT-FL", {175, 140, 105}}
    };
    for (size_t s = 0; s < sizeof(profiles) / sizeof(profiles[0]); ++s) {
        memcpy(terrain->palette + 96 * 3, profiles[s].rgb, 3);
        strcpy(terrain->texture_names[0], "ART\\APANEL1.RAW");
        unsigned char *tech = detail_sample(terrain, 0);
        snprintf(terrain->texture_names[0], sizeof(terrain->texture_names[0]), "ART\\%s.RAW", profiles[s].name);
        unsigned char *material = detail_sample(terrain, 0);
        CHECK(tech && material && memcmp(tech, material, 256 * 256 * 4));
        free(tech); free(material);
    }
    strcpy(terrain->texture_names[0], "ART\\TRI1.RAW");
    terrain->texture_sources[0] = malloc(65536);
    CHECK(terrain->texture_sources[0]);
    for (int i = 0; i < 256; ++i)
        terrain->palette[i * 3] = terrain->palette[i * 3 + 1] = terrain->palette[i * 3 + 2] = (unsigned char)i;
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x)
        terrain->texture_sources[0][y * 256 + x] = (unsigned char)((x + y) % 256);
    unsigned char *native = detail_sample(terrain, 0);
    CHECK(native && !check_pixels(terrain, 0, native));
    for (int y = 8; y < 248; ++y) for (int x = 8; x < 248; ++x)
        for (int c = 0; c < 3; ++c)
            CHECK(native[(y * 256 + x) * 4 + c] == terrain->texture_sources[0][y * 256 + x]);
    free(native);
    CHECK(!tv_texture_terrain(NULL, 0) && !tv_texture_terrain(terrain, 1));
    CHECK(!tv_texture_terrain_detail(terrain, 0, NULL));
    unsigned char *ai = malloc(256 * 256 * 4), *dark = malloc(256 * 256 * 4);
    CHECK(ai && dark);
    strcpy(terrain->texture_names[0], "ART\\MARK0.RAW");
    free(terrain->texture_sources[0]); terrain->texture_sources[0] = NULL;
    memset(terrain->textures, 96, 4096);
    memcpy(terrain->palette + 96 * 3, (unsigned char[]){80, 120, 55}, 3);
    for (int i = 0; i < 256 * 256; ++i) {
        memcpy(ai + i * 4, (unsigned char[]){120, 60, 30, 255}, 4);
        memcpy(dark + i * 4, ai + i * 4, 4);
    }
    CHECK(tv_texture_terrain_detail(terrain, 0, ai));
    unsigned differences = 0;
    unsigned minimum = 255, maximum = 0;
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        const unsigned char *pixel = ai + (y * 256 + x) * 4;
        CHECK(pixel[3] == 255);
        CHECK(pixel[0] >= 93 && pixel[0] <= 153);
        CHECK(abs(pixel[0] - 2 * pixel[1]) <= 1);
        CHECK(abs(pixel[0] - 4 * pixel[2]) <= 2);
        if (pixel[0] < minimum) minimum = pixel[0];
        if (pixel[0] > maximum) maximum = pixel[0];
        if (!x || !y || x == 255 || y == 255) CHECK(!memcmp(pixel, dark + (y * 256 + x) * 4, 4));
        differences += pixel[0] != 120;
    }
    CHECK(differences > 65536 / 2);
    CHECK(minimum == 93 && maximum == 153);
    memset(terrain->palette + 96 * 3, 7, 3);
    CHECK(tv_texture_terrain_detail(terrain, 0, dark));
    for (int i = 0; i < 256 * 256; ++i)
        CHECK(!memcmp(dark + i * 4, (unsigned char[]){120, 60, 30, 255}, 4));
    free(ai); free(dark);
    tv_terrain_free(terrain); free(terrain);
    return 0;
}

static int export_sample(const char *directory, const char *level, const TvTerrain *terrain,
                          size_t tile, const unsigned char *rgba)
{
    const char *name = terrain->texture_names[tile] + 4;
    const char *samples[] = {"MARK0.RAW", "MARK1.RAW", "MARK16.RAW", "MARK32.RAW", "CANYON0.RAW",
        "CANYON16.RAW", "GOODSAND.RAW", "LAVA0.RAW", "LAVA16.RAW", "LAVA32.RAW", "TEXT16.RAW",
        "TEXT32.RAW", "TEXT48.RAW", "GBUBBLE.RAW", "ASTROD.RAW", "APANEL1.RAW", "TRI1.RAW",
        "ICEBASE1.RAW", "FORT-FL.RAW", "CHIP1A.RAW"};
    int selected = 0;
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i)
        if (!strcmp(name, samples[i])) selected = 1;
    if (!selected || strchr(level, '3') || strchr(level, '6')) return 0;
    unsigned char *pixels = malloc(512 * 256 * 4);
    CHECK(pixels);
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        unsigned char *pixel = pixels + (y * 512 + x) * 4;
        for (int c = 0; c < 3; ++c)
            pixel[c] = terrain->texture_sources[tile]
                ? terrain->palette[terrain->texture_sources[tile][y * 256 + x] * 3 + c]
                : (unsigned char)lround(original_component(terrain, tile, x, y, c));
        pixel[3] = 255;
        memcpy(pixel + 256 * 4, rgba + (y * 256 + x) * 4, 4);
    }
    char path[1024];
    CHECK(snprintf(path, sizeof(path), "%s/%s-%s.png", directory, level, name) < (int)sizeof(path));
    png_image image = {.version = PNG_IMAGE_VERSION, .width = 512, .height = 256, .format = PNG_FORMAT_RGBA};
    int ok = png_image_write_to_file(&image, path, 0, pixels, 0, NULL);
    if (!ok) fprintf(stderr, "Cannot export terrain comparison %s: %s\n", path, image.message);
    free(pixels);
    CHECK(ok);
    return 0;
}

static int campaign_checks(const char *directory)
{
    TvCampaign campaign = {0};
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    size_t levels = 0, tiles = 0;
    Uint64 start = SDL_GetPerformanceCounter();
    CHECK(terrain && tv_campaign_load("TV", &campaign));
    do {
        const char *level = tv_campaign_current(&campaign)->level_name;
        CHECK(tv_terrain_load_level("TV/CDROM.POD", level, terrain));
        unsigned char *saved = malloc(terrain->texture_count * 4096);
        CHECK(saved);
        memcpy(saved, terrain->textures, terrain->texture_count * 4096);
        for (size_t i = 0; i < terrain->texture_count; ++i) {
            uint64_t native_hash = terrain->texture_sources[i] ? source_hash(terrain->texture_sources[i], 65536) : 0;
            unsigned char *pixels = detail_sample(terrain, i);
            CHECK(pixels && !check_pixels(terrain, i, pixels));
            if (terrain->texture_sources[i]) CHECK(native_hash == source_hash(terrain->texture_sources[i], 65536));
            if (directory) CHECK(!export_sample(directory, level, terrain, i, pixels));
            free(pixels); ++tiles;
        }
        CHECK(!memcmp(saved, terrain->textures, terrain->texture_count * 4096));
        free(saved);
        printf("Procedural terrain: %s, %zu tiles validated\n", level, terrain->texture_count);
        tv_terrain_free(terrain); ++levels;
    } while (tv_campaign_next(&campaign));
    CHECK(levels == 26 && tiles > 1000 && !tv_texture_available());
    printf("%zu campaign levels, %zu tiles, %.3f seconds (including validation/export), no AI runtime\n",
           levels, tiles, (SDL_GetPerformanceCounter() - start) / (double)SDL_GetPerformanceFrequency());
    tv_campaign_free(&campaign); free(terrain);
    return 0;
}

int main(int argc, char **argv)
{
    CHECK(!tv_texture_available() && !synthetic_checks());
    if (argc > 1) {
        CHECK((argc == 2 || argc == 3) && !strcmp(argv[1], "--real-data"));
        CHECK(!campaign_checks(argc == 3 ? argv[2] : NULL));
    }
    return 0;
}
