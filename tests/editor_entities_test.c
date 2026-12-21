#include "editor_test_common.h"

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

static int check_generated_route(const TvEditor *ed)
{
    static const int types[] = { 6, 0, 1, 4, 0, 0, 1, 4, 2, 0, 0, 3 };
    const TvTerrain *terrain = ed->terrain;
    const TvMission *m = ed->mission;
    const TvObjects *objects = ed->objects;
    CHECK(m->waypoint_count == SDL_arraysize(types) && ed->tunnels.count == 2);
    CHECK(editor_tunnels_valid(ed) && ed->mode == TV_EDITOR_MODE_TERRAIN);
    double prev_dist = 0.0;
    for (size_t i = 0; i < m->waypoint_count; ++i) {
        const TvWaypoint *w = &m->waypoints[i];
        CHECK(w->type == types[i]);
        if (i > 0) CHECK(hypot(w->x - w[-1].x, w->z - w[-1].z) / 1048576.0 <= 10.001);
        if (w->type == 0) {
            double d = hypot((double)w->x - m->waypoints[0].x, (double)w->z - m->waypoints[0].z);
            CHECK(d >= prev_dist);
            prev_dist = d;
        }
    }
    const TvWaypoint *start = m->waypoints, *first = start + 1;
    double x = tv_world_to_map(start->x), z = tv_world_to_map(start->z);
    double dx = tv_world_to_map(first->x) - x, dz = tv_world_to_map(first->z) - z;
    if (ed->theme_index == 2)
        CHECK(!check_desert_approach(terrain, m, objects));
    else
        CHECK(hypot(dx, dz) <= 8.001 && hypot(dx, dz) >= 3.999);

    int targets = 0, enemies = 0;
    for (size_t i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        if (!object_is_target(m, (int32_t)i) &&
            classify_definition(&objects->definitions[obj->definition]) == ENT_CAT_ENEMIES)
            ++enemies;
    }
    for (size_t i = 0; i < m->waypoint_count; ++i)
        if (m->waypoints[i].type == 0) ++targets;
    CHECK(targets == 5 && enemies == 24);
    return 0;
}

int main(void)
{
    EdTestFixture fx;
    CHECK(ed_fixture_init(&fx, "editor-entities-test"));
    TvEditor *ed = fx.ed;
    TvMission *m = ed->mission;
    TvObjects *o = ed->objects;

    /* 25-waypoint / target cap enforcement without silent drop or truncation. */
    CHECK(m->waypoint_count == 1); /* START */
    for (int i = 1; i < EDITOR_MAX_WAYPOINTS; ++i) {
        CHECK(add_waypoint(m, 2, 20.0 + i, 2.0, 20.0, "NAV", -1));
    }
    CHECK(m->waypoint_count == EDITOR_MAX_WAYPOINTS);
    CHECK(!add_waypoint(m, 2, 99.0, 2.0, 99.0, "OVERFLOW", -1));
    CHECK(m->waypoint_count == EDITOR_MAX_WAYPOINTS);

    /* editor_add_nav rejects cleanly at 25 and sets a clear status message. */
    ed->status_msg[0] = '\0';
    editor_add_nav(ed);
    CHECK(m->waypoint_count == EDITOR_MAX_WAYPOINTS);
    CHECK(strstr(ed->status_msg, "25") != NULL);

    /* Replacing an existing DUN at 25 stays at 25; adding a brand-new DUN at 25 is rejected. */
    CHECK(!add_waypoint(m, 3, 50.0, 4.0, 50.0, "DUN", -1));
    remove_waypoint_at(m, m->waypoint_count - 1);
    CHECK(add_waypoint(m, 3, 50.0, 4.0, 50.0, "DUN", -1));
    CHECK(m->waypoint_count == EDITOR_MAX_WAYPOINTS);
    CHECK(add_waypoint(m, 3, 60.0, 4.0, 60.0, "DUN", -1)); /* Replace existing DUN */
    CHECK(m->waypoint_count == EDITOR_MAX_WAYPOINTS && m->waypoints[EDITOR_MAX_WAYPOINTS - 1].type == 3);

    /* Tunnel addition (2 waypoints) is rejected if fewer than 2 slots remain. */
    remove_waypoint_at(m, m->waypoint_count - 1);
    CHECK(m->waypoint_count == EDITOR_MAX_WAYPOINTS - 1);
    CHECK(!add_linked_tunnel(ed, 10.5, 0, 10.5, 20.5, 0, 10.5));
    CHECK(ed->tunnels.count == 0 && m->waypoint_count == EDITOR_MAX_WAYPOINTS - 1);

    /* Entity placement, auto-target cap handling, and removal. */
    TvObjectDefinition def = { 0 };
    SDL_strlcpy(def.model, "BASE.BIN", sizeof(def.model));
    SDL_strlcpy(def.description, "Target Base", sizeof(def.description));
    o->definitions = &def;
    o->definition_count = 1;
    ed->selected_def = 0;
    ed->auto_target = 1;
    place_entity_at(ed, 40, 40); /* fills 25th slot */
    CHECK(o->object_count == 1 && m->waypoint_count == EDITOR_MAX_WAYPOINTS);
    place_entity_at(ed, 45, 45); /* 26th waypoint rejected with status message */
    CHECK(o->object_count == 2 && m->waypoint_count == EDITOR_MAX_WAYPOINTS);
    CHECK(strstr(ed->status_msg, "25") != NULL);
    remove_entity_near(ed, 40.5, 40.5);
    CHECK(o->object_count == 1 && m->waypoint_count == EDITOR_MAX_WAYPOINTS - 1);
    editor_clear_entities(ed);
    CHECK(o->object_count == 0 && m->waypoint_count == 1 && m->waypoints[0].type == 6);
    o->definitions = NULL;
    o->definition_count = 0;

    /* Generate Mission invariants across themes when game POD is present. */
    if (SDL_GetPathInfo(ed->pod_path, NULL)) {
        for (int theme = 0; theme < 6; ++theme) {
            ed->theme_index = theme;
            CHECK(tv_terrain_load_level(ed->pod_path, kThemes[theme].base_level, fx.terrain));
            CHECK(tv_objects_load(ed->pod_path, kThemes[theme].base_level, o));
            SDL_strlcpy(ed->active_level, kThemes[theme].base_level, sizeof(ed->active_level));
            fx.terrain->bounded = 1;
            reset_flat_terrain(ed);
            generate_theme_terrain(ed);
            generate_mission_route(ed);
            CHECK(!check_generated_route(ed));
            tv_objects_free(o);
            tv_terrain_free(fx.terrain);
        }
    }

    ed_fixture_cleanup(&fx);
    return 0;
}
