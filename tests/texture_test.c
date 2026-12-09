#include <SDL3/SDL_main.h>
#include "texture.h"

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

static int fog_checks(void)
{
    unsigned char palette[768], identity[256], solid[256], rgba[16], output[16];
    for (int i = 0; i < 256; ++i) {
        palette[i * 3] = palette[i * 3 + 1] = palette[i * 3 + 2] = (unsigned char)i;
        identity[i] = (unsigned char)i; solid[i] = 100;
    }
    for (int i = 0; i < 16; ++i) rgba[i] = (unsigned char)(i * 13);
    tv_texture_fog(rgba, output, 4, palette, identity);
    CHECK(!memcmp(rgba, output, sizeof(rgba)));
    tv_texture_fog(rgba, output, 4, palette, solid);
    for (int i = 0; i < 4; ++i) {
        CHECK(output[i * 4] == 100 && output[i * 4 + 1] == 100 && output[i * 4 + 2] == 100);
        CHECK(output[i * 4 + 3] == rgba[i * 4 + 3]);
    }
    return 0;
}

static int enhance_checks(const char *root)
{
    unsigned char source[16 * 16], palette[768], changed_palette[768];
    unsigned char *base, *again, *masked, *changed;
    (void)root;
    for (int i = 0; i < 256; ++i) {
        palette[i * 3] = (unsigned char)i;
        palette[i * 3 + 1] = (unsigned char)(255 - i);
        palette[i * 3 + 2] = (unsigned char)(i / 2);
        source[i] = (unsigned char)((i % 16 + i / 16 * 7) % 256);
    }
    CHECK(tv_texture_available());
    base = tv_texture_enhance(source, 16, 16, palette, 0);
    CHECK(base);
    again = tv_texture_enhance(source, 16, 16, palette, 0);
    CHECK(again && !memcmp(base, again, 64 * 64 * 4));
    free(again);
    masked = tv_texture_enhance(source, 16, 16, palette, 1);
    CHECK(masked);
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
        int i = y * 64 + x, index = source[y / 4 * 16 + x / 4];
        CHECK(base[i * 4 + 3] == 255);
        CHECK(masked[i * 4 + 3] == (index ? 255 : 0));
    }
    free(masked);
    memcpy(changed_palette, palette, 768);
    for (int i = 0; i < 768; ++i) changed_palette[i] /= 2;
    changed = tv_texture_enhance(source, 16, 16, changed_palette, 0);
    CHECK(changed && memcmp(changed, base, 64 * 64 * 4));
    free(changed);
    /* The upscale factor cycle: 1 restores the original resolution. */
    CHECK(tv_texture_scale(2) == 4 && tv_texture_scale(4) == 2 && tv_texture_scale(6) == 4);
    CHECK(tv_texture_scale(1) == 6 && !tv_texture_available());
    CHECK(tv_texture_scale(4) == 1 && tv_texture_available());
    CHECK(tv_texture_scale(0) == 4);
    return 0;
}

static int terrain_checks(void)
{
    unsigned char palette[768];
    TvTerrain *native = calloc(1, sizeof(*native));
    CHECK(native);
    native->texture_count = 1;
    native->texture_sources[0] = malloc(65536);
    native->textures = malloc(4096);
    CHECK(native->texture_sources[0] && native->textures);
    for (int i = 0; i < 256; ++i) {
        palette[i * 3] = (unsigned char)i;
        palette[i * 3 + 1] = (unsigned char)(255 - i);
        palette[i * 3 + 2] = (unsigned char)(i / 2);
    }
    memcpy(native->palette, palette, 768);
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x)
        native->texture_sources[0][y * 256 + x] = (unsigned char)((x + y * 3) % 256);
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x)
        native->textures[y * 64 + x] = native->texture_sources[0][y * 4 * 256 + x * 4];
    unsigned char *native_rgba = tv_texture_terrain(native, 0);
    CHECK(native_rgba);
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        CHECK(native_rgba[(y * 256 + x) * 4 + 3] == 255);
        if (!x || !y || x == 255 || y == 255) {
            /* Tile joins blend back to the bilinear source interpolation. */
            double sx = fmax(0, fmin(63, (x + .5) / 4 - .5));
            double sy = fmax(0, fmin(63, (y + .5) / 4 - .5));
            int x0 = (int)sx, y0 = (int)sy, x1 = x0 < 63 ? x0 + 1 : x0, y1 = y0 < 63 ? y0 + 1 : y0;
            double fx = sx - x0, fy = sy - y0;
            for (int c = 0; c < 3; ++c) {
                double a = palette[native->textures[y0 * 64 + x0] * 3 + c] * (1 - fx)
                    + palette[native->textures[y0 * 64 + x1] * 3 + c] * fx;
                double b = palette[native->textures[y1 * 64 + x0] * 3 + c] * (1 - fx)
                    + palette[native->textures[y1 * 64 + x1] * 3 + c] * fx;
                CHECK(native_rgba[(y * 256 + x) * 4 + c] == (unsigned char)(a * (1 - fy) + b * fy + .5));
            }
        }
    }
    free(native_rgba); tv_terrain_free(native); free(native);
    return 0;
}

