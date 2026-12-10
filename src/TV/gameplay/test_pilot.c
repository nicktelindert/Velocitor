#include "test_pilot.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <SDL3/SDL.h>

enum { PREDICTION_STEPS = 240, PREDICTION_HZ = 60 };
static const double prediction_margin = .1, prediction_graze_margin = .3;

static double wrap_delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

static double clamp_input(double value)
{
    return fmax(-1, fmin(1, value));
}

static int object_clear(const TvObjects *objects, const TvWeaponTarget *targets,
                         const size_t *candidates, size_t candidate_count,
                         int wrapped, const TvPlayerOpening *opening, const TvFlightCamera *p, double margin)
{
    if (!targets) return 1;
    for (size_t n = 0; n < candidate_count; ++n) {
        size_t i = candidates[n];
        const TvObject *object = &objects->objects[i];
        const TvWeaponTarget *box = &targets[i];
        TvTargetContact contact;
        if (wrapped && objects->definitions[object->definition].logic == 0) {
            if (tv_player_object_contact(box, opening, p, p, margin, &contact)) return 0;
        } else if (tv_weapon_target_contact(box, p, p, wrapped, margin, &contact)) return 0;
    }
    return 1;
}

static int prediction_candidates(const TvObjects *objects, const TvWeaponTarget *targets,
                                 const TvFlightCamera *camera, int wrapped, double max_speed,
                                 size_t **candidates, size_t *count)
{
    *candidates = NULL;
    *count = 0;
    if (!targets || !objects->object_count) return 1;
    if (objects->object_count > SIZE_MAX / sizeof(**candidates)
        || !(*candidates = malloc(objects->object_count * sizeof(**candidates)))) {
        fprintf(stderr, "Cannot allocate test pilot obstacle candidates\n");
        return 0;
    }
    /* No predicted position can travel farther than this in the four-second horizon. */
    const double reach = max_speed * ((double)PREDICTION_STEPS / PREDICTION_HZ) + 1e-8;
    for (size_t i = 0; i < objects->object_count; ++i) {
        const TvObject *object = &objects->objects[i];
        const TvWeaponTarget *target = &targets[i];
        if (object->strength <= 0 && objects->definitions[object->definition].logic != 0) continue;
        if (target->body_half_x == 0 && target->body_half_y == 0 && target->body_half_z == 0) continue;
        double radius = hypot(hypot(fabs(target->body_half_x) + prediction_graze_margin,
                                    fabs(target->body_half_y) + prediction_graze_margin),
                              fabs(target->body_half_z) + prediction_graze_margin)
            + hypot(hypot(target->center_x, target->center_y), target->center_z);
        double dx = camera->x - target->x, dz = camera->z - target->z;
        if (wrapped) { dx = wrap_delta(dx); dz = wrap_delta(dz); }
        double limit = reach + radius;
        if (fabs(dx) <= limit && fabs(camera->y - target->y) <= limit && fabs(dz) <= limit)
            (*candidates)[(*count)++] = i;
    }
    return 1;
}

static TvTransitionVector tunnel_direction(const TvTunnelFlight *tunnel, const TvFlightCamera *camera)
{
    double ahead = fmin(camera->z + .6, tunnel->tunnel.count - .001);
    size_t index = (size_t)fmax(0, ahead);
    const TvTunnelSegment *s = &tunnel->tunnel.segments[index];
    double t = ahead - index;
    double dx = (s->x0 * (1 - t) + s->x1 * t) / 4096.0 - camera->x;
    double dy = (s->y0 * (1 - t) + s->y1 * t) / 4096.0 - camera->y;
    return (TvTransitionVector){dx, dy, .6};
}

static void tunnel_heading(const TvTunnelFlight *tunnel, const TvFlightCamera *camera,
                            double *yaw, double *pitch)
{
    TvTransitionVector d = tunnel_direction(tunnel, camera);
    *yaw = atan2(d.x, d.z);
    *pitch = atan2(d.y, hypot(d.x, d.z));
}

