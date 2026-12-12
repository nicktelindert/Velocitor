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
    CHECK(tv_texture_init(directory));
    snprintf(path, sizeof(path), "%s/ai-consent.cfg", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/ai-clearreality", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/ai-work-ab12cd34", directory);
    CHECK(gone(path));
    snprintf(path, sizeof(path), "%s/ai-clearreality-v2-t32-0011223344556677-64x64-000-8899aabbccddeeff.bin", directory);
    CHECK(gone(path));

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
