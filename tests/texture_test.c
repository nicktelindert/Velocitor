#include <SDL3/SDL_main.h>
#include "ai_scale.h"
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

typedef struct {
    unsigned char *raw, *palette;
    SDL_AtomicInt started;
} Waiter;

static int SDLCALL read_shared_sky(void *data)
{
    Waiter *waiter = data;
    SDL_SetAtomicInt(&waiter->started, 1);
    TvPoolEntry *sky = tv_pool_open("art/mark01.raw", 0, TV_SKY,
                                   waiter->raw, 4096, waiter->palette, 64);
    TvBc7Image img = {0};
    int loaded = tv_pool_get(sky, 0, &img);
    tv_bc7_free(&img);
    tv_pool_close(sky);
    return loaded;
}

int main(void)
{
    char directory[] = "/tmp/velocitor-texture-test-XXXXXX", path[1024];
    /* The xBRZ enhancement and the FSR1 frame upscale both retired; the
       settings hold the UI mode, the HUD style, the AI texture mode and the
       filter levels. */
    int rw = -1, rh = -1;
    CHECK(mkdtemp(directory) && tv_texture_init(directory));
    CHECK(tv_texture_settings_save(0, 0, 0, 8, 0, 0, 0, 0, 10, 1)
          && tv_ui_mode_load() == 0 && tv_hud_mode_load() == 0
          && tv_texture_mode_load() == 0
          && tv_filter_msaa_load() == 8 && tv_filter_anisotropy_load() == 0
          && tv_raytracing_mode_load() == 0 && tv_draw_distance_load() == 10
          && tv_vsync_load() == 1);
    tv_resolution_load(&rw, &rh);
    CHECK(rw == 0 && rh == 0);
    CHECK(tv_texture_settings_save(1, 1, 1, 2, 4, 1, 1920, 1080, 24, 0)
          && tv_ui_mode_load() == 1 && tv_hud_mode_load() == 1
          && tv_texture_mode_load() == 1
          && tv_filter_msaa_load() == 2 && tv_filter_anisotropy_load() == 4
          && tv_raytracing_mode_load() == 1 && tv_draw_distance_load() == 24
          && tv_vsync_load() == 0);
    tv_resolution_load(&rw, &rh);
    CHECK(rw == 1920 && rh == 1080);
    /* 4:3 resolutions are rejected and fall back to Desktop (0x0). */
    CHECK(tv_texture_settings_save(0, 1, 2, 4, 8, 2, 1024, 768, 32, 1)
          && tv_ui_mode_load() == 0 && tv_hud_mode_load() == 1
          && tv_texture_mode_load() == 2
          && tv_filter_msaa_load() == 4 && tv_filter_anisotropy_load() == 8
          && tv_raytracing_mode_load() == 2 && tv_draw_distance_load() == 32
          && tv_vsync_load() == 1);
    tv_resolution_load(&rw, &rh);
    CHECK(rw == 0 && rh == 0);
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
          && tv_filter_msaa_load() == 4 && tv_filter_anisotropy_load() == 8
          && tv_raytracing_mode_load() == 0);
    {
        /* The current layout heads with the UI mode directly. */
        FILE *legacy = fopen(path, "wb");
        CHECK(legacy && fwrite("original\nclassic\noriginal\n2\n16\n", 1, 32, legacy) == 32
              && !fclose(legacy));
    }
    CHECK(tv_ui_mode_load() == 0 && tv_hud_mode_load() == 0
          && tv_texture_mode_load() == 0
          && tv_filter_msaa_load() == 2 && tv_filter_anisotropy_load() == 16
          && tv_raytracing_mode_load() == 0);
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

    /* Complete color-only sky set, including a cold disk read. */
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
        unsigned char raw[4096] = {0}, palette[768] = {0};
        TvPoolEntry *sky = tv_pool_open("ART\\MARK01.RAW", 0, TV_SKY, raw, sizeof raw, palette, 64);
        CHECK(sky && !tv_pool_get(sky, 0, &loaded));
        Waiter waiter = {.raw = raw, .palette = palette};
        SDL_Thread *thread = SDL_CreateThread(read_shared_sky, "test-cache-waiter", &waiter);
        CHECK(thread);
        while (!SDL_GetAtomicInt(&waiter.started)) SDL_Delay(1);
        tv_pool_put(sky, 0, &encoded);
        char key[256];
        SDL_strlcpy(key, tv_pool_key(sky), sizeof key);
        CHECK(strstr(key, "schema_v1/original/sky_art__mark01_"));
        snprintf(path, sizeof(path), "%s/textures-cache/%s.dds", directory, key);
        CHECK(stat(path, &st) == 0 && st.st_size == (off_t)(148 + encoded.size));
        tv_pool_close(sky);
        int hit = 0;
        SDL_WaitThread(thread, &hit);
        CHECK(hit);
        tv_pool_reset(directory);
        sky = tv_pool_open("/art/mark01.raw", 0, TV_SKY, raw, sizeof raw, palette, 64);
        CHECK(tv_pool_get(sky, 0, &loaded));
        CHECK(!unlink(path));
        tv_pool_close(sky);
        CHECK(!tv_pool_open("../file", 0, TV_SKY, raw, sizeof raw, palette, 64));
        for (int i = 0; i < 4; ++i) {
            raw[0] = i == 0;
            palette[0] = i == 1;
            sky = tv_pool_open("art/mark01.raw", i == 2, i == 3 ? TV_MASKED : TV_SKY,
                               raw, sizeof raw, palette, i == 2 ? 256 : 64);
            CHECK(sky && strcmp(key, tv_pool_key(sky)));
            tv_pool_close(sky);
        }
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
        tv_bc7_free(&loaded);

        /* Verify that a damaged sibling invalidates even the intact color. */
        {
            SDL_Surface *nsrc = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
            SDL_Surface *rsrc = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
            TvBc7Image nimg = {0}, rimg = {0}, loaded_pbr = {0};
            SDL_Surface *mip0 = NULL, *mip_last = NULL;
            CHECK(nsrc && rsrc);
            /* Left half tilted +X (0.6, 0, 0.8), right half tilted -X (-0.6, 0, 0.8):
               their average is (0, 0, 0.8), which MUST re-normalize to (0, 0, 1.0)
               at the 1x1 mip (z ~= 255, not ~230). */
            for (int y = 0; y < 64; ++y) {
                unsigned char *nrow = (unsigned char *)nsrc->pixels + (size_t)y * nsrc->pitch;
                unsigned char *rrow = (unsigned char *)rsrc->pixels + (size_t)y * rsrc->pitch;
                for (int x = 0; x < 64; ++x) {
                    nrow[x * 4 + 0] = (unsigned char)(x < 32 ? 204 : 51); /* +/-0.6 */
                    nrow[x * 4 + 1] = 128;                                /* 0.0 */
                    nrow[x * 4 + 2] = 230;                                /* 0.8 */
                    nrow[x * 4 + 3] = 255;
                    rrow[x * 4 + 0] = rrow[x * 4 + 1] = rrow[x * 4 + 2] = 64;
                    rrow[x * 4 + 3] = 255;
                }
            }
            CHECK(tv_bc7_encode_surface_normal_mips(nsrc, &nimg));
            CHECK(nimg.mip_levels == 7);
            mip0 = tv_bc7_decode_mip_surface(&nimg, 0);
            mip_last = tv_bc7_decode_mip_surface(&nimg, 6);
            CHECK(mip0 && mip0->w == 64 && mip0->h == 64);
            CHECK(mip_last && mip_last->w == 1 && mip_last->h == 1);
            {
                const unsigned char *p = (const unsigned char *)mip_last->pixels;
                CHECK(abs((int)p[0] - 128) <= 4 && abs((int)p[1] - 128) <= 4 && p[2] >= 250);
            }
            SDL_DestroySurface(mip0);
            SDL_DestroySurface(mip_last);

            CHECK(tv_bc7_encode_surface_linear_mips(rsrc, &rimg));
            CHECK(rimg.mip_levels == 7);
            TvPoolEntry *tile = tv_pool_open("art/mark01.raw", 0, TV_TILE, raw, sizeof raw, palette, 64);
            CHECK(tile && !tv_pool_get(tile, 0, &loaded_pbr));
            tv_pool_put(tile, 0, &encoded);
            tv_pool_put(tile, 1, &nimg);
            tv_pool_put(tile, 2, &rimg);
            snprintf(path, sizeof(path), "%s/textures-cache/%s.dds", directory, tv_pool_key(tile));
            CHECK(gone(path));
            tv_pool_put(tile, 3, &rimg);
            CHECK(!gone(path));
            tv_pool_close(tile);
            tv_pool_reset(directory);
            tile = tv_pool_open("art/mark01.raw", 0, TV_TILE, raw, sizeof raw, palette, 64);
            CHECK(tv_pool_get(tile, 1, &loaded_pbr));
            CHECK(!memcmp(loaded_pbr.blocks, nimg.blocks, nimg.size));
            tv_bc7_free(&loaded_pbr);
            snprintf(path, sizeof(path), "%s/textures-cache/%s_height.dds", directory, tv_pool_key(tile));
            CHECK(!truncate(path, 149));
            tv_pool_close(tile);
            tv_pool_reset(directory);
            tile = tv_pool_open("art/mark01.raw", 0, TV_TILE, raw, sizeof raw, palette, 64);
            CHECK(!tv_pool_get(tile, 0, &loaded_pbr));
            const char *suffix[] = {"", "_normal", "_height", "_roughness"};
            for (int i = 0; i < 4; ++i) {
                snprintf(path, sizeof(path), "%s/textures-cache/%s%s.dds", directory, tv_pool_key(tile), suffix[i]);
                CHECK(!unlink(path));
            }
            tv_pool_close(tile);
            /* A regular file in place of the cache root forces write failure. */
            snprintf(path, sizeof(path), "%s/blocked", directory);
            CHECK(touch(path));
            tv_pool_reset(path);
            sky = tv_pool_open("art/mark01.raw", 0, TV_SKY, raw, sizeof raw, palette, 64);
            tv_pool_put(sky, 0, &encoded);
            tv_pool_close(sky);
            sky = tv_pool_open("art/mark01.raw", 0, TV_SKY, raw, sizeof raw, palette, 64);
            CHECK(tv_pool_get(sky, 0, &loaded));
            CHECK(!memcmp(loaded.blocks, encoded.blocks, encoded.size));
            tv_bc7_free(&loaded);
            tv_pool_close(sky);
            CHECK(!unlink(path));
            tv_bc7_free(&encoded);
            /* Invalid PBR enum and TV_AI_PBR=0 escape hatch fail gracefully. */
            CHECK(!tv_ai_pbr_available((TvAiPbrMap)-1));
            CHECK(!tv_ai_pbr_available(TV_AI_PBR_COUNT));
            CHECK(!tv_ai_pbr_generate(NULL, TV_AI_PBR_NORMAL));
            SDL_DestroySurface(nsrc);
            SDL_DestroySurface(rsrc);
            tv_bc7_free(&nimg);
            tv_bc7_free(&rimg);
        }

        snprintf(path, sizeof(path), "%s/textures-cache/schema_v1/original", directory);
        CHECK(!rmdir(path));
        snprintf(path, sizeof(path), "%s/textures-cache/schema_v1", directory);
        CHECK(!rmdir(path));
        snprintf(path, sizeof(path), "%s/textures-cache", directory);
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