static double predict_path(const TvObjects *objects, const TvWeaponTarget *targets,
                            const size_t *candidates, size_t candidate_count,
                            const TvTerrain *terrain, const TvTunnelFlight *tunnel, TvWorldSpace space,
                            const TvFlightCamera *camera, const TvFlightControls *controls,
                            double speed, double yaw, double pitch, double throttle, int afterburner, int entering, double margin,
                            TvFlightCamera *end)
{
    TvFlightCamera p = *camera;
    TvFlightControls c = *controls;
    TvPlayerOpening opening;
    const TvPlayerOpening *passage = !tunnel->active && tv_transition_opening(tunnel, terrain, &opening)
        ? &opening : NULL;
    /* Match the pilot's physics tick, including input inertia. */
    const double dt = 1.0 / PREDICTION_HZ;
    double yaw_offset = 0, pitch_offset = 0;
    if (tunnel->active) {
        double center_yaw, center_pitch;
        tunnel_heading(tunnel, camera, &center_yaw, &center_pitch);
        yaw_offset = yaw - center_yaw; pitch_offset = pitch - center_pitch;
    }
    /* A boosted 1.5-second lookahead covers more distance than four seconds at normal speed. */
    int steps = afterburner ? PREDICTION_STEPS * 3 / 8 : PREDICTION_STEPS;
    for (int step = 0; step < steps; ++step) {
        TvFlightCamera previous = p;
        double desired_yaw = yaw, desired_pitch = pitch;
        if (tunnel->active) {
            tunnel_heading(tunnel, &p, &desired_yaw, &desired_pitch);
            desired_yaw += yaw_offset; desired_pitch += pitch_offset;
        }
        double turn = clamp_input(remainder(desired_yaw - p.yaw, 6.283185307179586) * 2);
        double tilt = clamp_input(remainder(desired_pitch - p.pitch, 6.283185307179586) * 2);
        speed = tv_flight_adjust_speed(speed, throttle, dt);
        double actual_speed = afterburner ? TV_FLIGHT_AFTERBURNER_SPEED : speed;
        if (tunnel->active) tv_flight_controlled_advance_tunnel(&p, &c, dt, turn, tilt, actual_speed);
        else tv_flight_controlled_advance_world(&p, &c, dt, turn, tilt, actual_speed);
        if (!tunnel->active && entering) {
            TvTunnelFlight probe = *tunnel;
            TvFlightCamera entry = p;
            if (tv_transition_enter(&probe, terrain, &previous, &entry)) {
                *end = p;
                return 4;
            }
        }
        if (tunnel->active) {
            if (!tv_tunnel_path_clear(tunnel, &previous, &p, step * dt, dt)) {
                *end = previous;
                return step * dt;
            }
            if (p.z >= tunnel->tunnel.count) { *end = p; return 4; }
        } else {
            double clearance = space == TV_SPACE_CAVE ? TV_CAVE_CLEARANCE :
                tv_transition_clearance(tunnel, terrain, &p, TV_FLIGHT_SURFACE_CLEARANCE);
            if (p.y < tv_terrain_height(terrain, p.x, p.z) + clearance
                || (space == TV_SPACE_CAVE
                    && p.y > tv_cave_ceiling(terrain, p.x, p.z) - TV_CAVE_CLEARANCE)) {
                *end = previous;
                return step * dt;
            }
        }
        if (!object_clear(objects, targets, candidates, candidate_count, !tunnel->active, passage, &p, margin)) {
            *end = previous;
            return step * dt;
        }
    }
    *end = p;
    return 4;
}

