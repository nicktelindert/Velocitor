#include "editor_test_common.h"

int main(void)
{
    EdTestFixture fx;
    CHECK(ed_fixture_init(&fx, "editor-pod-io-test"));
    TvEditor *ed = fx.ed;

    /* 1. VFS canonical path & case normalization and POD export path translation. */
    char norm[64], pod_path[64];
    CHECK(editor_normalize_vfs_path("art\\cust00.raw", norm, sizeof(norm)));
    CHECK(strcmp(norm, "ART/CUST00.RAW") == 0);
    CHECK(editor_normalize_vfs_path("/data//level1-1.def", norm, sizeof(norm)));
    CHECK(strcmp(norm, "DATA/LEVEL1-1.DEF") == 0);
    CHECK(editor_vfs_to_pod_path("levels/level1-1.lvl", pod_path, sizeof(pod_path)));
    CHECK(strcmp(pod_path, "LEVELS\\LEVEL1-1.LVL") == 0);

    if (!SDL_GetPathInfo(ed->pod_path, NULL)) {
        ed_fixture_cleanup(&fx);
        return 0;
    }

    char out_pod[256];
    snprintf(out_pod, sizeof(out_pod), "%s/episode.pod", fx.dir);

    /* 2. Full round-trip serialization including tunnel texture groups, obstacles, and free enemies. */
    ed->theme_index = 0; /* Arctic */
    CHECK(tv_terrain_load_level(ed->pod_path, kThemes[0].base_level, fx.terrain));
    CHECK(tv_objects_load(ed->pod_path, kThemes[0].base_level, &fx.objects));
    SDL_strlcpy(ed->active_level, kThemes[0].base_level, sizeof(ed->active_level));
    fx.terrain->bounded = 1;
    reset_flat_terrain(ed);
    SDL_strlcpy(ed->transmission, "INITIAL TRANSMISSION", sizeof(ed->transmission));
    SDL_strlcpy(ed->briefing_text, "INITIAL BRIEFING", sizeof(ed->briefing_text));

    CHECK(add_linked_tunnel(ed, 10.5, 0, 10.5, 22.5, 0, 10.5));
    CHECK(editor_tunnel_apply_group_to_all(ed, 0, 1));
    CHECK(editor_tunnel_place_obstacle(ed, 0, 4, 0));
    CHECK(editor_tunnel_place_enemy(ed, 0, 14.5, 10.6, 0));
    CHECK(tv_editor_write_pod(ed, out_pod));

    /* Verify atomic rollback: invalid tunnel state fails write without corrupting existing POD. */
    ed->paths[0].pins[0].x = -5.0; /* invalid */
    CHECK(!tv_editor_write_pod(ed, out_pod));
    ed->paths[0].pins[0].x = 10.5; /* restore */

    /* Verify saved POD is intact and loads back with obstacle, texture group, and free enemy. */
    CHECK(tv_pod_set_overlay(out_pod));
    TvTunnelPortals portals = { 0 };
    TvTunnel tunnel = { 0 };
    TvObjects tun_objs = { 0 };
    CHECK(tv_tunnel_portals_load(ed->pod_path, "LEVEL1-1.LVL", &portals) && portals.count == 1);
    CHECK(tv_tunnel_load(ed->pod_path, portals.portals[0].level, &tunnel));
    CHECK(tunnel.count == 12);
    CHECK(tunnel.segments[4].obstacle == editor_tunnel_obstacle_at(0, 0)->obstacle_type);
    CHECK(tv_objects_load(ed->pod_path, portals.portals[0].level, &tun_objs) && tun_objs.object_count == 1);
    TvTunnelFlight flight = { 0 };
    CHECK(tv_tunnel_flight_load_level(&flight, ed->pod_path, "LEVEL1-1.LVL", 0, fx.renderer, fx.terrain));
    tv_tunnel_flight_free(&flight);

    /* Rebind tunnels from saved POD and verify metadata round-trip. */
    tv_editor_bind_tunnels(ed, &portals);
    CHECK(ed->tunnels.count == 1);
    CHECK(ed->paths[0].seg_group[0] == 1);
    CHECK(ed->paths[0].obs_type[4] == editor_tunnel_obstacle_at(0, 0)->obstacle_type);
    CHECK(ed->paths[0].enemy_count == 1);

    /* 3. Slot append (`Add to Existing`) preserves existing EP1INTRO.TXT narrative. */
    TvModList mods = { 0 };
    CHECK(tv_mods_scan(fx.dir, &mods) && mods.count == 1);
    SDL_strlcpy(ed->transmission, "SHOULD NOT OVERWRITE", sizeof(ed->transmission));
    CHECK(write_episode_pod(ed, out_pod, &mods.items[0], 0));
    CHECK(tv_mods_scan(fx.dir, &mods) && mods.count == 1 && mods.items[0].vox.entry_count == 2);
    char *intro = (char *)editor_read_resource("TV/STARTUP.POD", "DATA\\EP1INTRO.TXT", NULL);
    CHECK(intro && strcmp(intro, "INITIAL TRANSMISSION\r\n") == 0);
    free(intro);

    tv_mods_free(&mods);
    tv_objects_free(&tun_objs);
    tv_tunnel_free(&tunnel);
    tv_tunnel_portals_free(&portals);
    tv_pod_set_overlay(NULL);
    CHECK(SDL_RemovePath(out_pod));

    ed_fixture_cleanup(&fx);
    return 0;
}
