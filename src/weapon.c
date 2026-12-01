#include "weapon.h"

#include <math.h>
#include <string.h>

void tv_weapon_clear_projectiles(TvPlayerWeapon *weapon)
{
    memset(weapon->shots, 0, sizeof(weapon->shots));
    weapon->fire_clock = 0;
    weapon->impact_count = 0;
}

static double delta(double x)
{
    return x - floor((x + 128.0) / 256.0) * 256.0;
}

void tv_weapon_target_bounds(TvWeaponTarget *target, const TvModel *model, int logic)
{
    double x = 0, y = 0, z = 0, radius = 0;
    double min_x = 0, min_y = 0, min_z = 0, max_x = 0, max_y = 0, max_z = 0;
    size_t i;
    for (i = 0; i < model->vertex_count; ++i) {
        const TvModelVertex *v = &model->vertices[i];
        double vx = (double)v->x / model->scale / 16.0;
        double vy = (double)v->y / model->scale / 16.0;
        double vz = (double)v->z / model->scale / 16.0;
        if (i == 0) {
            min_x = max_x = vx; min_y = max_y = vy; min_z = max_z = vz;
        } else {
            min_x = fmin(min_x, vx); max_x = fmax(max_x, vx);
            min_y = fmin(min_y, vy); max_y = fmax(max_y, vy);
            min_z = fmin(min_z, vz); max_z = fmax(max_z, vz);
        }
        x = fmax(x, fabs(vx)); y = fmax(y, fabs(vy)); z = fmax(z, fabs(vz));
        radius = fmax(radius, hypot(hypot(vx, vy), vz));
    }
    target->center_x = (min_x + max_x) * 0.5;
    target->center_y = (min_y + max_y) * 0.5;
    target->center_z = (min_z + max_z) * 0.5;
    if (logic == 0 || logic == 9 || (logic >= 12 && logic <= 14)
        || (logic >= 22 && logic <= 26) || (logic >= 33 && logic <= 37)
        || logic == 41 || logic == 42) {
        target->half_x = x; target->half_y = y; target->half_z = z;
    } else {
        target->half_x = target->half_y = target->half_z = radius;
    }
}

int tv_weapon_fire(TvPlayerWeapon *weapon, const TvFlightCamera *player,
                   double speed, int firing, int alive, double dt)
{
    size_t i;
    double sy, cy, sp, cp, sr, cr, side, velocity, shot_yaw, shot_pitch;
    int ion;
    TvPlayerShot *shot;
    if (dt <= 0) return 0;
    if (!firing || !alive) {
        weapon->fire_clock = 0;
        return 0;
    }
    weapon->fire_clock -= dt;
    if (weapon->fire_clock > 0) return 0;
    for (i = 0; i < TV_PLAYER_SHOT_LIMIT && weapon->shots[i].active; ++i) {}
    if (i == TV_PLAYER_SHOT_LIMIT) return 0;
    weapon->fire_clock += 1.0 / 6.0;
    if (weapon->fire_clock < 0) weapon->fire_clock = 0;
    sy = sin(player->yaw); cy = cos(player->yaw);
    sp = sin(player->pitch); cp = cos(player->pitch);
    sr = sin(player->roll); cr = cos(player->roll);
    side = weapon->next_muzzle ? -1.0 / 32.0 : 1.0 / 32.0;
    weapon->next_muzzle = !weapon->next_muzzle;
    ion = weapon->selected_ion && weapon->ion_ammo > 0;
    velocity = speed + (ion ? 1.5 : 2.0);
    shot_yaw = player->yaw;
    shot_pitch = player->pitch;
    if (ion) {
        static const int offsets[5][2] = {{1,0},{0,-1},{0,0},{0,1},{-1,0}};
        const double spread = 6.283185307179586 * 2048 / 65536.0;
        shot_pitch += offsets[weapon->ion_spread][0] * spread;
        shot_yaw += offsets[weapon->ion_spread][1] * spread;
        weapon->ion_spread = (weapon->ion_spread + 1) % 5;
        --weapon->ion_ammo;
        if (!weapon->ion_ammo) weapon->selected_ion = 0;
    }
    shot = &weapon->shots[i];
    *shot = (TvPlayerShot){
        player->x + sy * cp / 32 + side * (cy * cr - sy * sp * sr)
            + (cy * sr + sy * sp * cr) / 64,
        player->y + sp / 32 + side * cp * sr - cp * cr / 64,
        player->z + cy * cp / 32 + side * (-sy * cr - cy * sp * sr)
            + (-sy * sr + cy * sp * cr) / 64,
        sin(shot_yaw) * cos(shot_pitch) * velocity, sin(shot_pitch) * velocity,
        cos(shot_yaw) * cos(shot_pitch) * velocity, 0, 1,
        shot_yaw, shot_pitch, player->roll, ion
    };
    return 1;
}

static int segment_box(double x, double y, double z, double dx, double dy, double dz,
                       const TvWeaponTarget *target, double *fraction)
{
    double start[3] = {delta(x - target->x), y - target->y, delta(z - target->z)};
    double move[3] = {dx, dy, dz};
    double half[3] = {target->half_x, target->half_y, target->half_z};
    double lo = 0, hi = 1;
    int axis;
    for (axis = 0; axis < 3; ++axis) {
        double a, b;
        if (fabs(move[axis]) < 1e-12) {
            if (fabs(start[axis]) > half[axis]) return 0;
            continue;
        }
        a = (-half[axis] - start[axis]) / move[axis];
        b = (half[axis] - start[axis]) / move[axis];
        if (a > b) { double t = a; a = b; b = t; }
        lo = fmax(lo, a); hi = fmin(hi, b);
        if (lo > hi) return 0;
    }
    *fraction = lo;
    return 1;
}

