#include "editor_internal.h"
#include "tunnel_flight.h"
#include "route.h"
#include "flight.h"

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            fprintf(stderr, "editor_test:%d %s\n", __LINE__, #expr);                                         \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

int tv_upload_gpu_terrain(TvGpuScene *scene, const TvTerrain *terrain, const TvTerrainAtlas *atlas)
{
    (void)scene;
    (void)terrain;
    (void)atlas;
    return 1;
}

/* The viewport center is (670,350) at the test window size. */
static void drag_pin(TvEditor *ed, int x, int z, int dx, int dz)
{
    SDL_Event event = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN };
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = 670 + x * ed->zoom;
    event.button.y = 350 - z * ed->zoom;
    editor_tunnel_event(ed, &event, 0);
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.x = 670 + (x + dx) * ed->zoom;
    event.motion.y = 350 - (z + dz) * ed->zoom;
    editor_tunnel_event(ed, &event, 0);
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = SDL_BUTTON_LEFT;
    editor_tunnel_event(ed, &event, 0);
}

static int pin_tests(TvEditor *ed)
{
    tv_editor_step(ed, .01, 1000, 700);
    TvTerrain *t = ed->terrain;
    t->texture_count = 3;
    SDL_strlcpy(t->texture_names[1], "ART\\ICEHOLE.RAW", 33);
    t->tiles[10 * 256 + 10] = 2;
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
    drag_pin(ed, 0, 3, -1, -1);
    CHECK(ed->paths[0].count == 3 && ed->paths[0].pins[1].x == 14.5);
    drag_pin(ed, -6, 1, -20, 0);
    CHECK(ed->paths[0].pins[0].x == 9.5 && editor_tunnels_valid(ed));
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN));
    reset_flat_terrain(ed);
    return 0;
}

static int list_scroll_test(TvEditor *ed)
{
    struct nk_context *ctx = tv_nk_sdl3_context(ed->nk);
    TvObjectDefinition def = { 0 };
    SDL_strlcpy(def.model, "TEST.BIN", sizeof def.model);
    memset(def.description, 'W', sizeof def.description - 1);
    ed->objects->definitions = &def;
    ed->objects->definition_count = 1;
    ed->entity_cat = ENT_CAT_ALL;
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_ENTITIES));
    /* Ask Nuklear for a nonzero offset. It clamps it to zero on the
       following frame if all the rows fit inside the group. */
    for (int pass = 0; pass < 3; ++pass) {
        tv_editor_input_begin(ed);
        tv_editor_input_end(ed);
        tv_editor_draw_ui(ed, ed->renderer);
        nk_uint x = 0, y = 0;
        CHECK(nk_begin(ctx, "Level Editor", nk_rect(12, 12, 330, 676),
                       NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR));
        nk_group_get_scroll(ctx, "Definitions", &x, &y);
        if (!pass) nk_group_set_scroll(ctx, "Definitions", 500, 0);
        nk_end(ctx);
        tv_nk_sdl3_render(ed->nk, ed->renderer);
        if (pass == 1) {
            CHECK(x == 500);
            def.description[0] = 0;
        }
        if (pass == 2) CHECK(x == 0);
    }
    ed->objects->definitions = NULL;
    ed->objects->definition_count = 0;
    return 0;
}

static int check_desert_approach(const TvTerrain *terrain, const TvMission *m, const TvObjects *objects)
{
    TvFlightCamera player = tv_flight_spawn(m, terrain);
    TvFlightControls controls = { 0 };
    TvRoute route = { 0 };
    CHECK(tv_route_init(&route, m));
    CHECK(route.waypoint == 1 && route.waypoint < m->waypoint_count);
    const TvWaypoint *first = &m->waypoints[route.waypoint];
    double x, y, z;
    CHECK(tv_route_target_position(first, objects, NULL, NULL, &x, &y, &z));
    tv_route_free(&route);
    CHECK(fabs(hypot(x - player.x, z - player.z) - 3.0) < 0.001);
    for (int frame = 0; frame < 4 * 60; ++frame)
        tv_flight_controlled_advance_world(&player, &controls, 1.0 / 60.0, 0, 0, TV_FLIGHT_START_SPEED);
    CHECK(hypot(x - player.x, z - player.z) < 1.0);
    return 0;
}

