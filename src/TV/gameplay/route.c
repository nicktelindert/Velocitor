#include "route.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <SDL3/SDL.h>

static double delta(double x)
{
    return x - floor((x + 128.0) / 256.0) * 256.0;
}

int tv_route_init(TvRoute *route, const TvMission *mission)
{
    *route = (TvRoute){0};
    if (mission->waypoint_count) {
        route->completed = calloc(mission->waypoint_count, sizeof(*route->completed));
        if (!route->completed) {
            fprintf(stderr, "Cannot allocate route state\n");
            return 0;
        }
    }
    if (mission->waypoint_count && mission->waypoints[0].type == 6)
        route->waypoint = 1;
    return 1;
}

void tv_route_free(TvRoute *route)
{
    free(route->completed);
    *route = (TvRoute){0};
}

int tv_route_boss_protected(const TvWaypoint *waypoint, const TvObjects *objects)
{
    if (waypoint->type != 5) return 0;
    for (size_t i = 0; i < waypoint->target_count; ++i) {
        int32_t id = waypoint->target_ids[i];
        if (id >= 0 && (size_t)id < objects->object_count
            && objects->objects[id].strength > 0) return 1;
    }
    return 0;
}

int32_t tv_route_target_object(const TvWaypoint *waypoint, const TvObjects *objects)
{
    size_t i;
    int32_t target = -1;
    if (waypoint->type != 0 && waypoint->type != 5) return -1;
    for (i = 0; i < waypoint->target_count; ++i) {
        int32_t id = waypoint->target_ids[i];
        if (id >= 0 && (size_t)id < objects->object_count
            && objects->objects[id].strength > 0
            && (waypoint->type == 5 || !objects->objects[id].destroyed)) {
            target = id;
            if (waypoint->type == 0) return id;
        }
    }
    if (target >= 0) return target;
    if (waypoint->type == 5 && waypoint->boss_id >= 0
        && (size_t)waypoint->boss_id < objects->object_count) {
        const TvObject *boss = &objects->objects[waypoint->boss_id];
        if (boss->strength > 0 && !boss->destroyed) return waypoint->boss_id;
    }
    return -1;
}

int tv_route_target_position(const TvWaypoint *waypoint, const TvObjects *objects,
                             const TvFighter *fighters, const TvTank *tanks,
                             double *x, double *y, double *z)
{
    int32_t id;
    const TvObject *obj;
    const TvObjectDefinition *def;
    *x = tv_world_to_map(waypoint->x);
    *y = waypoint->y / 1048576.0;
    *z = tv_world_to_map(waypoint->z);
    if (waypoint->type != 0 && waypoint->type != 5) return 1;
    id = tv_route_target_object(waypoint, objects);
    if (id < 0) return 0;
    obj = &objects->objects[id];
    def = &objects->definitions[obj->definition];
    *x = tv_world_offset_to_map(obj->x, def->offset_x);
    *z = tv_world_offset_to_map(obj->z, def->offset_z);
    if (fighters && fighters[id].enabled) {
        *x = fighters[id].x; *y = fighters[id].y; *z = fighters[id].z;
    } else if (tanks && tanks[id].pose.enabled) {
        *x = tanks[id].pose.x; *y = tanks[id].pose.y; *z = tanks[id].pose.z;
    }
    return 1;
}

void tv_route_step(TvRoute *route, const TvMission *mission, const TvObjects *objects,
                   const TvFlightCamera *player, double dt)
{
    const TvWaypoint *waypoint;
    double x, y, z;
    if (dt <= 0) return;
    route->notice_time = fmax(0, route->notice_time - dt);
    if (!route->notice_time) route->notice = TV_ROUTE_NO_NOTICE;
    if (route->finished) return;
    if (route->waypoint >= mission->waypoint_count) {
        route->finished = mission->waypoint_count > 0;
        return;
    }
    waypoint = &mission->waypoints[route->waypoint];
    if ((waypoint->type == 0 || waypoint->type == 5)
        && !tv_route_target_position(waypoint, objects, NULL, NULL, &x, &y, &z)) {
        if (!route->completed[route->waypoint]) {
            route->completed[route->waypoint] = 1;
            route->notice = waypoint->type == 5 ? TV_ROUTE_BOSS_DESTROYED
                : route->waypoint + 1 < mission->waypoint_count
                && mission->waypoints[route->waypoint + 1].type == 3
                ? TV_ROUTE_MISSION_COMPLETE : TV_ROUTE_TARGET_DESTROYED;
            route->notice_time = 1.0;
        }
        ++route->waypoint;
    } else if (waypoint->type == 2
               && hypot(delta(tv_world_to_map(waypoint->x) - player->x),
                        delta(tv_world_to_map(waypoint->z) - player->z)) < 2.5) {
        ++route->waypoint;
        route->notice = TV_ROUTE_CHECKPOINT;
        route->notice_time = 1.0;
    } else if (waypoint->type == 3
               && hypot(delta(tv_world_to_map(waypoint->x) - player->x),
                        delta(tv_world_to_map(waypoint->z) - player->z)) < .9375) {
        route->finished = 1;
    }
    if (route->waypoint >= mission->waypoint_count) route->finished = 1;
}

static int mandatory_pending_before(const TvRoute *route, const TvMission *mission,
                                    const TvObjects *objects, size_t limit)
{
    for (size_t k = route->waypoint; k < limit && k < mission->waypoint_count; ++k) {
        const TvWaypoint *w = &mission->waypoints[k];
        if (w->type != 0 && w->type != 5) continue;
        if (!objects || tv_route_target_object(w, objects) >= 0) return 1;
    }
    return 0;
}

int tv_route_tunnel_blocked(const TvRoute *route, const TvMission *mission,
                            const TvObjects *objects, const char *level)
{
    if (route->waypoint < mission->waypoint_count
        && mission->waypoints[route->waypoint].type == 5)
        return 1;
    if (!level) return 0;
    for (size_t i = route->waypoint; i < mission->waypoint_count; ++i) {
        if (mission->waypoints[i].type == 1
            && SDL_strcasecmp(mission->waypoints[i].destination, level) == 0)
            return mandatory_pending_before(route, mission, objects, i);
    }
    return 0;
}

void tv_route_enter_tunnel(TvRoute *route, const TvMission *mission,
                           const TvObjects *objects, const char *level)
{
    size_t i;
    for (i = route->waypoint; i < mission->waypoint_count; ++i) {
        if (mission->waypoints[i].type == 1
            && SDL_strcasecmp(mission->waypoints[i].destination, level) == 0) {
            if (!mandatory_pending_before(route, mission, objects, i))
                route->waypoint = i + 1;
            return;
        }
    }
    /* Unlisted or already-passed tunnels leave the current mission waypoint unchanged. */
}

void tv_route_exit_tunnel(TvRoute *route, const TvMission *mission)
{
    if (route->waypoint < mission->waypoint_count && mission->waypoints[route->waypoint].type == 4)
        ++route->waypoint;
}
