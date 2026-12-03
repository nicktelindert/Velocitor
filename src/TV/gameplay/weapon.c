#include "weapon.h"

#include <math.h>
#include <string.h>

TvImpactType tv_weapon_impact_type(int logic)
{
    if (logic == 33) return TV_IMPACT_BILLOW;
    if (logic == 0 || logic == 1 || logic == 3 || logic == 9 || logic == 10
        || logic == 11 || logic == 14 || logic == 15 || (logic >= 19 && logic <= 21))
        return TV_IMPACT_GROUND;
    return TV_IMPACT_AIR;
}

void tv_weapon_clear_projectiles(TvPlayerWeapon *weapon)
{
    memset(weapon->shots, 0, sizeof(weapon->shots));
    weapon->fire_clock = 0;
    weapon->impact_count = 0;
    weapon->bomb_pending = 0;
}

static double delta(double x)
{
    return x - floor((x + 128.0) / 256.0) * 256.0;
}

void tv_weapon_target_bounds(TvWeaponTarget *target, const TvModel *model, int logic)
{
    target->body_model = model;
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
    target->body_half_x = (max_x - min_x) * .5;
    target->body_half_y = (max_y - min_y) * .5;
    target->body_half_z = (max_z - min_z) * .5;
    if (logic == 0 || logic == 9 || (logic >= 12 && logic <= 14)
        || (logic >= 22 && logic <= 26) || (logic >= 33 && logic <= 37)
        || logic == 41 || logic == 42) {
        target->half_x = x; target->half_y = y; target->half_z = z;
    } else {
        target->half_x = target->half_y = target->half_z = radius;
    }
}

int tv_weapon_target_contact(const TvWeaponTarget *target, const TvFlightCamera *from,
                              const TvFlightCamera *to, int wrapped, double margin,
                              TvTargetContact *contact)
{
    double dx = from->x - target->x, dy = from->y - target->y, dz = from->z - target->z;
    double vx = to->x - from->x, vy = to->y - from->y, vz = to->z - from->z;
    if (target->body_half_x == 0 && target->body_half_y == 0 && target->body_half_z == 0) return 0;
    if (wrapped) { dx = delta(dx); dz = delta(dz); vx = delta(vx); vz = delta(vz); }
    double radius = hypot(hypot(target->body_half_x + margin, target->body_half_y + margin),
                           target->body_half_z + margin)
        + hypot(hypot(target->center_x, target->center_y), target->center_z);
    if (fmin(dx, dx + vx) > radius || fmax(dx, dx + vx) < -radius
        || fmin(dy, dy + vy) > radius || fmax(dy, dy + vy) < -radius
        || fmin(dz, dz + vz) > radius || fmax(dz, dz + vz) < -radius) return 0;
    double cy = cos(target->yaw), sy = sin(target->yaw), cp = cos(target->pitch), sp = sin(target->pitch);
    double forward = dx * sy + dz * cy, movement = vx * sy + vz * cy;
    double start[3] = {dx * cy - dz * sy - target->center_x,
        dy * cp - forward * sp - target->center_y, dy * sp + forward * cp - target->center_z};
    double move[3] = {vx * cy - vz * sy, vy * cp - movement * sp, vy * sp + movement * cp};
    double half[3] = {target->body_half_x + margin, target->body_half_y + margin, target->body_half_z + margin};
    double lo = 0, hi = 1, normal[3] = {0}, depth = INFINITY;
    int nearest = 0, entering = -1;
    for (int axis = 0; axis < 3; ++axis) {
        double gap = half[axis] - fabs(start[axis]);
        if (gap < depth) { depth = gap; nearest = axis; }
        if (fabs(move[axis]) < 1e-12) {
            if (gap < 0) return 0;
        } else {
            double a = (-half[axis] - start[axis]) / move[axis];
            double b = (half[axis] - start[axis]) / move[axis];
            if (a > b) { double t = a; a = b; b = t; }
            if (a >= lo) { lo = a; entering = axis; }
            hi = fmin(hi, b);
            if (lo > hi) return 0;
        }
    }
    if (lo == 0) {
        normal[nearest] = start[nearest] < 0 ? -1 : 1;
        if (depth <= 1e-9 && move[nearest] * normal[nearest] >= 0) return 0;
    } else normal[entering] = move[entering] > 0 ? -1 : 1;
    forward = normal[2] * cp - normal[1] * sp;
    *contact = (TvTargetContact){.fraction = lo, .depth = lo == 0 ? fmax(0, depth) : 0,
        .normal = {normal[0] * cy + forward * sy, normal[1] * cp + normal[2] * sp,
                   -normal[0] * sy + forward * cy}};
    return 1;
}