static int check_sector_links(const TvMission *m, const TvTunnelPortals *portals)
{
    static const int types[] = { 6, 0, 1, 4, 0, 0, 1, 4, 2, 0, 0, 3 };
    CHECK(m->waypoint_count == SDL_arraysize(types) && portals->count == 2);
    size_t index = 0;
    double previous = 0;
    for (size_t i = 0; i < m->waypoint_count; ++i) {
        const TvWaypoint *w = &m->waypoints[i];
        CHECK(w->type == types[i]);
        if (w->type == 0) {
            double distance = hypot((double)w->x - m->waypoints[0].x, (double)w->z - m->waypoints[0].z);
            CHECK(distance >= previous);
            previous = distance;
        } else if (w->type == 1) {
            const TvTunnelPortal *p = &portals->portals[index++];
            CHECK(!strcmp(w->destination, p->level));
            CHECK(w->x == p->entrance[0] && w->y == p->entrance[1] && w->z == p->entrance[2]);
            CHECK(w[1].x == p->exit[0] && w[1].y == p->exit[1] && w[1].z == p->exit[2]);
        }
    }
    return 0;
}

static int check_generated_playtest(TvEditor *ed, const TvTunnelPortals *links)
{
    TvRoute route = { 0 };
    TvMission *m = ed->mission;
    tv_editor_begin_playtest(ed, links);
    CHECK(!check_sector_links(m, links));
    CHECK(tv_route_init(&route, m));
    CHECK(tv_route_tunnel_blocked(&route, m, ed->objects, links->portals[0].level));
    for (size_t i = 1; i < m->waypoint_count; ++i) {
        const TvWaypoint *w = &m->waypoints[i];
        CHECK(route.waypoint == i);
        if (w->type == 1) {
            CHECK(!tv_route_tunnel_blocked(&route, m, ed->objects, w->destination));
            tv_route_enter_tunnel(&route, m, ed->objects, w->destination);
        } else if (w->type == 4) {
            tv_route_exit_tunnel(&route, m);
        } else {
            if (w->type == 0) ed->objects->objects[w->target_ids[0]].strength = 0;
            TvFlightCamera player = { .x = tv_world_to_map(w->x), .z = tv_world_to_map(w->z) };
            tv_route_step(&route, m, ed->objects, &player, 1.0 / 60);
        }
    }
    CHECK(route.finished && route.notice == TV_ROUTE_MISSION_COMPLETE);
    tv_route_free(&route);
    tv_editor_end_playtest(ed);
    return 0;
}

