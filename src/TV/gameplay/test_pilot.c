#include "test_pilot.h"

#include <math.h>
#include <stdio.h>
#include <strings.h>

static double wrap_delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

static double clamp_input(double value)
{
    return fmax(-1, fmin(1, value));
}

int tv_test_pilot_step(TvTestPilot *pilot, const TvMission *mission, const TvRoute *route,
                       const TvObjects *objects, const TvWeaponTarget *targets, const TvFighter *fighters,
                       const TvTerrain *terrain, const TvTunnelFlight *tunnel,
                       TvWorldSpace space, const TvFlightCamera *camera,
                       double dt, TvPilotInput *input)
{
    double dx, dy, dz, distance, yaw, pitch;
    int target_object = 0, inside_target = 0, fighting = 0;
    const TvWaypoint *point;
    *input = (TvPilotInput){0};
    if (dt <= 0) {
        fprintf(stderr, "Test pilot received an invalid time step\n");
        return 0;
    }
    if (!pilot->initialized || pilot->waypoint != route->waypoint
        || pilot->tunnel_active != tunnel->active) {
        *pilot = (TvTestPilot){.initialized = 1, .waypoint = route->waypoint, .portal_index = SIZE_MAX,
            .target = -1, .fighter_target = -1,
            .tunnel_active = tunnel->active, .best_distance = HUGE_VAL};
        printf("Test pilot: waypoint %zu type %d%s\n", route->waypoint,
               route->waypoint < mission->waypoint_count ? mission->waypoints[route->waypoint].type : -1,
               tunnel->active ? " (tunnel)" : "");
    }
    if (tunnel->active) {
        double ahead = fmin(camera->z + .6, tunnel->tunnel.count - .001);
        size_t index = (size_t)fmax(0, ahead);
        const TvTunnelSegment *s = &tunnel->tunnel.segments[index];
        double t = ahead - index;
        dx = (s->x0 * (1 - t) + s->x1 * t) / 4096.0 - camera->x;
        dy = (s->y0 * (1 - t) + s->y1 * t) / 4096.0 - camera->y;
        dz = .6;
        distance = tunnel->tunnel.count - camera->z;
        if (fighters && targets) {
            double nearest = 3;
            for (size_t i = 0; i < objects->object_count; ++i) {
                double ahead = fighters[i].z - camera->z;
                if (!fighters[i].enabled || objects->objects[i].strength <= 0
                    || ahead < .2 || ahead >= nearest) continue;
                nearest = ahead;
                dx = targets[i].x - camera->x;
                dy = targets[i].y - camera->y;
                dz = ahead;
            }
        }
    } else {
        double x, y, z;
        if (route->finished) return 1;
        if (route->waypoint >= mission->waypoint_count) {
            fprintf(stderr, "Test pilot cannot resolve mission waypoint %zu\n", route->waypoint);
            return 0;
        }
        point = &mission->waypoints[route->waypoint];
        pilot->fighter_cooldown = fmax(0, pilot->fighter_cooldown - dt);
        if (space == TV_SPACE_SURFACE && point->type != 3 && fighters && targets) {
            int32_t id = pilot->fighter_target;
            if (id >= 0 && ((size_t)id >= objects->object_count || !fighters[id].enabled
                            || objects->objects[id].strength <= 0)) {
                if ((size_t)id < objects->object_count && objects->objects[id].strength <= 0)
                    printf("Test pilot destroyed fighter %d\n", id);
                pilot->fighter_target = -1;
                pilot->fighter_cooldown = 2;
                id = -1;
            }
            if (id >= 0 && (pilot->fighter_time >= 10
                || hypot(hypot(wrap_delta(fighters[id].x - camera->x), fighters[id].y - camera->y),
                         wrap_delta(fighters[id].z - camera->z)) > 5)) {
                pilot->fighter_target = -1;
                pilot->fighter_cooldown = 5;
                id = -1;
            }
            if (id < 0 && pilot->fighter_cooldown <= 0) {
                double nearest = 3.5;
                for (size_t i = 0; i < objects->object_count; ++i) {
                    if (!fighters[i].enabled || objects->objects[i].strength <= 0) continue;
                    double d = hypot(hypot(wrap_delta(fighters[i].x - camera->x),
                                           fighters[i].y - camera->y),
                                     wrap_delta(fighters[i].z - camera->z));
                    if (d < nearest) { nearest = d; id = (int32_t)i; }
                }
                if (id >= 0) {
                    pilot->fighter_target = id;
                    pilot->fighter_time = 0;
                    printf("Test pilot engaging fighter %d\n", id);
                }
            }
            if (id >= 0) {
                const TvObjectDefinition *def = &objects->definitions[objects->objects[id].definition];
                double d = hypot(hypot(wrap_delta(fighters[id].x - camera->x), fighters[id].y - camera->y),
                                 wrap_delta(fighters[id].z - camera->z));
                double lead = d / 2.5 * def->motion_weapon.speed / 1048576.0;
                x = targets[id].x + sin(fighters[id].yaw) * cos(fighters[id].pitch) * lead;
                y = targets[id].y + sin(fighters[id].pitch) * lead;
                z = targets[id].z + cos(fighters[id].yaw) * cos(fighters[id].pitch) * lead;
                target_object = fighting = 1;
                pilot->fighter_time += dt;
            }
        }
        if (fighting) {
            /* The mission waypoint remains active while the pilot defends itself. */
        } else if (point->type == 0 || point->type == 5) {
            int32_t id = tv_route_target_object(point, objects);
            if (id < 0 || !targets) {
                fprintf(stderr, "Test pilot cannot resolve target at waypoint %zu\n", route->waypoint);
                return 0;
            }
            if (pilot->target != id) {
                pilot->target = id;
                pilot->best_distance = HUGE_VAL;
                pilot->no_progress = 0;
            }
            x = targets[id].x; y = targets[id].y + targets[id].center_y; z = targets[id].z;
            inside_target = fabs(wrap_delta(targets[id].x - camera->x)) + .08 < targets[id].half_x
                && fabs(targets[id].y - camera->y) + .08 < targets[id].half_y
                && fabs(wrap_delta(targets[id].z - camera->z)) + .08 < targets[id].half_z;
            target_object = 1;
        } else if (point->type == 1 || (space == TV_SPACE_CAVE && point->type == 3)) {
            const TvTunnelPortal *portal = NULL;
            TvTransitionVector origin, right, up, forward;
            if (pilot->portal_index == SIZE_MAX) {
                double nearest = HUGE_VAL;
                for (size_t i = 0; i < tunnel->portals.count; ++i) {
                    const TvTunnelPortal *candidate = &tunnel->portals.portals[i];
                    if (point->type == 1) {
                        if (!strcasecmp(point->destination, candidate->level)) {
                            pilot->portal_index = i;
                            break;
                        }
                    } else if (!candidate->cave_flag) {
                        int changes_route = 0;
                        for (size_t j = 0; j < mission->waypoint_count; ++j) {
                            if (mission->waypoints[j].type == 1
                                && !strcasecmp(mission->waypoints[j].destination, candidate->level)) {
                                changes_route = j + 1 != route->waypoint;
                                break;
                            }
                        }
                        if (changes_route) continue;
                        double px = wrap_delta(tv_world_to_map(candidate->entrance[0]) - camera->x);
                        double pz = wrap_delta(tv_world_to_map(candidate->entrance[2]) - camera->z);
                        double d = px * px + pz * pz;
                        if (d < nearest) { nearest = d; pilot->portal_index = i; }
                    }
                }
            }
            if (pilot->portal_index < tunnel->portals.count)
                portal = &tunnel->portals.portals[pilot->portal_index];
            if (!portal) {
                fprintf(stderr, "Test pilot cannot find a tunnel for waypoint %zu\n", route->waypoint);
                return 0;
            }
            tv_transition_frame(terrain, portal->entrance, 1, &origin, &right, &up, &forward);
            dx = wrap_delta(origin.x - forward.x - camera->x);
            dy = origin.y - forward.y - camera->y;
            dz = wrap_delta(origin.z - forward.z - camera->z);
            if (!pilot->portal_approach && hypot(hypot(dx, dy), dz) < .35) {
                pilot->portal_approach = 1;
                pilot->best_distance = HUGE_VAL;
                pilot->no_progress = 0;
            }
            x = origin.x + forward.x * (pilot->portal_approach ? .2 : -1);
            y = origin.y + forward.y * (pilot->portal_approach ? .2 : -1);
            z = origin.z + forward.z * (pilot->portal_approach ? .2 : -1);
        } else if (point->type == 2 || point->type == 3) {
            x = tv_world_to_map(point->x);
            z = tv_world_to_map(point->z);
            y = space == TV_SPACE_CAVE
                ? (tv_terrain_height(terrain, x, z) + tv_cave_ceiling(terrain, x, z)) / 2
                : tv_terrain_height(terrain, x, z) + 1;
        } else {
            fprintf(stderr, "Test pilot cannot navigate waypoint type %d at %zu\n",
                    point->type, route->waypoint);
            return 0;
        }
        dx = wrap_delta(x - camera->x);
        dy = y - camera->y;
        dz = wrap_delta(z - camera->z);
        distance = hypot(hypot(dx, dy), dz);
        if (space == TV_SPACE_SURFACE && (!target_object || distance > 4)
            && point->type != 1) {
            double ground = tv_terrain_height(terrain, camera->x + dx * .5, camera->z + dz * .5);
            dy = fmax(dy, ground + 1 - camera->y);
        }
    }
    if (fighting) {
        pilot->best_distance = HUGE_VAL;
        pilot->no_progress = 0;
    } else if (distance + .05 < pilot->best_distance) {
        pilot->best_distance = distance;
        pilot->no_progress = 0;
    } else pilot->no_progress += dt;
    if (pilot->no_progress > 120) {
        fprintf(stderr, "Test pilot stalled at waypoint %zu, target %d, space %d, "
                "position %.2f %.2f %.2f, direction %.2f %.2f, offset %.2f %.2f %.2f\n",
                route->waypoint, pilot->target, space, camera->x, camera->y, camera->z,
                camera->yaw, camera->pitch, dx, dy, dz);
        return 0;
    }
    yaw = atan2(dx, dz);
    pitch = atan2(dy, hypot(dx, dz));
    input->turn = clamp_input(remainder(yaw - camera->yaw, 6.283185307179586) * 2);
    input->pitch = clamp_input(remainder(pitch - camera->pitch, 6.283185307179586) * 2);
    input->throttle = tunnel->active || distance >= 3 ? 1 : -1;
    input->fire = tunnel->active || (target_object && (inside_target || (distance < 3
        && fabs(remainder(yaw - camera->yaw, 6.283185307179586)) < .08
        && fabs(remainder(pitch - camera->pitch, 6.283185307179586)) < .08)));
    return 1;
}
