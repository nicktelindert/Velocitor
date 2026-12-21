#include "editor_test_common.h"

/* Viewport center is (670,350) at 1000x700. */
static void drag_pin(TvEditor *ed, int x, int z, int dx, int dz)
{
    SDL_Event event = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN };
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = (float)(670 + x * ed->zoom);
    event.button.y = (float)(350 - z * ed->zoom);
    editor_tunnel_event(ed, &event, 0);
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.x = (float)(670 + (x + dx) * ed->zoom);
    event.motion.y = (float)(350 - (z + dz) * ed->zoom);
    editor_tunnel_event(ed, &event, 0);
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = SDL_BUTTON_LEFT;
    editor_tunnel_event(ed, &event, 0);
}

int main(void)
{
    EdTestFixture fx;
    CHECK(ed_fixture_init(&fx, "editor-tunnels-test"));
    TvEditor *ed = fx.ed;
    TvTerrain *t = fx.terrain;

    /* Setup basic mouth texture for portal stamping. */
    t->texture_count = 3;
    SDL_strlcpy(t->texture_names[1], "ART\\ICEHOLE.RAW", 33);
    t->tiles[10 * 256 + 10] = 2;

    /* 1. Endpoint & pin dragging, underlay restore, undo/redo, interpolated segments. */
    CHECK(add_linked_tunnel(ed, 10.5, 0, 10.5, 20.5, 0, 10.5));
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL));
    CHECK(t->tiles[10 * 256 + 10] == 1);
    drag_pin(ed, -5, 0, -1, 1);
    CHECK(editor_tunnels_valid(ed) && ed->paths[0].pins[0].x == 9.5);
    CHECK(t->tiles[10 * 256 + 10] == 2 && t->tiles[11 * 256 + 9] == 1);
    CHECK(tv_world_to_map(ed->mission->waypoints[1].z) == 11.5);
    apply_undo(ed);
    CHECK(t->tiles[10 * 256 + 10] == 1 && ed->paths[0].pins[0].x == 10.5);
    apply_redo(ed);
    CHECK(t->tiles[10 * 256 + 10] == 2 && ed->paths[0].pins[0].x == 9.5);
    drag_pin(ed, 5, 0, 1, 1);
    CHECK(tv_world_to_map(ed->mission->waypoints[2].x) == 21.5);
    CHECK(tv_world_to_map(ed->tunnels.portals[0].exit[2]) == 11.5);
    drag_pin(ed, 0, 1, 0, 2);
    CHECK(ed->paths[0].count == 3 && ed->paths[0].pins[1].z == 13.5);
    /* Out-of-bounds drag rejected without corrupting path. */
    drag_pin(ed, -6, 1, -20, 0);
    CHECK(ed->paths[0].pins[0].x == 9.5 && editor_tunnels_valid(ed));

    /* 2. Whole-element theme texture-group assignment (single segment + entire tunnel). */
    CHECK(editor_tunnel_group_count(ed) >= 2);
    CHECK(editor_tunnel_apply_group_to_segment(ed, 0, 2, 1));
    CHECK(ed->paths[0].seg_group[2] == 1 && ed->paths[0].seg_group[0] == 0);
    CHECK(editor_tunnel_apply_group_to_all(ed, 0, 2));
    int total_segs = editor_tunnel_segment_count(&ed->paths[0]);
    for (int s = 0; s < total_segs; ++s) CHECK(ed->paths[0].seg_group[s] == 2);

    /* 3. Tunnel obstacle placement & removal (theme-filtered palette). */
    CHECK(editor_tunnel_obstacle_count(ed->theme_index) >= 4);
    const TunnelObstaclePreset *obs = editor_tunnel_obstacle_at(ed->theme_index, 0);
    CHECK(obs != NULL && obs->obstacle_type > 0);
    CHECK(editor_tunnel_place_obstacle(ed, 0, 3, 0));
    CHECK(ed->paths[0].obs_type[3] == obs->obstacle_type && ed->paths[0].obs_tex[3] == obs->obstacle_texture);
    CHECK(editor_tunnel_remove_obstacle(ed, 0, 3));
    CHECK(ed->paths[0].obs_type[3] == 0);

    /* 4. Free enemy placement clamped inside tunnel segment bounds + right-click removal. */
    CHECK(editor_tunnel_enemy_preset_count(ed->theme_index) >= 1);
    /* Click slightly outside centerline (offset by +0.8 in Z) -> must clamp to inner half-width 0.45. */
    double seg_mid_x = ed->paths[0].pins[0].x + 2.0;
    double seg_mid_z = ed->paths[0].pins[0].z;
    CHECK(editor_tunnel_place_enemy(ed, 0, seg_mid_x, seg_mid_z + 0.8, 0));
    CHECK(ed->paths[0].enemy_count == 1);
    CHECK(fabs(ed->paths[0].enemies[0].lateral) <= 0.4501);
    /* Right-click removal helper removes nearest subterranean enemy. */
    CHECK(editor_tunnel_remove_nearest_item(ed, 0, ed->paths[0].enemies[0].x, ed->paths[0].enemies[0].z, 1.0));
    CHECK(ed->paths[0].enemy_count == 0);

    /* 5. Cave portal snapping, open-wall exit guardrail, and free enemy inside cave chamber. */
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN));
    reset_flat_terrain(ed);
    CHECK(add_linked_tunnel(ed, 10.5, 0, 10.5, 20.5, 0, 10.5));
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL));
    editor_set_tunnel_tool(ed, TUNNEL_TOOL_CAVE);
    SDL_Event click = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN };
    click.button.button = SDL_BUTTON_LEFT;
    click.button.x = 670;
    click.button.y = 350;
    editor_tunnel_event(ed, &click, 0);
    CHECK(ed->paths[0].count == 5 && ed->paths[0].pins[2].cave);
    /* Place enemy freely inside cave chamber (wider half-width 0.85). */
    CHECK(editor_tunnel_place_enemy(ed, 0, ed->paths[0].pins[2].x, ed->paths[0].pins[2].z + 0.7, 0));
    CHECK(ed->paths[0].enemy_count == 1 && fabs(ed->paths[0].enemies[0].lateral) <= 0.8501);
    /* Open cave wall blocks exit back to Terrain Mode. */
    editor_update_cave_anchor(ed, 0, 0, 0, -1);
    CHECK(!editor_tunnels_valid(ed));
    CHECK(!editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN));
    /* Closing cave wall restores valid exit. */
    editor_update_cave_anchor(ed, 1, 1, 1, 0);
    CHECK(editor_tunnels_valid(ed));
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN));

    /* 6. No 90-segment cap: long tunnel (140 tiles) inside [0..255] is allowed. */
    reset_flat_terrain(ed);
    CHECK(add_linked_tunnel(ed, 20.5, 0, 20.5, 160.5, 0, 20.5));
    CHECK(editor_tunnels_valid(ed));
    CHECK(editor_tunnel_segment_count(&ed->paths[0]) == 140);

    /* 7. Theme-matched tunnel enemies, floor texture previews, and obstacle icons. */
    if (SDL_GetPathInfo(ed->pod_path, NULL)) {
        static const char *const kExpectedPrimaryEnemy[6] = {
            "snowftr.bin", "rover.bin", "helicopt.bin", "ddcshp.bin", "gull1.bin", "podgun1.bin"
        };
        for (int th = 0; th < 6; ++th) {
            ed->theme_index = th;
            editor_rebuild_tunnel_previews(ed);
            CHECK(ed->tunnel_tex_count > 0);
            CHECK(editor_tunnel_group_preview(ed, 0) != NULL);
            CHECK(ed->tunnel_obs_preview_count == editor_tunnel_obstacle_count(th));
            CHECK(ed->tunnel_obs_previews[0] != NULL);
            int last_enemy = ed->tunnel_enemy_count - 1;
            CHECK(last_enemy >= 0);
            CHECK(SDL_strcasecmp(ed->tunnel_enemy_models[last_enemy], kExpectedPrimaryEnemy[th]) == 0);
            CHECK(ed->tunnel_enemy_images[last_enemy] != NULL);
        }
        ed->theme_index = 0;
        editor_rebuild_tunnel_previews(ed);
        CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL));
        CHECK(editor_tunnel_place_obstacle(ed, 0, 5, 0));
        CHECK(editor_tunnel_place_enemy(ed, 0, 25.5, 20.5, 1));
        CHECK(tv_editor_draw_tunnel(ed));
    }

    ed_fixture_cleanup(&fx);
    return 0;
}