int tv_weapon_ammo(const TvPlayerWeapon *weapon, TvGun gun)
{
    switch (gun) {
    case TV_GUN_PAC: return weapon->pac_ammo ? weapon->pac_ammo : -1;
    case TV_GUN_ION: return weapon->ion_ammo;
    case TV_GUN_RTL: return weapon->rtl_ammo;
    case TV_GUN_MAM: return weapon->mam_ammo;
    case TV_GUN_SAD: return weapon->sad_ammo;
    case TV_GUN_SWT: return weapon->swt_ammo;
    case TV_GUN_DAM: return weapon->dam_ammo;
    }
    return 0;
}

void tv_weapon_select(TvPlayerWeapon *weapon, TvGun gun)
{
    if (tv_weapon_ammo(weapon, gun)) weapon->selected = gun;
}

int tv_weapon_fire(TvPlayerWeapon *weapon, const TvFlightCamera *player,
                   double speed, int firing, int alive, double dt)
{
    size_t i;
    double sy, cy, sp, cp, sr, cr, velocity, shot_yaw, shot_pitch;
    int *ammo = NULL, mode, n, fired = 0;
    TvGun gun;
    if (dt <= 0) return 0;
    if (!firing || !alive) {
        weapon->fire_clock = 0;
        return 0;
    }
    weapon->fire_clock -= dt;
    if (weapon->fire_clock > 0) return 0;
    gun = weapon->selected;
    if (!tv_weapon_ammo(weapon, gun)) gun = weapon->selected = TV_GUN_PAC;
    weapon->fire_clock += 1.0 / (gun >= TV_GUN_MAM && gun <= TV_GUN_SWT ? 2.0 : 6.0);
    if (weapon->fire_clock < 0) weapon->fire_clock = 0;
    sy = sin(player->yaw); cy = cos(player->yaw);
    sp = sin(player->pitch); cp = cos(player->pitch);
    sr = sin(player->roll); cr = cos(player->roll);
    mode = gun == TV_GUN_PAC ? (weapon->pac_mode ? weapon->pac_mode : 1)
         : gun == TV_GUN_RTL ? (weapon->rtl_mode ? weapon->rtl_mode : 1) : 1;
    velocity = speed + (gun == TV_GUN_ION ? 1.5 : gun == TV_GUN_RTL ? 4.0
                        : gun >= TV_GUN_MAM && gun <= TV_GUN_SWT ? 1.0 : 2.0);
    shot_yaw = player->yaw;
    shot_pitch = player->pitch;
    if (gun == TV_GUN_ION) {
        static const int offsets[5][2] = {{1,0},{0,-1},{0,0},{0,1},{-1,0}};
        const double spread = 6.283185307179586 * 2048 / 65536.0;
        shot_pitch += offsets[weapon->ion_spread][0] * spread;
        shot_yaw += offsets[weapon->ion_spread][1] * spread;
        weapon->ion_spread = (weapon->ion_spread + 1) % 5;
    }
    if (gun == TV_GUN_DAM) {
        weapon->bomb_pending = 1;
        fired = 1;
    } else for (n = 0; n < mode; ++n) {
        double side, up;
        TvPlayerShot *shot;
        for (i = 0; i < TV_PLAYER_SHOT_LIMIT && weapon->shots[i].active; ++i) {}
        if (i == TV_PLAYER_SHOT_LIMIT) break;
        side = mode == 1 ? (weapon->next_muzzle ? -1.0 : 1.0)
             : (n == 0 || n == 3 ? 1.0 : -1.0);
        up = mode == 4 ? (n < 2 ? 1.0 / 32 : -1.0 / 32)
           : gun == TV_GUN_RTL ? 0 : -1.0 / 64;
        side *= gun >= TV_GUN_MAM ? 1.0 / 16 : 1.0 / 32;
        if (gun >= TV_GUN_MAM) up = -1.0 / 16;
        shot = &weapon->shots[i];
        *shot = (TvPlayerShot){
            .x = player->x + sy * cp / 32 + side * (cy * cr - sy * sp * sr)
                 - up * (cy * sr + sy * sp * cr),
            .y = player->y + sp / 32 + side * cp * sr + up * cp * cr,
            .z = player->z + cy * cp / 32 + side * (-sy * cr - cy * sp * sr)
                 - up * (-sy * sr + cy * sp * cr),
            .vx = sin(shot_yaw) * cos(shot_pitch) * velocity, .vy = sin(shot_pitch) * velocity,
            .vz = cos(shot_yaw) * cos(shot_pitch) * velocity, .active = 1,
            .yaw = shot_yaw, .pitch = shot_pitch, .roll = player->roll,
            .ion = gun == TV_GUN_ION, .gun = gun, .target = -1
        };
        fired = 1;
    }
    if (!fired) return 0;
    weapon->next_muzzle = !weapon->next_muzzle;
    switch (gun) {
    case TV_GUN_PAC: ammo = &weapon->pac_ammo; break;
    case TV_GUN_ION: ammo = &weapon->ion_ammo; break;
    case TV_GUN_RTL: ammo = &weapon->rtl_ammo; break;
    case TV_GUN_MAM: ammo = &weapon->mam_ammo; break;
    case TV_GUN_SAD: ammo = &weapon->sad_ammo; break;
    case TV_GUN_SWT: ammo = &weapon->swt_ammo; break;
    case TV_GUN_DAM: ammo = &weapon->dam_ammo; break;
    }
    if (ammo && *ammo > 0 && --*ammo == 0) {
        if (gun == TV_GUN_PAC) weapon->pac_mode = 1;
        else if (gun == TV_GUN_RTL && weapon->rtl_mode > 1) {
            weapon->rtl_mode = 1; weapon->rtl_ammo = -1;
        } else weapon->selected = TV_GUN_PAC;
    }
    return 1;
}

