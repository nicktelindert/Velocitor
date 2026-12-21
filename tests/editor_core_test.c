#include "editor_test_common.h"

int main(void)
{
    EdTestFixture fx;
    CHECK(ed_fixture_init(&fx, "editor-core-test"));
    TvEditor *ed = fx.ed;
    TvTerrain *t = fx.terrain;

    /* Domain dirty flags start clean after bind. */
    CHECK(!ed->terrain_dirty && !ed->entities_dirty && !ed->tunnels_dirty && !ed->textures_dirty &&
          !ed->episode_meta_dirty);

    /* Terrain edit marks terrain_dirty and pushes undo cleanly. */
    apply_brush(ed, 10, 10, 0);
    push_undo(ed);
    CHECK(ed->terrain_dirty && !ed->entities_dirty && !ed->tunnels_dirty);
    unsigned char raised = t->heights[10 * 256 + 10];
    CHECK(raised > 64);

    /* Undo / redo round-trip. */
    apply_undo(ed);
    CHECK(t->heights[10 * 256 + 10] == 64);
    apply_redo(ed);
    CHECK(t->heights[10 * 256 + 10] == raised);

    /* Mode switching blocks Tunnel mode when no tunnel exists. */
    CHECK(!editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL));
    CHECK(ed->mode == TV_EDITOR_MODE_TERRAIN);

    /* Add a tunnel, enter Tunnel mode, verify tunnels_dirty and entities_dirty. */
    CHECK(add_linked_tunnel(ed, 10.5, 0, 10.5, 20.5, 0, 10.5));
    CHECK(ed->tunnels_dirty && ed->entities_dirty);
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL));
    CHECK(ed->mode == TV_EDITOR_MODE_TUNNEL);

    /* Playtest snapshot isolation: runtime mutations do not pollute undo stack,
       and returning from playtest restores both data and active sub-mode (Tunnel). */
    int undo_count_before = ed->undo_count;
    int undo_pos_before = ed->undo_pos;
    tv_editor_begin_playtest(ed, &ed->tunnels);
    CHECK(!t->bounded);
    t->heights[10 * 256 + 10] = 200;
    t->tiles[5 * 256 + 5] = 3;
    ed->mission->waypoints[0].x = 999999;
    tv_editor_end_playtest(ed);
    CHECK(t->bounded);
    CHECK(t->heights[10 * 256 + 10] == raised);
    CHECK(t->tiles[5 * 256 + 5] == 0);
    CHECK(ed->undo_count == undo_count_before && ed->undo_pos == undo_pos_before);
    CHECK(ed->mode == TV_EDITOR_MODE_TUNNEL);

    /* Return to Terrain mode and verify playtest restores Terrain mode as well. */
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN));
    tv_editor_begin_playtest(ed, &ed->tunnels);
    tv_editor_end_playtest(ed);
    CHECK(ed->mode == TV_EDITOR_MODE_TERRAIN);

    /* Episode mode & loaded_mod_index / loaded_slot lifecycle. */
    ed->loaded_mod_index = 2;
    ed->loaded_slot = 3;
    ed->custom_mod_loaded = 0;
    editor_set_episode_mode(ed, 1);
    CHECK(ed->append_existing == 1 && ed->loaded_mod_index == 2 && ed->loaded_slot == 3);
    editor_set_episode_mode(ed, 0);
    CHECK(ed->append_existing == 0 && ed->loaded_mod_index == -1 && ed->loaded_slot == 0 &&
          !ed->custom_mod_loaded);

    /* Dirty flag clearing. */
    editor_mark_textures_dirty(ed);
    editor_mark_episode_meta_dirty(ed);
    CHECK(ed->textures_dirty && ed->episode_meta_dirty);
    editor_clear_dirty(ed);
    CHECK(!ed->terrain_dirty && !ed->entities_dirty && !ed->tunnels_dirty && !ed->textures_dirty &&
          !ed->episode_meta_dirty);

    ed_fixture_cleanup(&fx);
    return 0;
}
