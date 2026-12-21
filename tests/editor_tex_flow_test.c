#include "editor_test_common.h"

int main(void)
{
    EdTestFixture fx;
    CHECK(ed_fixture_init(&fx, "editor-tex-flow-test"));
    TvEditor *ed = fx.ed;
    TvTerrain *t = fx.terrain;

    /* 1. Custom texture slot mapping: slot 1 -> ART\CUSTxx.RAW, slot > 1 -> ART\L<slot>C<xx>.RAW. */
    char mapped[33];
    CHECK(editor_map_custom_tex_name(1, 0, "CUST00.RAW", mapped));
    CHECK(strcmp(mapped, "ART\\CUST00.RAW") == 0);
    CHECK(editor_map_custom_tex_name(2, 0, "CUST00.RAW", mapped));
    CHECK(strcmp(mapped, "ART\\L2C00.RAW") == 0);
    CHECK(editor_map_custom_tex_name(3, 5, "cust05.raw", mapped));
    CHECK(strcmp(mapped, "ART\\L3C05.RAW") == 0);

    /* 2. Collision detection helper is case- and slash-insensitive. */
    TvPodEntry entries[1] = { { "ART\\L2C00.RAW", 4096, 124 } };
    TvPod fake_pod = { .entries = entries, .entry_count = 1 };
    CHECK(editor_pod_has_collision(&fake_pod, "art/l2c00.raw"));
    CHECK(editor_pod_has_collision(&fake_pod, "ART\\L2C00.RAW"));
    CHECK(!editor_pod_has_collision(&fake_pod, "ART\\L2C01.RAW"));

    /* 3. BMP import, palette quantization, live re-import, and dirty-flag / atlas rebuild trigger. */
    for (int i = 0; i < 256; ++i) {
        t->palette[i * 3 + 0] = (unsigned char)i;
        t->palette[i * 3 + 1] = (unsigned char)i;
        t->palette[i * 3 + 2] = (unsigned char)i;
    }
    char bmp_path[256];
    snprintf(bmp_path, sizeof(bmp_path), "%s/swatch.bmp", fx.dir);
    SDL_Surface *swatch = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(swatch);
    unsigned char first_px = 0;
    for (int pass = 0; pass < 2; ++pass) {
        CHECK(SDL_FillSurfaceRect(swatch, NULL, pass ? 0xffffffffu : 0xff000000u));
        CHECK(SDL_SaveBMP(swatch, bmp_path));
        CHECK(load_textures_from_folder(ed, fx.dir, 0) == 1);
        CHECK(ed->custom_tex_count == 1 && t->texture_count == 1);
        CHECK(ed->textures_dirty == 1);
        if (!pass)
            first_px = ed->custom_tex[0].pixels[0];
        else
            CHECK(first_px != ed->custom_tex[0].pixels[0]);
        CHECK(tv_editor_step(ed, 0.01, 1000, 700) == TV_EDITOR_REBUILD_ATLAS);
    }
    SDL_DestroySurface(swatch);
    CHECK(SDL_RemovePath(bmp_path));

    /* 4. Add to Existing rejects colliding custom art name and preserves existing POD. */
    if (SDL_GetPathInfo(ed->pod_path, NULL)) {
        char pod_file[256];
        snprintf(pod_file, sizeof(pod_file), "%s/collision.pod", fx.dir);
        CHECK(tv_terrain_load_level(ed->pod_path, kThemes[0].base_level, t));
        CHECK(tv_objects_load(ed->pod_path, kThemes[0].base_level, &fx.objects));
        SDL_strlcpy(ed->active_level, kThemes[0].base_level, sizeof(ed->active_level));
        t->bounded = 1;
        ed->custom_tex_count = 0;
        SDL_Surface *s2 = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_RGBA32);
        CHECK(s2 && SDL_FillSurfaceRect(s2, NULL, 0xff808080u) && SDL_SaveBMP(s2, bmp_path));
        SDL_DestroySurface(s2);
        CHECK(load_textures_from_folder(ed, fx.dir, 0) == 1);
        CHECK(SDL_RemovePath(bmp_path));
        CHECK(tv_editor_write_pod(ed, pod_file));
        TvModList mods = { 0 };
        CHECK(tv_mods_scan(fx.dir, &mods) && mods.count == 1);
        /* Append slot 2 -> writes ART\L2C00.RAW. */
        CHECK(write_episode_pod(ed, pod_file, &mods.items[0], 0));
        /* Targeting slot 2 again in Add to Existing mode must detect the ART\L2C00.RAW collision. */
        CHECK(!write_episode_pod(ed, pod_file, &mods.items[0], 0));
        tv_mods_free(&mods);
        CHECK(SDL_RemovePath(pod_file));
    }

    ed_fixture_cleanup(&fx);
    return 0;
}
