#include "editor_test_common.h"

int main(void)
{
    EdTestFixture fx;
    CHECK(ed_fixture_init(&fx, "editor-terrain-test"));
    TvEditor *ed = fx.ed;
    TvTerrain *t = fx.terrain;

    /* Startup brush defaults must be 1 / 1. */
    CHECK(ed->brush_radius == 1 && ed->texture_radius == 1 && ed->brush_strength == 1);

    /* Non-wrapping brush at (0, 0) must not wrap to (255, 0) or (0, 255). */
    reset_flat_terrain(ed);
    apply_brush(ed, 0, 0, 0);
    CHECK(t->heights[0] > 64 && t->heights[255] == 64 && t->heights[255 * 256] == 64);

    /* Flatten tool sets exact target height. */
    ed->sculpt_tool = TV_SCULPT_FLATTEN;
    ed->flatten_target = 120;
    apply_brush(ed, 20, 20, 0);
    CHECK(t->heights[20 * 256 + 20] == 120);

    /* Plateau flattening levels the footprint around (wx, wz). */
    t->heights[30 * 256 + 30] = 100;
    t->heights[31 * 256 + 31] = 200;
    flatten_ground_under(t, 30.5, 30.5, 1);
    CHECK(t->heights[31 * 256 + 31] == 100);

    /* Alien structural guardrail suppresses mountain-scale ridges (flat/stepped platforms). */
    ed->theme_index = 4; /* Alien */
    t->texture_count = 9;
    t->textures = calloc(9 * 4096, 1);
    CHECK(t->textures);
    for (int i = 0; i < 9; ++i) snprintf(t->texture_names[i], 33, "ART\\APANEL%d.RAW", i + 1);
    generate_theme_terrain(ed);
    int min_h = 255, max_h = 0;
    for (int i = 0; i < 256 * 256; ++i) {
        if (t->heights[i] < min_h) min_h = t->heights[i];
        if (t->heights[i] > max_h) max_h = t->heights[i];
    }
    CHECK(min_h >= 64 && max_h <= 76);

    /* Natural theme (Arctic) generates full height relief. */
    ed->theme_index = 0;
    ed->structure_dominant = 0;
    generate_theme_terrain(ed);
    min_h = 255;
    max_h = 0;
    for (int i = 0; i < 256 * 256; ++i) {
        if (t->heights[i] < min_h) min_h = t->heights[i];
        if (t->heights[i] > max_h) max_h = t->heights[i];
    }
    CHECK(max_h - min_h > 100);

    ed_fixture_cleanup(&fx);
    return 0;
}
