#include <SDL3/SDL_main.h>
#include "texture.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

static Uint32 cancel_inference(void *context, SDL_TimerID timer, Uint32 interval)
{
    SDL_Event event;
    (void)interval;
    (void)timer;
    if (access(context, F_OK)) return 10;
    SDL_zero(event); event.type = SDL_EVENT_KEY_DOWN; event.key.key = SDLK_ESCAPE;
    if (SDL_PushEvent(&event) != 1) fprintf(stderr, "Cannot queue AI cancellation: %s\n", SDL_GetError());
    return 0;
}

static int inference_checks(const char *root, const char *runtime, const char *fixture)
{
    unsigned char source[16 * 16], palette[768], changed_palette[768];
    unsigned char *base, *cached, *masked, *changed;
    char link[1024];
    for (int i = 0; i < 256; ++i) {
        palette[i * 3] = (unsigned char)i;
        palette[i * 3 + 1] = (unsigned char)(255 - i);
        palette[i * 3 + 2] = (unsigned char)(i / 2);
        source[i] = (unsigned char)((i % 16 + i / 16 * 7) % 256);
    }
    CHECK(snprintf(link, sizeof(link), "%s/runtime", root) < (int)sizeof(link));
    CHECK(!symlink(runtime, link) && !setenv("TV_AI_RUNTIME", link, 1));
    CHECK(tv_texture_init(root) && !tv_texture_enabled());
    CHECK(tv_texture_authorize() && tv_texture_available() && tv_texture_select(1));
    base = tv_texture_enhance(source, 16, 16, palette, 0);
    CHECK(base);
    cached = tv_texture_enhance(source, 16, 16, palette, 0);
    CHECK(cached && !memcmp(base, cached, 64 * 64 * 4));
    free(cached);
    masked = tv_texture_enhance(source, 16, 16, palette, 1);
    CHECK(masked);
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
        int i = y * 64 + x, index = source[y / 4 * 16 + x / 4];
        CHECK(base[i * 4 + 3] == 255);
        CHECK(masked[i * 4 + 3] == (index ? 255 : 0));
    }
    memcpy(changed_palette, palette, 768);
    for (int i = 0; i < 768; ++i) changed_palette[i] /= 2;
    changed = tv_texture_enhance(source, 16, 16, changed_palette, 0);
    CHECK(changed && memcmp(changed, base, 64 * 64 * 4));
    free(changed);
    TvTerrain *native = calloc(1, sizeof(*native));
    CHECK(native);
    native->texture_count = 1;
    native->texture_sources[0] = malloc(65536);
    native->textures = malloc(4096);
    CHECK(native->texture_sources[0] && native->textures);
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

    DIR *files = opendir(root);
    struct dirent *entry;
    int corruptions = 0;
    CHECK(files);
    while ((entry = readdir(files))) {
        if (strncmp(entry->d_name, "ai-clearreality-", strlen("ai-clearreality-"))) continue;
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", root, entry->d_name);
        FILE *file = fopen(path, "wb");
        CHECK(file && fputs("corrupted", file) >= 0 && !fclose(file));
        ++corruptions;
    }
    closedir(files);
    CHECK(corruptions >= 3);
    cached = tv_texture_enhance(source, 16, 16, palette, 0);
    CHECK(cached && !memcmp(base, cached, 64 * 64 * 4));
    free(cached);
    /* Check warm model and terrain caches before and after removing the runtime. */
    {
        TvTerrain *replacement = calloc(1, sizeof(*replacement));
        CHECK(replacement);
        replacement->texture_count = 1;
        replacement->textures = malloc(4096);
        CHECK(replacement->textures);
        memset(replacement->textures, 96, 4096);
        memcpy(replacement->palette, palette, sizeof(palette));
        memset(replacement->palette + 96 * 3, 96, 3);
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
        CHECK(!unlink(link));
        unsigned char *warm = tv_texture_terrain(replacement, 0);
        CHECK(warm && !memcmp(warm, rocky, 256 * 256 * 4));
        free(warm); free(rocky);
        free(first); free(second);
        tv_terrain_free(replacement); free(replacement);
    }
    cached = tv_texture_enhance(source, 16, 16, palette, 0);
    CHECK(cached && !memcmp(base, cached, 64 * 64 * 4));
    free(cached);
    source[1] ^= 32;
    CHECK(!tv_texture_enhance(source, 16, 16, palette, 0));
    CHECK(!symlink(fixture, link));
    const char *modes[] = {"exit", "dimensions", "black"};
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        CHECK(!setenv("TV_AI_FIXTURE_MODE", modes[i], 1));
        CHECK(!tv_texture_enhance(source, 16, 16, palette, 0));
    }
    CHECK(!unsetenv("TV_AI_FIXTURE_MODE"));
    SDL_Event cancel;
    SDL_zero(cancel); cancel.type = SDL_EVENT_KEY_DOWN; cancel.key.key = SDLK_ESCAPE;
    CHECK(SDL_Init(SDL_INIT_EVENTS) && SDL_PushEvent(&cancel) == 1);
    CHECK(!tv_texture_enhance(source, 16, 16, palette, 0));
    SDL_Quit();
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    CHECK(!setenv("TV_AI_FIXTURE_MODE", "wait", 1));
    char marker[1024];
    snprintf(marker, sizeof(marker), "%s/fixture-started", root);
    CHECK(!setenv("TV_AI_FIXTURE_STARTED", marker, 1));
    CHECK(SDL_AddTimer(10, cancel_inference, marker));
    Uint64 started = SDL_GetTicks();
    CHECK(!tv_texture_enhance(source, 16, 16, palette, 0));
    CHECK(SDL_GetTicks() - started < 3000);
    CHECK(!access(marker, F_OK) && !unsetenv("TV_AI_FIXTURE_STARTED"));
    CHECK(!unsetenv("TV_AI_FIXTURE_MODE"));
    SDL_Quit();
    free(base); free(masked);
    tv_texture_shutdown();
    return 0;
}

int main(int argc, char **argv)
{
    char directory[] = "/tmp/velocitor-texture-test-XXXXXX", path[1024];
    int gpu = argc > 1 && !strcmp(argv[1], "--vulkan");
    const char *runtime = getenv("TV_AI_RUNTIME"), *models = getenv("TV_AI_MODELS");
    if (gpu && (!runtime || !models)) {
        puts("Real AI test skipped: set TV_AI_RUNTIME and TV_AI_MODELS to local upstream files."); return 77;
    }
    CHECK(!fog_checks());
    CHECK(mkdtemp(directory) && tv_texture_init(directory) && !tv_texture_enabled());
    CHECK(!tv_texture_available() && !tv_texture_select(1));
    CHECK(tv_texture_select(0));
    tv_texture_shutdown();
    CHECK(tv_texture_init(directory) && !tv_texture_enabled());
    CHECK(!tv_texture_enhance(NULL, 0, 0, NULL, 0));
    tv_texture_shutdown();
    if (gpu) {
        CHECK(argc == 3);
        CHECK(!inference_checks(directory, runtime, argv[2]));
    }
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
    return 0;
}