static int check_generated_route(const TvEditor *ed)
{
    const TvTerrain *terrain = ed->terrain;
    const TvMission *m = ed->mission;
    const TvObjects *objects = ed->objects;
    CHECK(!check_sector_links(m, &ed->tunnels));
    CHECK(editor_tunnels_valid(ed) && ed->mode == TV_EDITOR_MODE_TERRAIN);
    for (size_t j = 1; j < m->waypoint_count; ++j) {
        const TvWaypoint *w = &m->waypoints[j];
        CHECK(hypot(w->x - w[-1].x, w->z - w[-1].z) / 1048576.0 <= 10.001);
    }
    for (size_t i = 0; i < m->waypoint_count; ++i) {
        const TvWaypoint *w = &m->waypoints[i];
        if (w->type != 1 && w->type != 4) continue;
        double px = tv_world_to_map(w->x), pz = tv_world_to_map(w->z);
        CHECK(tv_terrain_height(terrain, px, pz) == w->y / 1048576.0);
    }
    const TvWaypoint *start = m->waypoints, *first = start + 1;
    CHECK(start->type == 6 && first->type == 0);
    double x = tv_world_to_map(start->x), z = tv_world_to_map(start->z);
    double dx = tv_world_to_map(first->x) - x, dz = tv_world_to_map(first->z) - z;
    double yaw = start->yaw * (6.283185307179586 / 65536.0);
    if (ed->theme_index == 2)
        CHECK(!check_desert_approach(terrain, m, objects));
    else
        CHECK(hypot(dx, dz) <= 8.001 && hypot(dx, dz) >= 3.999);
    CHECK(dx * sin(yaw) + dz * cos(yaw) > hypot(dx, dz) - 0.001);
    double y = tv_terrain_height(terrain, x, z) + 0.5;
    for (int j = 1; j < 32; ++j) {
        double f = j / 32.0;
        CHECK(tv_terrain_height(terrain, x + f * dx, z + f * dz) <
              y + f * (first->y / 1048576.0 + 0.25 - y));
    }
    int targets = 0, enemies = 0;
    for (size_t i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        if (!object_is_target(m, (int32_t)i) &&
            classify_definition(&objects->definitions[obj->definition]) == ENT_CAT_ENEMIES)
            ++enemies;
    }
    for (size_t i = 0; i < m->waypoint_count; ++i) {
        const TvWaypoint *w = &m->waypoints[i];
        if (w->type != 0) continue;
        int32_t id = tv_route_target_object(w, objects);
        CHECK(id >= 0);
        const TvObject *obj = &objects->objects[id];
        CHECK(w->x == obj->x && w->z == obj->z && w->y == obj->y);
        CHECK(w->y == (int32_t)(tv_terrain_height(terrain, tv_world_to_map(w->x),
                                                  tv_world_to_map(w->z)) * 1048576.0));
        int air = 0, ground = 0;
        for (size_t j = 0; j < objects->object_count; ++j) {
            const TvObject *guard = &objects->objects[j];
            const TvObjectDefinition *def = &objects->definitions[guard->definition];
            if (classify_definition(def) != ENT_CAT_ENEMIES || object_is_target(m, (int32_t)j)) continue;
            if (hypot(tv_world_to_map(guard->x) - tv_world_to_map(obj->x),
                      tv_world_to_map(guard->z) - tv_world_to_map(obj->z)) > 3.5) continue;
            if (is_flying_enemy_logic(def->logic))
                ++air;
            else
                ++ground;
        }
        CHECK(air == 2 && ground == 2);
        ++targets;
    }
    CHECK(targets == 5 && enemies == 24);
    return 0;
}

