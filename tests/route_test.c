#include "route.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    int32_t ids[] = {0, 1};
    TvWaypoint points[] = {{.type = 6}, {.type = 0, .target_count = 2, .target_ids = ids},
                           {.type = 2, .x = 10485760}, {.type = 1},
                           {.type = 0, .target_count = 1, .target_ids = ids}};
    TvMission mission = {.waypoints = points, .waypoint_count = 5};
    TvObjectDefinition defs[] = {{.offset_x = 524288}};
    TvObject placed[] = {{.strength = 4096, .x = 1048576},
                         {.strength = 4096, .x = 4194304}};
    TvObjects objects = {.definitions = defs, .definition_count = 1,
                         .objects = placed, .object_count = 2};
    TvFlightCamera player = {0};
    TvFighter fighters[2] = {{0}, {.enabled = 1, .x = 5, .y = 3, .z = 6}};
    TvTank tanks[2] = {0};
    TvRoute route;
    size_t i;
    double x, y, z;
    CHECK(tv_route_init(&route, &mission));
    CHECK(route.waypoint == 1);
    CHECK(tv_route_target_object(&points[0], &objects) == -1);
    CHECK(tv_route_target_object(&points[1], &objects) == 0);
    CHECK(tv_route_target_position(&points[1], &objects, fighters, tanks, &x, &y, &z));
    CHECK(x == 1.5 && z == 0);
    placed[0].destroyed = 1;
    CHECK(tv_route_target_object(&points[1], &objects) == 1);
    CHECK(tv_route_target_position(&points[1], &objects, fighters, tanks, &x, &y, &z));
    CHECK(x == 5 && y == 3 && z == 6);
    fighters[1].enabled = 0;
    tanks[1].pose = (TvFighter){.enabled = 1, .x = 8, .y = 2, .z = 9};
    CHECK(tv_route_target_position(&points[1], &objects, fighters, tanks, &x, &y, &z));
    CHECK(x == 8 && y == 2 && z == 9);
    tv_route_step(&route, &mission, &objects, &player, 0.1);
    CHECK(route.waypoint == 1 && route.notice == TV_ROUTE_NO_NOTICE);
    placed[1].strength = 0;
    CHECK(tv_route_target_object(&points[1], &objects) == -1);
    tv_route_step(&route, &mission, &objects, &player, 0.1);
    CHECK(route.waypoint == 2 && route.notice == TV_ROUTE_TARGET_DESTROYED && route.notice_time == 1);
    tv_route_step(&route, &mission, &objects, &player, 0.5);
    CHECK(route.waypoint == 2 && route.notice == TV_ROUTE_TARGET_DESTROYED);
    tv_route_step(&route, &mission, &objects, &player, 0.5);
    CHECK(route.notice == TV_ROUTE_NO_NOTICE);
    player.x = 7.5;
    tv_route_step(&route, &mission, &objects, &player, 0.1);
    CHECK(route.waypoint == 2);
    player.x = 7.51;
    tv_route_step(&route, &mission, &objects, &player, 0.1);
    CHECK(route.waypoint == 3 && route.notice == TV_ROUTE_CHECKPOINT);
    tv_route_step(&route, &mission, &objects, &player, 10);
    CHECK(route.waypoint == 3);
    tv_route_next(&route, &mission);
    CHECK(route.waypoint == 4);
    tv_route_next(&route, &mission);
    CHECK(route.waypoint == 1);
    tv_route_step(&route, &mission, &objects, &player, 1);
    CHECK(route.waypoint == 2 && route.notice == TV_ROUTE_NO_NOTICE);
    route.waypoint = mission.waypoint_count;
    tv_route_step(&route, &mission, &objects, &player, 1);
    CHECK(route.waypoint == mission.waypoint_count);
    CHECK(route.finished);
    tv_route_next(&route, &mission);
    CHECK(route.waypoint == 1);
    tv_route_free(&route);
    {
        TvWaypoint goals[] = {{.type = 0, .target_count = 1, .target_ids = ids}, {.type = 3}};
        TvMission goal_mission = {.waypoints = goals, .waypoint_count = 2};
        TvFlightCamera at_goal = {.x = .9375, .y = 100};
        placed[0].destroyed = 0;
        placed[0].strength = 1;
        CHECK(tv_route_init(&route, &goal_mission));
        tv_route_step(&route, &goal_mission, &objects, &at_goal, .1);
        CHECK(!route.finished && route.waypoint == 0);
        placed[0].strength = 0;
        tv_route_step(&route, &goal_mission, &objects, &at_goal, .1);
        CHECK(!route.finished && route.waypoint == 1 && route.notice == TV_ROUTE_MISSION_COMPLETE);
        tv_route_step(&route, &goal_mission, &objects, &at_goal, .1);
        CHECK(!route.finished);
        at_goal.x = 255.07;
        tv_route_step(&route, &goal_mission, &objects, &at_goal, .1);
        CHECK(route.finished);
        tv_route_free(&route);
        CHECK(tv_route_init(&route, &(TvMission){0}));
        tv_route_step(&route, &(TvMission){0}, &objects, &at_goal, .1);
        CHECK(!route.finished);
        tv_route_free(&route);
    }
    if (argc > 1 && strcmp(argv[1], "--real-data") == 0) {
        TvMission real = {0};
        TvObjects real_objects = {0};
        CHECK(tv_mission_load("TV/CDROM.POD", "ARTIC.LVL", &real));
        CHECK(tv_objects_load("TV/CDROM.POD", "ARTIC.LVL", &real_objects));
        CHECK(tv_objects_validate_targets(&real_objects, &real));
        CHECK(tv_route_init(&route, &real));
        CHECK(route.waypoint == 1 && real.waypoints[1].type == 0);
        CHECK(tv_route_target_position(&real.waypoints[1], &real_objects, NULL, NULL, &x, &y, &z));
        real_objects.objects[real.waypoints[1].target_ids[0]].destroyed = 1;
        tv_route_step(&route, &real, &real_objects, &player, 1.0 / 60);
        CHECK(route.waypoint == 2 && route.notice == TV_ROUTE_TARGET_DESTROYED);
        CHECK(tv_route_target_position(&real.waypoints[2], &real_objects, NULL, NULL, &x, &y, &z));
        real_objects.objects[real.waypoints[2].target_ids[0]].strength = 0;
        tv_route_step(&route, &real, &real_objects, &player, 1.0 / 60);
        CHECK(route.waypoint == 3 && real.waypoints[3].type == 1);
        tv_route_step(&route, &real, &real_objects, &player, 1);
        CHECK(route.waypoint == 3);
        CHECK(tv_route_enter_tunnel(&route, &real, "ARTIC-T1.LVL"));
        CHECK(route.waypoint == 4 && real.waypoints[4].type == 4);
        tv_route_exit_tunnel(&route, &real);
        CHECK(route.waypoint == 5 && real.waypoints[5].target_ids[0] == 7);
        tv_route_exit_tunnel(&route, &real);
        CHECK(route.waypoint == 5);
        for (i = 5; i < 8; ++i) {
            real_objects.objects[real.waypoints[i].target_ids[0]].strength = 0;
            tv_route_step(&route, &real, &real_objects, &player, 1.0 / 60);
        }
        CHECK(route.waypoint == 8 && !route.finished && route.notice == TV_ROUTE_MISSION_COMPLETE);
        player.x = tv_world_to_map(real.waypoints[8].x);
        player.z = tv_world_to_map(real.waypoints[8].z);
        tv_route_step(&route, &real, &real_objects, &player, 1.0 / 60);
        CHECK(route.finished);
        tv_route_free(&route);
        tv_objects_free(&real_objects);
        tv_mission_free(&real);
    }
    return 0;
}