static int style_checks(void)
{
    unsigned char palette[768];
    memset(palette, 96, sizeof(palette));
    memset(palette + 96 * 3, 96, 3);
    TvTerrain *replacement = calloc(1, sizeof(*replacement));
    CHECK(replacement);
    replacement->texture_count = 1;
    replacement->textures = malloc(4096);
    CHECK(replacement->textures);
    memset(replacement->textures, 96, 4096);
    memcpy(replacement->palette, palette, sizeof(palette));
    strcpy(replacement->texture_names[0], "ART\\MARK0.RAW");
    unsigned char *first = tv_texture_terrain(replacement, 0);
    unsigned char *second = tv_texture_terrain(replacement, 0);
    CHECK(first && second && !memcmp(first, second, 256 * 256 * 4));
    unsigned differences = 0;
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        const unsigned char *pixel = first + (y * 256 + x) * 4;
        CHECK(pixel[3] == 255);
        if (!x || !y || x == 255 || y == 255)
            CHECK(!memcmp(pixel, replacement->palette + 96 * 3, 3));
        else differences += pixel[0] != 96;
    }
    CHECK(differences > 256 * 256 / 2);
    CHECK(tv_texture_select(0) && !tv_texture_enabled());
    CHECK(tv_texture_select(1) && tv_texture_enabled());
    strcpy(replacement->texture_names[0], "ART\\MARK1.RAW");
    unsigned char *rocky = tv_texture_terrain(replacement, 0);
    CHECK(rocky && memcmp(rocky, first, 256 * 256 * 4));
    free(rocky);
    free(first); free(second);
    tv_terrain_free(replacement); free(replacement);
    return 0;
}

static int indexed_checks(void)
{
    unsigned char source[16 * 16], palette[768];
    for (int i = 0; i < 256; ++i) {
        palette[i * 3] = (unsigned char)i;
        palette[i * 3 + 1] = (unsigned char)(255 - i);
        palette[i * 3 + 2] = (unsigned char)(i / 2);
        source[i] = (unsigned char)((i % 16 + i / 16 * 7) % 256);
    }
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    SDL_Surface *surface = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *renderer = surface ? SDL_CreateSoftwareRenderer(surface) : NULL;
    CHECK(renderer);
    SDL_Texture *texture = tv_texture_indexed(renderer, source, 16, 16, palette, 1, 0);
    CHECK(texture && tv_texture_resolve(texture) != texture);
    CHECK(tv_texture_select(0) && tv_texture_resolve(texture) == texture);
    CHECK(tv_texture_select(1) && tv_texture_resolve(texture) != texture);
    tv_texture_destroy(texture);
    SDL_DestroyRenderer(renderer); SDL_DestroySurface(surface); SDL_Quit();
    return 0;
}

/* Create an empty file; the AI leftovers are only deleted, never read. */
static int touch(const char *path)
{
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    return !fclose(file);
}

static int gone(const char *path)
{
    return access(path, F_OK) && errno == ENOENT;
}