static int segment_box(double x, double y, double z, double dx, double dy, double dz,
                       const TvWeaponTarget *target, int surface, double *fraction)
{
    double start[3] = {x - target->x, y - target->y, z - target->z};
    double move[3] = {dx, dy, dz};
    double half[3] = {target->half_x, target->half_y, target->half_z};
    double lo = 0, hi = 1;
    int axis;
    if (surface) { start[0] = delta(start[0]); start[2] = delta(start[2]); }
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

static int shot_damage(const TvPlayerShot *shot)
{
    switch (shot->gun) {
    case TV_GUN_ION: return 0x2000;
    case TV_GUN_MAM: return 0x4000;
    case TV_GUN_SAD: return 0x8000;
    case TV_GUN_SWT: return 0x10000;
    default: return shot->ion ? 0x2000 : 0x1000;
    }
}

static void damage_target(TvPlayerWeapon *weapon, TvObjects *objects, TvFighter *fighters,
                          TvTank *tanks, const TvWeaponTarget *targets, const TvTerrain *terrain,
                          size_t index, int damage, double x, double y, double z)
{
    TvObject *obj = &objects->objects[index];
    const TvObjectDefinition *def = &objects->definitions[obj->definition];
    const TvWeaponTarget *target = &targets[index];
    int destroyed;
    TvWeaponImpact impact;
    if (!target->invulnerable)
        obj->strength = obj->strength <= damage ? 0 : obj->strength - damage;
    destroyed = !target->invulnerable && obj->strength == 0;
    if (!obj->strength) {
        if (def->logic == 9 && !obj->destroyed) {
            int32_t initial = obj->initial_strength > 0 ? obj->initial_strength : 4096;
            obj->destroyed = 1;
            obj->strength = initial > INT32_MAX / 2 ? INT32_MAX : initial * 2;
        }
        if (fighters) fighters[index].enabled = 0;
        if (tanks) tanks[index].pose.enabled = 0;
    }
    impact = (TvWeaponImpact){.x = x, .y = y, .z = z, .size = 60000.0 / 1048576.0,
        .destroyed = destroyed, .type = TV_IMPACT_HIT, .object_index = index,
        .destroyed_wreck = destroyed && def->logic == 9 && obj->strength == 0};
    if (destroyed) {
        double cy = cos(target->yaw), sy = sin(target->yaw);
        double cp = cos(target->pitch), sp = sin(target->pitch);
        double forward = target->center_z * cp - target->center_y * sp;
        impact.x = target->x + target->center_x * cy + forward * sy;
        impact.y = target->y + target->center_y * cp + target->center_z * sp;
        impact.z = target->z - target->center_x * sy + forward * cy;
        impact.size = fmax(0.06, def->radius / 1048576.0);
        impact.type = tv_weapon_impact_type(def->logic);
        if (impact.type == TV_IMPACT_BILLOW) impact.size *= 0.5;
        if (terrain && (impact.type == TV_IMPACT_GROUND || impact.type == TV_IMPACT_BILLOW))
            impact.y = tv_terrain_height(terrain, impact.x, impact.z);
    }
    weapon->impacts[weapon->impact_count++] = impact;
}

size_t tv_weapon_bomb(TvPlayerWeapon *weapon, TvPlayerHealth *health, TvObjects *objects, TvFighter *fighters,
                      TvTank *tanks, const TvWeaponTarget *targets, const TvTerrain *terrain,
                      const TvFlightCamera *player, size_t start)
{
    size_t i;
    if (!start) health->shields = 65535;
    weapon->impact_count = 0;
    for (i = start; i < objects->object_count && weapon->impact_count < TV_PLAYER_SHOT_LIMIT; ++i) {
        double dx = targets[i].x - player->x, dz = targets[i].z - player->z;
        if (terrain) { dx = delta(dx); dz = delta(dz); }
        if (objects->objects[i].strength <= 0 || fabs(dx) > 5 || fabs(dz) > 5) continue;
        damage_target(weapon, objects, fighters, tanks, targets, terrain, i, 0x10000,
                      targets[i].x, targets[i].y, targets[i].z);
    }
    return i;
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
        if (shot->gun == TV_GUN_SAD || shot->gun == TV_GUN_SWT) {
            if (!shot->target_acquired) {
                for (j = 0; j < objects->object_count; ++j) {
                    double tx = targets[j].x - shot->x, tz = targets[j].z - shot->z;
                    if (terrain) { tx = delta(tx); tz = delta(tz); }
                    if (objects->objects[j].strength > 0 && !objects->objects[j].destroyed
                        && fabs(tx) < 5 && fabs(tz) < 5) {
                        shot->target = (int32_t)j;
                        break;
                    }
                }
                shot->target_acquired = 1;
            }
            if (shot->target >= 0 && (size_t)shot->target < objects->object_count
                && objects->objects[shot->target].strength > 0) {
                double tx = targets[shot->target].x - shot->x;
                double ty = targets[shot->target].y - shot->y;
                double tz = targets[shot->target].z - shot->z;
                double length, speed = hypot(hypot(shot->vx, shot->vy), shot->vz);
                if (terrain) { tx = delta(tx); tz = delta(tz); }
                length = hypot(hypot(tx, ty), tz);
                if (length > 1e-12) {
                    shot->vx = tx / length * speed; shot->vy = ty / length * speed;
                    shot->vz = tz / length * speed;
                    shot->yaw = atan2(shot->vx, shot->vz);
                    shot->pitch = atan2(shot->vy, hypot(shot->vx, shot->vz));
                }
            }
        }
        if (shot->gun >= TV_GUN_MAM && shot->gun <= TV_GUN_SWT) {
            double speed = hypot(hypot(shot->vx, shot->vy), shot->vz);
            if (speed > 0 && speed < 4) {
                double factor = fmin(4, speed + dt) / speed;
                shot->vx *= factor; shot->vy *= factor; shot->vz *= factor;
            }
        }
        step = fmin(dt, (shot->gun >= TV_GUN_MAM && shot->gun <= TV_GUN_SWT ? 3.0 : 2.0) - shot->age);
        dx = shot->vx * step; dy = shot->vy * step; dz = shot->vz * step;
        for (j = 0; j < objects->object_count; ++j) {
            TvObject *obj = &objects->objects[j];
            double fraction;
            if (obj->strength <= 0
                || !segment_box(shot->x, shot->y, shot->z, dx, dy, dz, &targets[j],
                                terrain != NULL, &fraction)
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
            if (collision(context, &start, &end, shot_damage(shot))) {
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
            damage_target(weapon, objects, fighters, tanks, targets, terrain, closest_index,
                          shot_damage(shot), shot->x + dx * closest,
                          shot->y + dy * closest, shot->z + dz * closest);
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
        if (shot->age >= (shot->gun >= TV_GUN_MAM && shot->gun <= TV_GUN_SWT ? 3.0 : 2.0)
            || (terrain && shot->y < tv_terrain_height(terrain, shot->x, shot->z)))
            shot->active = 0;
    }
    return hits;
}

int tv_weapon_step(TvPlayerWeapon *weapon, TvObjects *objects, TvFighter *fighters,
                   TvTank *tanks, const TvWeaponTarget *targets, const TvTerrain *terrain, double dt)
{
    return tv_weapon_step_collide(weapon, objects, fighters, tanks, targets, terrain, dt, NULL, NULL);
}