static int avoid_obstacles(TvTestPilot *pilot, const TvObjects *objects,
                           const TvWeaponTarget *targets, const size_t *candidates, size_t candidate_count,
                           const TvTerrain *terrain,
                           const TvTunnelFlight *tunnel, TvWorldSpace space,
                           const TvFlightCamera *camera, const TvFlightControls *controls,
                           double speed, double yaw, double pitch, double dt, TvPilotInput *input)
{
    TvFlightCamera end;
    if (pilot->avoiding && (pilot->avoidance_time > 0 || !tunnel->active)) {
        double held_yaw = pilot->avoidance_yaw, held_pitch = pilot->avoidance_pitch;
        if (tunnel->active) {
            tunnel_heading(tunnel, camera, &held_yaw, &held_pitch);
            held_yaw += pilot->avoidance_yaw; held_pitch += pilot->avoidance_pitch;
        }
        double clear = predict_path(objects, targets, candidates, candidate_count, terrain, tunnel, space, camera, controls,
            speed, held_yaw, held_pitch, -1, 0, pilot->portal_approach, prediction_margin, &end);
        pilot->avoidance_time = fmax(0, pilot->avoidance_time - dt);
        /* Do not turn back toward an object immediately after a grazing detour. */
        int keep = tunnel->active || pilot->avoidance_time > 0 || predict_path(objects, targets, candidates, candidate_count, terrain, tunnel, space,
            camera, controls, speed, yaw, pitch, input->throttle, 0, pilot->portal_approach, prediction_graze_margin, &end) < 4;
        if (clear >= (tunnel->active ? .5 : 4) && keep) {
            input->turn = clamp_input(remainder(held_yaw - camera->yaw, 6.283185307179586) * 2);
            input->pitch = clamp_input(remainder(held_pitch - camera->pitch, 6.283185307179586) * 2);
            input->throttle = -1;
            return 1;
        }
        pilot->avoidance_time = 0;
    }
    pilot->avoiding = 0;
    double clear = predict_path(objects, targets, candidates, candidate_count, terrain, tunnel, space, camera, controls,
        speed, yaw, pitch, input->throttle, 0, pilot->portal_approach, prediction_margin, &end);
    if (clear >= 4) return 1;
    double best = -HUGE_VAL, best_time = 0, best_yaw = yaw, best_pitch = pitch;
    static const double offsets[] = {0, -.35, .35, -.7, .7, -1.2, 1.2};
    static const double tunnel_offsets[] = {0, -.15, .15, -.3, .3, -.6, .6};
    const double *choices = tunnel->active ? tunnel_offsets : offsets;
    size_t count = tunnel->active ? SDL_arraysize(tunnel_offsets) : SDL_arraysize(offsets);
    for (size_t y = 0; y < count; ++y) {
        for (size_t p = 0; p < count; ++p) {
            double candidate_yaw = yaw + choices[y], candidate_pitch = pitch + choices[p];
            double time = predict_path(objects, targets, candidates, candidate_count, terrain, tunnel, space, camera, controls,
                speed, candidate_yaw, candidate_pitch, -1, 0, pilot->portal_approach, prediction_margin, &end);
            double dx = end.x - camera->x, dz = end.z - camera->z;
            if (!tunnel->active) { dx = wrap_delta(dx); dz = wrap_delta(dz); }
            double progress = (dx * sin(yaw) + dz * cos(yaw)) * cos(pitch)
                + (end.y - camera->y) * sin(pitch);
            double score = time * 1000 + progress - .1 * (fabs(choices[y]) + fabs(choices[p]));
            if (score > best) {
                best = score; best_time = time;
                best_yaw = candidate_yaw; best_pitch = candidate_pitch;
            }
        }
    }
    input->turn = clamp_input(remainder(best_yaw - camera->yaw, 6.283185307179586) * 2);
    input->pitch = clamp_input(remainder(best_pitch - camera->pitch, 6.283185307179586) * 2);
    input->throttle = -1;
    pilot->avoiding = tunnel->active || best_yaw != yaw || best_pitch != pitch;
    pilot->avoidance_time = tunnel->active ? .2 : 1.5;
    pilot->avoidance_yaw = best_yaw;
    pilot->avoidance_pitch = best_pitch;
    if (tunnel->active) {
        double center_yaw, center_pitch;
        tunnel_heading(tunnel, camera, &center_yaw, &center_pitch);
        pilot->avoidance_yaw -= center_yaw; pilot->avoidance_pitch -= center_pitch;
    }
    return best_time >= .3;
}