int main(void)
{
    char directory[] = "/tmp/velocitor-texture-test-XXXXXX", path[1024];
    CHECK(!fog_checks());
    /* The texture factor stays at 1 (the xBRZ enhancement is retired in
       favour of the FSR1 frame upscale); the render mode is the stored
       setting now, with the legacy factor values mapped onto it. */
    CHECK(mkdtemp(directory) && tv_texture_init(directory) && !tv_texture_enabled());
    CHECK(tv_texture_scale(0) == 1);
    CHECK(tv_render_mode_save(4) && tv_render_mode_load() == 4);
    CHECK(tv_render_mode_save(0) && tv_render_mode_load() == 0);
    CHECK(tv_render_mode_save(2) && tv_render_mode_load() == 2);
    snprintf(path, sizeof(path), "%s/textures.cfg", directory);
    {
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("x4\n", 1, 3, legacy) == 3 && !fclose(legacy));
    }
    CHECK(tv_render_mode_load() == 4);
    {
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("original\n", 1, 9, legacy) == 9 && !fclose(legacy));
    }
    CHECK(tv_render_mode_load() == 0);
    {
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("ai-clearreality\n", 1, 16, legacy) == 16 && !fclose(legacy));
    }
    CHECK(tv_render_mode_load() == 4);
    tv_texture_shutdown();
    CHECK(tv_texture_init(directory) && !tv_texture_enabled());
    /* The dormant xBRZ path still works when the factor is raised. */
    CHECK(tv_texture_scale(4) == 1 && tv_texture_available());
    CHECK(!tv_texture_enhance(NULL, 0, 0, NULL, 0));
    CHECK(!enhance_checks(directory));
    CHECK(!terrain_checks());
    CHECK(!style_checks());
    CHECK(!indexed_checks());
    tv_texture_scale(1);
    tv_texture_shutdown();
    /* The AI-era setting name migrates to textures.cfg; its factor maps
       onto the render mode. */
    snprintf(path, sizeof(path), "%s/textures.cfg", directory);
    CHECK(!unlink(path));
    snprintf(path, sizeof(path), "%s/textures-ai.cfg", directory);
    {
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("x2\n", 1, 3, legacy) == 3 && !fclose(legacy));
    }
    CHECK(tv_texture_init(directory) && tv_render_mode_load() == 2);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/textures.cfg", directory);
    CHECK(!access(path, F_OK));
    tv_texture_shutdown();
    /* The removed AI pipeline leaves nothing behind: its cache binaries,
       runtime directory, consent file, log and work directories are deleted
       as soon as they turn up, and the texture setting survives them. */
    snprintf(path, sizeof(path), "%s/ai-clearreality-v2-t32-0011223344556677-64x64-000-8899aabbccddeeff.bin", directory);
    CHECK(touch(path));
    snprintf(path, sizeof(path), "%s/ai-consent.cfg", directory);
    CHECK(touch(path));
    snprintf(path, sizeof(path), "%s/ai-inference.log", directory);
    CHECK(touch(path));
    snprintf(path, sizeof(path), "%s/ai-clearreality", directory);
    CHECK(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/ai-clearreality/models", directory);
    CHECK(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/ai-clearreality/models/clearreality-v1.bin", directory);
    CHECK(touch(path));
    snprintf(path, sizeof(path), "%s/ai-work-ab12cd34", directory);
    CHECK(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/ai-work-ab12cd34/input.png", directory);
    CHECK(touch(path));
    CHECK(tv_texture_init(directory) && tv_render_mode_load() == 2);
    snprintf(path, sizeof(path), "%s/ai-consent.cfg", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/ai-clearreality", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/ai-work-ab12cd34", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/ai-clearreality-v2-t32-0011223344556677-64x64-000-8899aabbccddeeff.bin", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/textures.cfg", directory);
    CHECK(!access(path, F_OK));
    tv_texture_shutdown();
    DIR *files = opendir(directory);
    struct dirent *entry;
    CHECK(files);
    while ((entry = readdir(files))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
        CHECK(!unlink(path));
    }
    closedir(files);
    CHECK(!rmdir(directory));
    puts("Texture settings, xBRZ enhancement, terrain detail and fog checks passed.");
    return 0;
}
