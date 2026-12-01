#include "texture.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

static unsigned char sample(const unsigned char *source, int w, int h, int x, int y, int wrap)
{
    if (wrap) { x = (x + w) % w; y = (y + h) % h; }
    else {
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x >= w) x = w - 1;
        if (y >= h) y = h - 1;
    }
    return source[y * w + x];
}

static void scale2(const unsigned char *source, unsigned char *out, int w, int h, int wrap)
{
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        unsigned char b = sample(source, w, h, x, y - 1, wrap);
        unsigned char d = sample(source, w, h, x - 1, y, wrap);
        unsigned char e = sample(source, w, h, x, y, wrap);
        unsigned char f = sample(source, w, h, x + 1, y, wrap);
        unsigned char k = sample(source, w, h, x, y + 1, wrap);
        int p = (y * 2) * w * 2 + x * 2;
        out[p] = b != k && d != f && d == b ? d : e;
        out[p + 1] = b != k && d != f && b == f ? f : e;
        out[p + w * 2] = b != k && d != f && d == k ? d : e;
        out[p + w * 2 + 1] = b != k && d != f && k == f ? f : e;
    }
}

static int scaling_checks(void)
{
    unsigned char source[256 * 256], intermediate[512 * 512], expected[1024 * 1024];
    const int sizes[][2] = {{1,1}, {7,9}, {64,64}, {256,256}};
    for (size_t t = 0; t < sizeof(sizes) / sizeof(sizes[0]); ++t) {
        int w = sizes[t][0], h = sizes[t][1];
        size_t count = (size_t)w * h;
        for (size_t i = 0; i < count; ++i) source[i] = (unsigned char)((i % 7 + i / w % 5) % 4);
        for (int wrap = 0; wrap < 2; ++wrap) {
            unsigned char *actual;
            scale2(source, intermediate, w, h, wrap);
            scale2(intermediate, expected, w * 2, h * 2, wrap);
            actual = tv_texture_scale_indices(source, w, h, wrap);
            CHECK(actual && !memcmp(actual, expected, count * 16));
            free(actual);
            if (!wrap) {
                for (int x = 0; x < w * 4; ++x) {
                    CHECK(expected[x] == source[x / 4]);
                    CHECK(expected[(h * 4 - 1) * w * 4 + x] == source[(h - 1) * w + x / 4]);
                }
                for (int y = 0; y < h * 4; ++y) {
                    CHECK(expected[y * w * 4] == source[y / 4 * w]);
                    CHECK(expected[y * w * 4 + w * 4 - 1] == source[y / 4 * w + w - 1]);
                }
            }
        }
    }
    return 0;
}

static int rendering_checks(void)
{
    unsigned char source[9] = {0,1,1,1,1,2,1,2,2}, palette[768] = {0};
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    SDL_Texture *texture, *enhanced;
    unsigned char pixels[12 * 12 * 4], *indices;
    int w, h;
    palette[3] = 230; palette[7] = 200;
    CHECK(!SDL_Init(SDL_INIT_VIDEO));
    surface = SDL_CreateRGBSurfaceWithFormat(0, 12, 12, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface && (renderer = SDL_CreateSoftwareRenderer(surface)));
    texture = tv_texture_indexed(renderer, source, 3, 3, palette, 1, 0);
    CHECK(texture && (enhanced = tv_texture_resolve(texture)) != texture);
    CHECK(!SDL_QueryTexture(texture, NULL, NULL, &w, &h) && w == 3 && h == 3);
    CHECK(!SDL_QueryTexture(enhanced, NULL, NULL, &w, &h) && w == 12 && h == 12);
    CHECK(!SDL_SetTextureBlendMode(enhanced, SDL_BLENDMODE_NONE));
    CHECK(!SDL_RenderCopy(renderer, enhanced, NULL, NULL));
    CHECK(!SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, pixels, 12 * 4));
    indices = tv_texture_scale_indices(source, 3, 3, 0);
    CHECK(indices);
    for (int i = 0; i < 144; ++i) {
        CHECK(!memcmp(pixels + i * 4, palette + indices[i] * 3, 3));
        CHECK(pixels[i * 4 + 3] == (indices[i] ? 255 : 0));
    }
    free(indices);
    CHECK(tv_texture_select(0) && tv_texture_resolve(texture) == texture);
    CHECK(tv_texture_select(1) && tv_texture_resolve(texture) == enhanced);
    {
        int notified = tv_texture_disable_enhanced("simulated device texture limit");
        CHECK(notified || SDL_GetError()[0]);
        CHECK(!tv_texture_available() && !tv_texture_enabled() && tv_texture_resolve(texture) == texture);
        CHECK(!tv_texture_select(1));
        CHECK(!SDL_QueryTexture(texture, NULL, NULL, &w, &h) && w == 3 && h == 3);
    }
    tv_texture_destroy(texture);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    SDL_Quit();
    return 0;
}

int main(int argc, char **argv)
{
    char directory[] = "/tmp/velocitor-texture-test-XXXXXX", path[512];
    const char *root;
    int gpu = argc > 1 && !strcmp(argv[1], "--vulkan");
    DIR *files;
    struct dirent *entry;
    if (argc == 3 && !strcmp(argv[1], "--cached")) {
        const unsigned char uncached[] = {253, 252};
        CHECK(tv_texture_init(argv[2]));
        CHECK(!scaling_checks());
        CHECK(!tv_texture_scale_indices(uncached, 2, 1, 0));
        tv_texture_shutdown();
        return 0;
    }
    root = mkdtemp(directory);
    CHECK(root && tv_texture_init(root) && tv_texture_enabled());
    CHECK(tv_texture_select(0) && !tv_texture_enabled());
    tv_texture_shutdown();
    CHECK(tv_texture_init(root) && !tv_texture_enabled());
    CHECK(tv_texture_select(1));
    if (gpu) {
        CHECK(!scaling_checks());
        CHECK(!rendering_checks());
        /* A fresh process with no Vulkan driver must load every result from disk. */
        pid_t child = fork();
        CHECK(child >= 0);
        if (!child) {
            setenv("VK_ICD_FILENAMES", "/nonexistent/velocitor-test-driver.json", 1);
            setenv("VK_DRIVER_FILES", "/nonexistent/velocitor-test-driver.json", 1);
            execl(argv[0], argv[0], "--cached", root, (char *)NULL);
            _exit(127);
        }
        int status;
        CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
        files = opendir(root);
        CHECK(files);
        while ((entry = readdir(files))) {
            if (strncmp(entry->d_name, "scale4-", 7)) continue;
            snprintf(path, sizeof(path), "%s/%s", root, entry->d_name);
            FILE *file = fopen(path, "wb");
            CHECK(file && fputs("corrupted", file) >= 0 && !fclose(file));
        }
        closedir(files);
        CHECK(!scaling_checks());
    }
    tv_texture_shutdown();
    files = opendir(root);
    CHECK(files);
    while ((entry = readdir(files))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        snprintf(path, sizeof(path), "%s/%s", root, entry->d_name);
        CHECK(!unlink(path));
    }
    closedir(files);
    CHECK(!rmdir(root));
    return 0;
}