int tv_test_pilot_step(TvTestPilot *pilot, const TvMission *mission, const TvRoute *route,
                       const TvObjects *objects, const TvWeaponTarget *targets, const TvFighter *fighters, const TvTank *tanks,
                       const TvTerrain *terrain, const TvTunnelFlight *tunnel,
                       TvWorldSpace space, const TvFlightCamera *camera,
                       const TvFlightControls *controls, double speed, double dt, TvPilotInput *input)
{
    double dx, dy, dz, distance, yaw, pitch;
    int target_object = 0;
    const TvWaypoint *point = NULL;
    *input = (TvPilotInput){0};
    if (dt <= 0) {
        fprintf(stderr, "Test pilot received an invalid time step\n");
        return 0;
    }
    if (!pilot->initialized || pilot->waypoint != route->waypoint
        || pilot->tunnel_active != tunnel->active) {
        *pilot = (TvTestPilot){.initialized = 1, .waypoint = route->waypoint, .portal_index = SIZE_MAX,
            .target = -1,
            .tunnel_active = tunnel->active, .best_distance = HUGE_VAL};
        printf("Test pilot: waypoint %zu type %d%s\n", route->waypoint,
               route->waypoint < mission->waypoint_count ? mission->waypoints[route->waypoint].type : -1,
               tunnel->active ? " (tunnel)" : "");
    }
    if (tunnel->active) {
        TvTransitionVector direction = tunnel_direction(tunnel, camera);
        dx = direction.x; dy = direction.y; dz = direction.z;
        distance = tunnel->tunnel.count - camera->z;
    } else {
        double x, y, z;
        if (route->finished) return 1;
        if (route->waypoint >= mission->waypoint_count) {
            fprintf(stderr, "Test pilot cannot resolve mission waypoint %zu\n", route->waypoint);
            return 0;
        }
        point = &mission->waypoints[route->waypoint];
        if (point->type == 0 || point->type == 5) {
            int32_t id = tv_route_target_object(point, objects);
            if (id < 0 || !targets) {
                fprintf(stderr, "Test pilot cannot resolve target at waypoint %zu\n", route->waypoint);
                return 0;
            }
            if (pilot->target != id) {
                pilot->target = id;
                pilot->target_strength = objects->objects[id].strength;
                pilot->attack_retreat = 0;
                pilot->best_distance = HUGE_VAL;
                pilot->no_progress = 0;
            } else if (objects->objects[id].strength < pilot->target_strength) {
                pilot->target_strength = objects->objects[id].strength;
                pilot->best_distance = HUGE_VAL;
                pilot->no_progress = 0;
            }
            x = targets[id].x; y = targets[id].y + targets[id].center_y; z = targets[id].z;
            target_object = 1;
        } else if (point->type == 1 || (space == TV_SPACE_CAVE && point->type == 3)) {
            const TvTunnelPortal *portal = NULL;
            TvTransitionVector origin, right, up, forward;
            if (pilot->portal_index == SIZE_MAX) {
                double nearest = HUGE_VAL;
                for (size_t i = 0; i < tunnel->portals.count; ++i) {
                    const TvTunnelPortal *candidate = &tunnel->portals.portals[i];
                    if (point->type == 1) {
                        if (!SDL_strcasecmp(point->destination, candidate->level)) {
                            pilot->portal_index = i;
                            break;
                        }
                    } else if (!candidate->cave_flag) {
                        int changes_route = 0;
                        for (size_t j = 0; j < mission->waypoint_count; ++j) {
                            if (mission->waypoints[j].type == 1
                                && !SDL_strcasecmp(mission->waypoints[j].destination, candidate->level)) {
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
    if (distance + .05 < pilot->best_distance) {
        pilot->best_distance = distance;
        pilot->no_progress = 0;
    } else pilot->no_progress += dt;
    if (pilot->no_progress > 120) {
        if (tunnel->active) {
            fprintf(stderr, "Test pilot: no tunnel progress for 120 seconds; continuing to maneuver at %.2f %.2f %.2f\n",
                    camera->x, camera->y, camera->z);
            pilot->no_progress = 0;
            pilot->best_distance = distance;
        } else {
            fprintf(stderr, "Test pilot stalled at waypoint %zu, target %d, space %d, "
                    "position %.2f %.2f %.2f, direction %.2f %.2f, offset %.2f %.2f %.2f\n",
                    route->waypoint, pilot->target, space, camera->x, camera->y, camera->z,
                    camera->yaw, camera->pitch, dx, dy, dz);
            return 0;
        }
    }
    yaw = atan2(dx, dz);
    pitch = atan2(dy, hypot(dx, dz));
    const double target_yaw = yaw, target_pitch = pitch;
    if (point && space == TV_SPACE_SURFACE && target_object) {
        int retreat = pilot->attack_retreat ? distance < 4 : distance < 2.5;
        if (retreat != pilot->attack_retreat) {
            pilot->attack_retreat = retreat;
            pilot->avoiding = 0;
            pilot->avoidance_time = 0;
        }
        if (retreat) {
            yaw = atan2(-dx, -dz);
            pitch = atan2(fmax(.5, -dy), hypot(dx, dz));
        }
    }
    const double mission_yaw = yaw, mission_pitch = pitch;
    double aim_distance = distance;
    if (point && !pilot->attack_retreat && space == TV_SPACE_SURFACE && point->type != 1 && point->type != 3
        && (!target_object || distance > 4) && targets) {
        double nearest = 3;
        for (size_t i = 0; i < objects->object_count; ++i) {
            if (objects->objects[i].strength <= 0 || objects->objects[i].destroyed
                || !((fighters && fighters[i].enabled) || (tanks && tanks[i].pose.enabled))) continue;
            double x = targets[i].x, y = targets[i].y + targets[i].center_y, z = targets[i].z;
            double ex = wrap_delta(x - camera->x), ey = y - camera->y, ez = wrap_delta(z - camera->z);
            double d = hypot(hypot(ex, ey), ez);
            if (d >= nearest) continue;
            if (fighters && fighters[i].enabled) {
                const TvObjectDefinition *def = &objects->definitions[objects->objects[i].definition];
                double lead = d / 2.5 * def->motion_weapon.speed / 1048576.0;
                ex += sin(fighters[i].yaw) * cos(fighters[i].pitch) * lead;
                ey += sin(fighters[i].pitch) * lead;
                ez += cos(fighters[i].yaw) * cos(fighters[i].pitch) * lead;
            }
            double enemy_yaw = atan2(ex, ez), enemy_pitch = atan2(ey, hypot(ex, ez));
            if (fabs(remainder(enemy_yaw - mission_yaw, 6.283185307179586)) > .2
                || fabs(remainder(enemy_pitch - mission_pitch, 6.283185307179586)) > .2
                || fabs(remainder(enemy_yaw - camera->yaw, 6.283185307179586)) > .2
                || fabs(remainder(enemy_pitch - camera->pitch, 6.283185307179586)) > .2) continue;
            nearest = d;
            aim_distance = d;
            yaw = enemy_yaw;
            pitch = enemy_pitch;
            target_object = 1;
        }
    }
    input->turn = clamp_input(remainder(yaw - camera->yaw, 6.283185307179586) * 2);
    input->pitch = clamp_input(remainder(pitch - camera->pitch, 6.283185307179586) * 2);
    input->throttle = tunnel->active || distance >= 3 ? 1 : -1;
    double fire_yaw = pilot->attack_retreat ? target_yaw : yaw;
    double fire_pitch = pilot->attack_retreat ? target_pitch : pitch;
    input->fire = tunnel->active || (target_object && (aim_distance < 3
        && fabs(remainder(fire_yaw - camera->yaw, 6.283185307179586)) < .08
        && fabs(remainder(fire_pitch - camera->pitch, 6.283185307179586)) < .08));
    size_t *candidates, candidate_count;
    if (!prediction_candidates(objects, targets, camera, !tunnel->active, TV_FLIGHT_MAX_SPEED,
                               &candidates, &candidate_count)) return 0;
    TvTestPilot saved_pilot = *pilot;
    TvPilotInput saved_input = *input;
    int ok = avoid_obstacles(pilot, objects, targets, candidates, candidate_count, terrain, tunnel, space, camera, controls,
                             speed, yaw, pitch, dt, input);
    if (!ok && (tunnel->active || (space == TV_SPACE_SURFACE && fighters))) {
        size_t remaining = 0;
        /* Tunnel object models and surface aircraft do not cause player collisions. */
        for (size_t n = 0; n < candidate_count; ++n) {
            size_t i = candidates[n];
            int logic = objects->definitions[objects->objects[i].definition].logic;
            if (tunnel->active || (fighters[i].enabled && tv_weapon_impact_type(logic) == TV_IMPACT_AIR)) continue;
            candidates[remaining++] = i;
        }
        if (remaining < candidate_count) {
            *pilot = saved_pilot;
            *input = saved_input;
            ok = avoid_obstacles(pilot, objects, targets, candidates, remaining, terrain, tunnel, space, camera, controls,
                                 speed, yaw, pitch, dt, input);
        }
    }
    if (!ok && tunnel->active) {
        if (!saved_pilot.tunnel_path_warning)
            fprintf(stderr, "Test pilot: tunnel path is blocked; attempting an evasive maneuver\n");
        pilot->tunnel_path_warning = 1;
        ok = 1;
    } else {
        pilot->tunnel_path_warning = 0;
    }
    free(candidates);
    if (ok && point && space == TV_SPACE_SURFACE && !pilot->avoiding && !pilot->attack_retreat
        && input->throttle > 0 && !input->fire && distance > 5 && point->type != 1
        && fabs(remainder(yaw - camera->yaw, 6.283185307179586)) < .1
        && fabs(remainder(pitch - camera->pitch, 6.283185307179586)) < .1) {
        TvFlightCamera end;
        if (!prediction_candidates(objects, targets, camera, 1, TV_FLIGHT_AFTERBURNER_SPEED,
                                   &candidates, &candidate_count)) return 0;
        input->afterburner = predict_path(objects, targets, candidates, candidate_count, terrain, tunnel,
            space, camera, controls, speed, yaw, pitch, input->throttle, 1, 0,
            prediction_margin, &end) >= 4;
        free(candidates);
    }
    if (!ok)
        fprintf(stderr, "Test pilot cannot find a collision-free flight path at %.2f %.2f %.2f\n",
                camera->x, camera->y, camera->z);
    return ok;
}