int tv_weapon_step_collide(TvPlayerWeapon *weapon, TvObjects *objects, TvFighter *fighters,
                   TvTank *tanks, const TvWeaponTarget *targets,
                   const TvTerrain *terrain, double dt, TvFlightCollision collision, void *context)
{
    size_t i, j;
    int hits = 0;
    weapon->impact_count = 0;
    if (dt <= 0) return 0;
    for (i = 0; i < TV_PLAYER_SHOT_LIMIT; ++i) {
        TvPlayerShot *shot = &weapon->shots[i];
        double step, dx, dy, dz, closest = 2.0;
        size_t closest_index = objects->object_count;
        if (!shot->active) continue;
        step = fmin(dt, 2.0 - shot->age);
        dx = shot->vx * step; dy = shot->vy * step; dz = shot->vz * step;
        for (j = 0; j < objects->object_count; ++j) {
            TvObject *obj = &objects->objects[j];
            double fraction;
            if (obj->strength <= 0
                || !segment_box(shot->x, shot->y, shot->z, dx, dy, dz, &targets[j], &fraction)
                || fraction >= closest)
                continue;
            closest = fraction;
            closest_index = j;
        }
        if (collision) {
            double fraction = fmin(1, closest);
            TvFlightCamera start = {.x = shot->x, .y = shot->y, .z = shot->z};
            TvFlightCamera end = {.x = shot->x + dx * fraction, .y = shot->y + dy * fraction,
                                  .z = shot->z + dz * fraction};
            if (collision(context, &start, &end, shot->ion ? 8192 : 4096)) {
                shot->active = 0;
                continue;
            }
        }
        {
            double distance = hypot(hypot(dx, dy), dz);
            int samples = (int)ceil(distance * 32.0), sample;
            if (samples < 1) samples = 1;
            for (sample = 0; sample <= samples; ++sample) {
                double f = (double)sample / samples;
                if (f >= closest) break;
                if (terrain && shot->y + f * dy < tv_terrain_height(terrain, shot->x + f * dx, shot->z + f * dz)) {
                    closest_index = objects->object_count;
                    shot->active = 0;
                    break;
                }
            }
        }
        if (closest_index < objects->object_count) {
            TvObject *obj = &objects->objects[closest_index];
            const TvObjectDefinition *def = &objects->definitions[obj->definition];
            const TvWeaponTarget *target = &targets[closest_index];
            int destroyed;
            TvWeaponImpact impact;
            int damage = shot->ion ? 8192 : 4096;
            obj->strength = obj->strength <= damage ? 0 : obj->strength - damage;
            destroyed = obj->strength == 0;
            if (!obj->strength) {
                if (def->logic == 9 && !obj->destroyed) {
                    int32_t initial = obj->initial_strength > 0 ? obj->initial_strength : 4096;
                    obj->destroyed = 1;
                    obj->strength = initial > INT32_MAX / 2 ? INT32_MAX : initial * 2;
                }
                if (fighters) fighters[closest_index].enabled = 0;
                if (tanks) tanks[closest_index].pose.enabled = 0;
            }
            impact = (TvWeaponImpact){.x = shot->x + dx * closest,
                .y = shot->y + dy * closest, .z = shot->z + dz * closest,
                .size = 60000.0 / 1048576.0, .destroyed = destroyed, .type = TV_IMPACT_HIT,
                .object_index = closest_index,
                .destroyed_wreck = destroyed && def->logic == 9 && obj->strength == 0};
            if (destroyed) {
                double cy = cos(target->yaw), sy = sin(target->yaw);
                double cp = cos(target->pitch), sp = sin(target->pitch);
                double forward = target->center_z * cp - target->center_y * sp;
                impact.x = target->x + target->center_x * cy + forward * sy;
                impact.y = target->y + target->center_y * cp + target->center_z * sp;
                impact.z = target->z - target->center_x * sy + forward * cy;
                impact.size = fmax(0.06, def->radius / 1048576.0);
                if (def->logic == 33) {
                    impact.type = TV_IMPACT_BILLOW;
                    impact.size *= 0.5;
                } else if (def->logic == 0 || def->logic == 1 || def->logic == 3
                           || def->logic == 9 || def->logic == 10 || def->logic == 11
                           || def->logic == 14 || def->logic == 15
                           || (def->logic >= 19 && def->logic <= 21)) {
                    impact.type = TV_IMPACT_GROUND;
                } else impact.type = TV_IMPACT_AIR;
                if (terrain && (impact.type == TV_IMPACT_GROUND || impact.type == TV_IMPACT_BILLOW))
                    impact.y = tv_terrain_height(terrain, impact.x, impact.z);
            }
            weapon->impacts[weapon->impact_count++] = impact;
            shot->active = 0;
            ++hits;
        }
        if (!shot->active) continue;
        shot->x += dx; shot->y += dy; shot->z += dz;
        if (terrain) {
            shot->x -= floor(shot->x / 256.0) * 256.0;
            shot->z -= floor(shot->z / 256.0) * 256.0;
        }
        shot->age += step;
        if (shot->age >= 2.0 || (terrain && shot->y < tv_terrain_height(terrain, shot->x, shot->z)))
            shot->active = 0;
    }
    return hits;
}

int tv_weapon_step(TvPlayerWeapon *weapon, TvObjects *objects, TvFighter *fighters,
                   TvTank *tanks, const TvWeaponTarget *targets, const TvTerrain *terrain, double dt)
{
    return tv_weapon_step_collide(weapon, objects, fighters, tanks, targets, terrain, dt, NULL, NULL);
}
