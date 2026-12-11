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
    /* The xBRZ texture enhancement is retired in favour of the FSR1 frame
       upscale; the render mode is the stored setting, with the legacy
       factor values mapped onto it. */
    CHECK(mkdtemp(directory) && tv_texture_init(directory));
    CHECK(tv_render_mode_save(4, 0, 0, 0, 8, 16) && tv_render_mode_load() == 4
          && tv_ui_mode_load() == 0 && tv_hud_mode_load() == 0
          && tv_texture_mode_load() == 0
          && tv_filter_msaa_load() == 8 && tv_filter_anisotropy_load() == 16);
    CHECK(tv_render_mode_save(0, 1, 1, 1, 2, 4) && tv_render_mode_load() == 0
          && tv_ui_mode_load() == 1 && tv_hud_mode_load() == 1
          && tv_texture_mode_load() == 1
          && tv_filter_msaa_load() == 2 && tv_filter_anisotropy_load() == 4);
    CHECK(tv_render_mode_save(2, 0, 0, 0, 4, 8) && tv_render_mode_load() == 2
          && tv_ui_mode_load() == 0 && tv_hud_mode_load() == 0
          && tv_texture_mode_load() == 0
          && tv_filter_msaa_load() == 4 && tv_filter_anisotropy_load() == 8);
    snprintf(path, sizeof(path), "%s/textures.cfg", directory);
    {
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("x4\n", 1, 3, legacy) == 3 && !fclose(legacy));
    }
    CHECK(tv_render_mode_load() == 4 && tv_ui_mode_load() == 0 && tv_hud_mode_load() == 1
          && tv_texture_mode_load() == 0);
    {
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("original\n", 1, 9, legacy) == 9 && !fclose(legacy));
    }
    CHECK(tv_render_mode_load() == 0 && tv_ui_mode_load() == 0 && tv_hud_mode_load() == 1
          && tv_texture_mode_load() == 0);
    {
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("ai-clearreality\n", 1, 16, legacy) == 16 && !fclose(legacy));
    }
    CHECK(tv_render_mode_load() == 4);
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
    puts("Texture settings, render mode and UI mode checks passed.");
    return 0;
}
