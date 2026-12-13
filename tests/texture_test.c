#include <SDL3/SDL_main.h>
#include "texture.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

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
    /* The xBRZ enhancement and the FSR1 frame upscale both retired; the
       settings hold the UI mode, the HUD style, the AI texture mode and the
       filter levels. */
    CHECK(mkdtemp(directory) && tv_texture_init(directory));
    CHECK(tv_texture_settings_save(0, 0, 0, 8, 0)
          && tv_ui_mode_load() == 0 && tv_hud_mode_load() == 0
          && tv_texture_mode_load() == 0
          && tv_filter_msaa_load() == 8 && tv_filter_anisotropy_load() == 0);
    CHECK(tv_texture_settings_save(1, 1, 1, 2, 4)
          && tv_ui_mode_load() == 1 && tv_hud_mode_load() == 1
          && tv_texture_mode_load() == 1
          && tv_filter_msaa_load() == 2 && tv_filter_anisotropy_load() == 4);
    CHECK(tv_texture_settings_save(0, 1, 0, 4, 8)
          && tv_ui_mode_load() == 0 && tv_hud_mode_load() == 1
          && tv_texture_mode_load() == 0
          && tv_filter_msaa_load() == 4 && tv_filter_anisotropy_load() == 8);
    snprintf(path, sizeof(path), "%s/textures.cfg", directory);
    {
        /* The FSR1-era file headed by the retired render line shifts up: the
           UI mode reads from line 2, the HUD style from line 3. */
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("quality\nstretch\nwide\nai\n4\n8\n", 1, 29, legacy) == 29
              && !fclose(legacy));
    }
    CHECK(tv_ui_mode_load() == 1 && tv_hud_mode_load() == 1
          && tv_texture_mode_load() == 1
          && tv_filter_msaa_load() == 4 && tv_filter_anisotropy_load() == 8);
    {
        /* The current layout heads with the UI mode directly. */
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("original\nclassic\noriginal\n2\n16\n", 1, 32, legacy) == 32
              && !fclose(legacy));
    }
    CHECK(tv_ui_mode_load() == 0 && tv_hud_mode_load() == 0
          && tv_texture_mode_load() == 0
          && tv_filter_msaa_load() == 2 && tv_filter_anisotropy_load() == 16);
    tv_texture_shutdown();
    snprintf(path, sizeof(path), "%s/textures.cfg", directory);
    CHECK(!unlink(path));
    /* The removed AI pipeline leaves nothing behind: its cache binaries,
       runtime directory, consent file, log and work directories are deleted
       as soon as they turn up, and the settings file survives them. */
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
    snprintf(path, sizeof(path), "%s/texture-cache", directory);
    CHECK(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/texture-cache/level-v3-ARTIC-0-0.png", directory);
    CHECK(touch(path));
    CHECK(tv_texture_init(directory));
    snprintf(path, sizeof(path), "%s/ai-consent.cfg", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/ai-clearreality", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/ai-work-ab12cd34", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/ai-clearreality-v2-t32-0011223344556677-64x64-000-8899aabbccddeeff.bin", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/texture-cache/level-v3-ARTIC-0-0.png", directory);
    CHECK(gone(path));

    /* Single-tile BC7 (.dds) encode, store (orig_ and up_), reload, and decode. */
    {
        SDL_Surface *src = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
        TvBc7Image encoded = {0}, loaded = {0};
        SDL_Surface *decoded = NULL;
        struct stat st;
        CHECK(src);
        for (int y = 0; y < 64; ++y) {
            unsigned char *row = (unsigned char *)src->pixels + (size_t)y * src->pitch;
            for (int x = 0; x < 64; ++x) {
                row[x * 4 + 0] = (unsigned char)(x < 32 ? 220 : 30);
                row[x * 4 + 1] = (unsigned char)(y < 32 ? 40 : 210);
                row[x * 4 + 2] = 120;
                row[x * 4 + 3] = 255;
            }
        }
        CHECK(tv_bc7_encode_surface_mips(src, &encoded));
        CHECK(encoded.width == 64 && encoded.height == 64
              && encoded.mip_levels == 7
              && encoded.size == tv_bc7_total_size(64, 64, 7));
        CHECK(tv_texture_cache_store_bc7("ARTIC.LVL", "orig_", "ART\\MARK01.RAW", &encoded));
        CHECK(tv_texture_cache_store_bc7("ARTIC.LVL", "up_", "ART\\MARK01.RAW", &encoded));
        snprintf(path, sizeof(path), "%s/texture-cache/ARTIC/orig_MARK01.dds", directory);
        CHECK(stat(path, &st) == 0 && st.st_size == (off_t)(148 + encoded.size));
        snprintf(path, sizeof(path), "%s/texture-cache/ARTIC/up_MARK01.dds", directory);
        CHECK(stat(path, &st) == 0 && st.st_size == (off_t)(148 + encoded.size));
        CHECK(tv_texture_cache_load_bc7("ARTIC.LVL", "orig_", "ART\\MARK01.RAW", &loaded));
        CHECK(loaded.width == 64 && loaded.height == 64
              && loaded.mip_levels == 7 && loaded.size == encoded.size);
        CHECK(memcmp(loaded.blocks, encoded.blocks, encoded.size) == 0);
        decoded = tv_bc7_decode_surface(&loaded);
        CHECK(decoded && decoded->w == 64 && decoded->h == 64);
        for (int y = 0; y < 64; ++y) {
            const unsigned char *srow = (const unsigned char *)src->pixels + (size_t)y * src->pitch;
            const unsigned char *drow = (const unsigned char *)decoded->pixels + (size_t)y * decoded->pitch;
            for (int x = 0; x < 64; ++x) {
                for (int c = 0; c < 4; ++c) {
                    int diff = abs((int)srow[x * 4 + c] - (int)drow[x * 4 + c]);
                    CHECK(diff <= 6);
                }
            }
        }
        SDL_DestroySurface(decoded);
        SDL_DestroySurface(src);
        tv_bc7_free(&encoded);
        tv_bc7_free(&loaded);

        /* Cleanup cached DDS files and subdirectories before rmdir. */
        snprintf(path, sizeof(path), "%s/texture-cache/ARTIC/orig_MARK01.dds", directory);
        CHECK(!unlink(path));
        snprintf(path, sizeof(path), "%s/texture-cache/ARTIC/up_MARK01.dds", directory);
        CHECK(!unlink(path));
        snprintf(path, sizeof(path), "%s/texture-cache/ARTIC", directory);
        CHECK(!rmdir(path));
        snprintf(path, sizeof(path), "%s/texture-cache", directory);
        CHECK(!rmdir(path));
    }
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
    puts("Texture settings, UI mode and filter level checks passed.");
    return 0;
}