static int round_trip(TvEditor *ed, const char *path)
{
    TvTerrain *t = ed->terrain;
    TvMission *m = ed->mission;
    TvObjects *o = ed->objects;
    CHECK(tv_terrain_load_level(ed->pod_path, kThemes[ed->theme_index].base_level, t));
    CHECK(tv_objects_load(ed->pod_path, kThemes[ed->theme_index].base_level, o));
    SDL_strlcpy(ed->active_level, kThemes[ed->theme_index].base_level, sizeof ed->active_level);
    t->bounded = 1;
    ed->custom_tex_count = 0;
    ed->mode = TV_EDITOR_MODE_TERRAIN;
    size_t before = t->texture_count;
    char file[640];
    snprintf(file, sizeof file, "%s/swatch.bmp", ed->mods_dir);
    SDL_Surface *swatch = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_RGBA32);
    CHECK(swatch);
    unsigned char first = 0;
    for (int i = 0; i < 2; ++i) {
        CHECK(SDL_FillSurfaceRect(swatch, NULL, i ? 0xffffffffU : 0xff000000U));
        CHECK(SDL_SaveBMP(swatch, file));
        CHECK(load_textures_from_folder(ed, ed->mods_dir, 0) == 1);
        CHECK(t->texture_count == before + 1 && ed->custom_tex_count == 1);
        if (!i)
            first = ed->custom_tex[0].pixels[0];
        else
            CHECK(first != ed->custom_tex[0].pixels[0]);
        CHECK(tv_editor_step(ed, .01, 1000, 700) == TV_EDITOR_REBUILD_ATLAS);
    }
    SDL_DestroySurface(swatch);
    CHECK(SDL_RemovePath(file));
    rebuild_tex_previews(ed);
    for (int seed = 0; seed < 6; ++seed) {
        reset_flat_terrain(ed);
        t->smooth_enabled = seed % 2;
        generate_theme_terrain(ed);
        generate_mission_route(ed);
        CHECK(!check_generated_route(ed));
    }
    apply_undo(ed);
    CHECK(!ed->tunnels.count && !o->object_count);
    apply_redo(ed);
    CHECK(!check_generated_route(ed));
    CHECK(tv_editor_write_pod(ed, path));
    CHECK(tv_pod_set_overlay(path));
    TvMission generated = { 0 };
    TvTunnelPortals links = { 0 };
    CHECK(tv_mission_load(ed->pod_path, "LEVEL1-1.LVL", &generated));
    CHECK(tv_tunnel_portals_load(ed->pod_path, "LEVEL1-1.LVL", &links));
    CHECK(!check_sector_links(&generated, &links));
    CHECK(tv_objects_validate_targets(o, &generated));
    CHECK(!check_generated_playtest(ed, &links));
    for (size_t i = 0; i < links.count; ++i) {
        TvTunnel tunnel = { 0 };
        CHECK(tv_tunnel_load(ed->pod_path, links.portals[i].level, &tunnel));
        CHECK(tunnel.count >= 4);
        tv_tunnel_free(&tunnel);
        TvTunnelFlight preview = { 0 };
        CHECK(tv_tunnel_flight_load_level(&preview, ed->pod_path, "LEVEL1-1.LVL", i, ed->renderer, t));
        CHECK(preview.mouth && preview.exit_mouth);
        tv_tunnel_flight_free(&preview);
    }
    tv_tunnel_portals_free(&links);
    tv_mission_free(&generated);
    tv_pod_set_overlay(NULL);
    CHECK(SDL_RemovePath(path));
    /* Replace the generated crossings with fixed coordinates for the pin tests. */
    editor_remove_route(ed, 6);
    editor_remove_route(ed, 2);
    CHECK(!ed->tunnels.count);
    CHECK(add_linked_tunnel(ed, 10.5, 0, 10.5, 20.5, 0, 10.5));
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TUNNEL));
    ed->tunnel_tool = 2;
    SDL_Event click = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN };
    click.button.button = SDL_BUTTON_LEFT;
    click.button.x = 670;
    click.button.y = 350;
    tv_editor_input_begin(ed);
    tv_editor_handle_event(ed, &click);
    tv_editor_input_end(ed);
    CHECK(ed->paths[0].count == 5 && tv_editor_draw_tunnel(ed));
    tv_editor_draw_ui(ed, ed->renderer);
    click.type = SDL_EVENT_MOUSE_BUTTON_UP;
    tv_editor_input_begin(ed);
    tv_editor_handle_event(ed, &click);
    tv_editor_input_end(ed);
    EdAnchor *a = &ed->paths[0].pins[2];
    a->walls_closed = 0;
    CHECK(!editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN));
    CHECK(!tv_editor_write_pod(ed, path));
    a->walls_closed = 1;
    a->entity = 0;
    ed->paths[0].pins[1].y = a->y = ed->paths[0].pins[3].y = -1;
    ed->paths[0].pins[1].x -= 1;
    CHECK(!editor_tunnels_valid(ed));
    ed->paths[0].pins[1].x += 1;
    push_undo(ed);
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN));
    CHECK(add_linked_tunnel(ed, 30.5, 0, 10.5, 40.5, 0, 10.5));
    CHECK(m->waypoints[m->waypoint_count - 1].type == 3);
    ed->tunnel_tool = 2;
    SDL_Event near_first = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN };
    near_first.button.button = SDL_BUTTON_LEFT;
    near_first.button.x = 670 + 2 * ed->zoom;
    near_first.button.y = 350;
    editor_tunnel_event(ed, &near_first, 0);
    CHECK(ed->path_index == 0);
    if (ed->paths[0].count > 5) apply_undo(ed);
    ed->tunnel_tool = 0;
    CHECK(tv_editor_write_pod(ed, path));
    TvModList mods = { 0 };
    CHECK(tv_mods_scan(ed->mods_dir, &mods) && mods.count == 1);
    CHECK(tv_pod_set_overlay(path));
    TvTunnelPortals portals = { 0 };
    TvObjects objects = { 0 };
    TvMission mission = { 0 };
    TvTunnel tunnel = { 0 };
    TvTerrain *terrain = calloc(1, sizeof *terrain);
    CHECK(terrain && tv_terrain_load_level(ed->pod_path, "LEVEL1-1.LVL", terrain));
    CHECK(terrain->texture_count == before + 1 &&
          !memcmp(t->textures + before * 4096, terrain->textures + before * 4096, 4096));
    CHECK(!memcmp(t->tiles, terrain->tiles, sizeof t->tiles));
    CHECK(tv_objects_load(ed->pod_path, "LEVEL1-1.LVL", &objects));
    CHECK(objects.object_count == o->object_count);
    CHECK(tv_mission_load(ed->pod_path, "LEVEL1-1.LVL", &mission));
    CHECK(objects.objects[0].y == o->objects[0].y);
    CHECK(mission.waypoints[0].yaw == m->waypoints[0].yaw);
    if (ed->theme_index == 2) CHECK(!check_desert_approach(terrain, &mission, &objects));
    tv_objects_free(&objects);
    CHECK(mission.waypoint_count == m->waypoint_count);
    CHECK(tv_objects_validate_targets(o, &mission));
    TvTunnelFlight flight = { 0 };
    CHECK(tv_tunnel_flight_load_level(&flight, ed->pod_path, "LEVEL1-1.LVL", 1, ed->renderer, terrain));
    tv_tunnel_flight_free(&flight);
    CHECK(tv_tunnel_portals_load(ed->pod_path, "LEVEL1-1.LVL", &portals) && portals.count == 2);
    /* Two entrances share the same theme but have distinct preview destinations. */
    size_t entry = m->waypoint_count - 5;
    char original[64];
    SDL_strlcpy(original, m->waypoints[entry].destination, sizeof original);
    CHECK(add_waypoint(m, 0, 50, 0, 50, "NEXT TARGET", 0));
    tv_editor_begin_playtest(ed, &portals);
    TvRoute route = {0};
    CHECK(tv_route_init(&route, m));
    route.waypoint = entry;
    for (size_t i = 0; i < portals.count; ++i) {
        const char *level = portals.portals[i].level;
        CHECK(!strcmp(m->waypoints[route.waypoint].destination, level));
        tv_route_enter_tunnel(&route, m, o, level);
        CHECK(route.waypoint == entry + 2*i + 1 && m->waypoints[route.waypoint].type == 4);
        tv_route_exit_tunnel(&route, m);
        CHECK(route.waypoint == entry + 2*i + 2);
    }
    CHECK(tv_route_target_object(&m->waypoints[route.waypoint], o) == 0);
    tv_route_free(&route);
    tv_editor_end_playtest(ed);
    CHECK(!strcmp(m->waypoints[entry].destination, original));
    CHECK(tv_tunnel_load(ed->pod_path, portals.portals[0].level, &tunnel));
    CHECK(tunnel.count == 10 && tunnel.segments[4].end_rx > tunnel.segments[0].start_rx);
    CHECK(tv_objects_load(ed->pod_path, portals.portals[0].level, &objects) && objects.object_count == 1);
    tv_editor_bind_tunnels(ed, &portals);
    CHECK(ed->paths[0].count == 5 && ed->paths[0].pins[2].y == -1 && ed->paths[0].pins[2].entity == 0);
    editor_remove_route(ed, m->waypoint_count - 2);
    CHECK(ed->tunnels.count == 1);
    apply_undo(ed);
    CHECK(ed->tunnels.count == 2);
    apply_redo(ed);
    CHECK(ed->tunnels.count == 1);
    SDL_strlcpy(ed->transmission, "CHANGED", sizeof ed->transmission);
    CHECK(write_episode_pod(ed, path, mods.items, 0));
    CHECK(tv_mods_scan(ed->mods_dir, &mods) && mods.count == 1 && mods.items[0].vox.entry_count == 2);
    CHECK(write_episode_pod(ed, path, mods.items, 2));
    TvPod archive = { 0 };
    CHECK(tv_pod_read_raw(path, &archive));
    CHECK(tv_pod_find(&archive, "ART\\L2C00.RAW") && tv_pod_find(&archive, "ART\\CUST00.RAW"));
    tv_pod_free(&archive);
    char *story = (char *)editor_read_resource("TV/STARTUP.POD", "DATA\\EP1INTRO.TXT", NULL);
    CHECK(story && !strcmp(story, "INTRO\r\n"));
    free(story);
    tv_terrain_free(terrain);
    CHECK(tv_terrain_load_level(ed->pod_path, "LEVEL1-2.LVL", terrain));
    tv_mission_free(&mission);
    CHECK(tv_mission_load(ed->pod_path, "LEVEL1-2.LVL", &mission));
    tv_objects_free(&objects);
    CHECK(tv_objects_load(ed->pod_path, "LEVEL1-2.LVL", &objects));
    tv_tunnel_portals_free(&portals);
    CHECK(tv_tunnel_portals_load(ed->pod_path, "LEVEL1-2.LVL", &portals));
    CHECK(portals.count == 1);
    int theme = ed->theme_index;
    ed->theme_index = 0;
    ed->loading_custom = 1;
    SDL_strlcpy(ed->requested_mod_path, path, sizeof ed->requested_mod_path);
    tv_editor_bind_level(ed, terrain, NULL, NULL, &objects, &mission, "LEVEL1-2.LVL", 1);
    tv_editor_bind_tunnels(ed, &portals);
    CHECK(ed->theme_index == theme && ed->custom_tex_count == 1);
    CHECK(!strcmp(ed->custom_tex[0].label, "swatch.bmp"));
    CHECK(!SDL_strcasecmp(ed->custom_tex[0].name, "L2C00.RAW"));
    CHECK(ed->tunnels.count == 1 && ed->paths[0].pins[2].cave);
    CHECK(write_episode_pod(ed, path, mods.items, 2));
    for (int mode = 0; mode <= TV_EDITOR_MODE_LOAD; ++mode) {
        CHECK(editor_change_mode(ed, (TvEditorMode)mode));
        tv_editor_input_begin(ed);
        tv_editor_input_end(ed);
        tv_editor_step(ed, .01, 1000, 700);
        tv_editor_draw_ui(ed, ed->renderer);
    }
    ed->terrain = t;
    ed->objects = o;
    ed->mission = m;
    ed->custom_mod_loaded = 0;
    tv_mods_free(&mods);
    tv_terrain_free(terrain);
    free(terrain);
    tv_tunnel_free(&tunnel);
    tv_tunnel_portals_free(&portals);
    tv_objects_free(&objects);
    tv_mission_free(&mission);
    tv_pod_set_overlay(NULL);
    tv_terrain_free(t);
    tv_objects_free(o);
    tv_mission_free(m);
    clear_undo(ed);
    editor_tunnels_clear(ed);
    return 0;
}

static void editor_button(TvEditor *ed, SDL_GamepadButton button)
{
    SDL_Event event = { .type = SDL_EVENT_GAMEPAD_BUTTON_DOWN };
    event.gbutton.button = button;
    tv_editor_handle_event(ed, &event);
    event.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    tv_editor_handle_event(ed, &event);
}

static int episode_keyboard_test(TvEditor *ed)
{
    CHECK(editor_change_mode(ed, TV_EDITOR_MODE_EPISODE));
    tv_editor_input_begin(ed);
    tv_editor_set_gamepad(ed, 1);
    tv_editor_input_end(ed);
    tv_editor_draw_ui(ed, ed->renderer);
    char *fields[] = {ed->episode_title, ed->mod_filename, ed->briefing_text, ed->transmission};
    const int centers[] = {310, 364, 440, 538};
    for (int i = 0; i < 4; ++i) {
        size_t n = strlen(fields[i]);
        tv_editor_input_begin(ed);
        ed->cursor_x = 110;
        ed->cursor_y = centers[i];
        editor_button(ed, SDL_GAMEPAD_BUTTON_SOUTH);
        tv_editor_input_end(ed);
        tv_editor_draw_ui(ed, ed->renderer);
        CHECK(ed->osk_text == fields[i]);
        CHECK(ed->osk.multiline == (i >= 2));
        tv_editor_input_begin(ed);
        editor_button(ed, SDL_GAMEPAD_BUTTON_NORTH);
        editor_button(ed, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        editor_button(ed, SDL_GAMEPAD_BUTTON_SOUTH);
        editor_button(ed, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        CHECK(!strcmp(fields[i] + n, "b ") && !ed->turns);
        editor_button(ed, SDL_GAMEPAD_BUTTON_WEST);
        editor_button(ed, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        if (i >= 2) {
            editor_button(ed, SDL_GAMEPAD_BUTTON_DPAD_UP);
            editor_button(ed, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
            editor_button(ed, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
            editor_button(ed, SDL_GAMEPAD_BUTTON_SOUTH);
            CHECK(!strcmp(fields[i] + n, "\n"));
            editor_button(ed, SDL_GAMEPAD_BUTTON_WEST);
        }
        CHECK(strlen(fields[i]) == n);
        editor_button(ed, i % 2 ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_START);
        CHECK(!ed->osk_text && !ed->pad_left && !ed->pad_right);
        tv_editor_input_end(ed);
        tv_editor_draw_ui(ed, ed->renderer);
    }
    tv_editor_input_begin(ed);
    tv_editor_set_gamepad(ed, 0);
    tv_editor_input_end(ed);
    return !editor_change_mode(ed, TV_EDITOR_MODE_TERRAIN);
}

int main(void)
{
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    CHECK(SDL_CreateWindowAndRenderer("editor", 1000, 700, SDL_WINDOW_HIDDEN, &window, &renderer));
    char dir[128], path[192];
    snprintf(dir, sizeof dir, "editor-test-%llu", (unsigned long long)SDL_GetPerformanceCounter());
    CHECK(SDL_CreateDirectory(dir));
    snprintf(path, sizeof path, "%s/world.pod", dir);
    TvEditor *ed = tv_editor_create(window, renderer, "TV/CDROM.POD", dir);
    CHECK(ed && ed->brush_radius == 1 && ed->texture_radius == 1 && ed->brush_strength == 1);
    TvTerrain *t = calloc(1, sizeof *t);
    TvMission m = { 0 };
    TvObjects o = { 0 };
    CHECK(t);
    t->bounded = 1;
    tv_editor_bind_level(ed, t, NULL, NULL, &o, &m, "ARTIC.LVL", 1);
    tv_editor_input_begin(ed);
    tv_editor_set_gamepad(ed, 1);
    SDL_Event pad = { .type = SDL_EVENT_GAMEPAD_BUTTON_DOWN };
    int turns = ed->turns;
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    tv_editor_handle_event(ed, &pad);
    CHECK(ed->turns == (turns + 1) % 4);
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    tv_editor_handle_event(ed, &pad);
    CHECK(ed->turns == turns);
    tv_editor_input_end(ed);
    tv_editor_draw_ui(ed, renderer);
    tv_editor_input_begin(ed);
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    tv_editor_handle_event(ed, &pad);
    CHECK(ed->pad_left && nk_input_is_mouse_down(&tv_nk_sdl3_context(ed->nk)->input, NK_BUTTON_LEFT));
    tv_editor_set_gamepad(ed, 0);
    CHECK(!ed->pad_left && !nk_input_is_mouse_down(&tv_nk_sdl3_context(ed->nk)->input, NK_BUTTON_LEFT));
    tv_editor_input_end(ed);
    CHECK(!episode_keyboard_test(ed));
    reset_flat_terrain(ed);
    apply_brush(ed, 0, 0, 0);
    CHECK(t->heights[0] > 64 && t->heights[255] == 64 && t->heights[255 * 256] == 64);
    tv_editor_begin_playtest(ed, &ed->tunnels);
    CHECK(!t->bounded);
    tv_editor_end_playtest(ed);
    CHECK(t->bounded && t->heights[0] == 64);
    for (int i = 0; i < 4; ++i) editor_turn(ed, 1);
    CHECK(!ed->turns && !ed->camera.yaw);
    CHECK(!pin_tests(ed));
    CHECK(!list_scroll_test(ed));
    tv_terrain_free(t);
    tv_mission_free(&m);
    clear_undo(ed);
    if (SDL_GetPathInfo(ed->pod_path, NULL)) {
        for (int theme = 0; theme < 6; ++theme) {
            ed->theme_index = theme;
            SDL_strlcpy(ed->transmission, "INTRO", sizeof ed->transmission);
            CHECK(!round_trip(ed, path));
            CHECK(SDL_RemovePath(path));
        }
    }
    tv_editor_destroy(ed);
    free(t);
    SDL_RemovePath(dir);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
