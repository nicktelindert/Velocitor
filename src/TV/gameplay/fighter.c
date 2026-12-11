#include "fighter.h"

#include <math.h>

static const double pi = 3.14159265358979323846;
static const double tile = 1048576.0;

static double wrap(double value)
{
    return value - floor(value / 256.0) * 256.0;
}

static double delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

static double fighter_ground(const TvTerrain *terrain, double x, double z, double radius)
{
    double height = tv_terrain_height(terrain, x, z);
    for (int iz = (int)floor(z - radius); iz <= (int)ceil(z + radius); ++iz)
        for (int ix = (int)floor(x - radius); ix <= (int)ceil(x + radius); ++ix)
            height = fmax(height, tv_terrain_height(terrain, ix, iz));
    return height;
}

void tv_fighter_set_radius(TvFighter *fighter, const TvTerrain *terrain, double radius)
{
    fighter->clearance = fmax(fighter->clearance, fmax(.1, radius) + .1);
    if (fighter->enabled && fighter->state != TV_FIGHTER_TAKEOFF)
        fighter->y = fmax(fighter->y, fighter_ground(terrain, fighter->x, fighter->z,
                                                   fighter->clearance - .1) + fighter->clearance);
}

/* The moving ground units (the C-Nome robots and their kin, logic 19) walk
   the surface with the same pursuit AI as the aircraft: the ground-following
   clearance keeps them on the terrain instead of flying. */
static int fighter_moves(int32_t logic)
{
    return logic == 7 || logic == 8 || logic == 19 || logic == 28
        || logic == 29 || logic == 38 || logic == 39;
}

void tv_fighter_init(TvFighter *fighter, const TvObject *object,
                     const TvObjectDefinition *definition, const TvTerrain *terrain)
{
    double ground_x = tv_world_to_map(object->x);
    double ground_z = tv_world_to_map(object->z);
    *fighter = (TvFighter){0};
    if (object->strength <= 0 || !fighter_moves(definition->logic)) return;
    fighter->enabled = 1;
    fighter->x = tv_world_offset_to_map(object->x, definition->offset_x);
    fighter->z = tv_world_offset_to_map(object->z, definition->offset_z);
    fighter->y = tv_terrain_height(terrain, ground_x, ground_z)
               + (definition->offset_y + definition->radius / 2.0) / tile;
    fighter->yaw = object->yaw * (2.0 * pi / 65536.0);
    fighter->pitch = -object->pitch * (2.0 * pi / 65536.0);
    fighter->state = definition->logic == 28 ? TV_FIGHTER_TAKEOFF : TV_FIGHTER_ATTACK;
    tv_fighter_set_radius(fighter, terrain, definition->radius / tile);
}

void tv_fighter_init_tunnel(TvFighter *fighter, const TvObject *object,
                            const TvObjectDefinition *definition)
{
    *fighter = (TvFighter){0};
    if (definition->logic != 16 || object->strength <= 0) return;
    fighter->enabled = 1;
    fighter->x = (object->x + (double)definition->offset_x) / tile;
    fighter->y = (object->y + (double)definition->offset_y) / tile;
    fighter->z = (object->z + (double)definition->offset_z) / tile;
    fighter->yaw = object->yaw * (2 * pi / 65536.0);
    fighter->pitch = -object->pitch * (2 * pi / 65536.0);
}

int tv_fighter_step_tunnel(TvFighter *fighter, const TvObjectDefinition *definition,
                           const TvFlightCamera *player, double dt)
{
    double dx, dy, dz, horizontal, desired_yaw, desired_pitch, turn, speed;
    if (!fighter->enabled || dt <= 0) return 0;
    dx = player->x - fighter->x; dy = player->y - fighter->y; dz = player->z - fighter->z;
    horizontal = hypot(dx, dz);
    if (hypot(horizontal, dy) > 5) return 0;
    desired_yaw = atan2(dx, dz);
    desired_pitch = atan2(dy, horizontal);
    turn = fmin(1.0, fmax(0.0, definition->motion_weapon.turn / 65536.0 * dt));
    fighter->yaw += remainder(desired_yaw - fighter->yaw, 2 * pi) * turn;
    fighter->pitch += (desired_pitch - fighter->pitch) * turn;
    speed = definition->motion_weapon.speed / tile;
    fighter->x += sin(fighter->yaw) * cos(fighter->pitch) * speed * dt;
    fighter->y += sin(fighter->pitch) * speed * dt;
    fighter->z += cos(fighter->yaw) * cos(fighter->pitch) * speed * dt;
    if (definition->motion_weapon.fire_interval > 0) {
        double interval = definition->motion_weapon.fire_interval / 65536.0;
        fighter->fire_clock += dt;
        if (fighter->fire_clock >= interval) {
            fighter->fire_clock -= interval;
            return horizontal < 2.5;
        }
    }
    return 0;
}

int tv_fighter_step(TvFighter *fighter, const TvObjectDefinition *definition,
                    size_t object_index, const TvTerrain *terrain,
                    const TvFlightCamera *player, double dt)
{
    static const double heading[4] = {0.5, 1.0, 1.5, 0.0};
    static const double pitch_bias[4] = {1.0 / 8, 1.0 / 4, -1.0 / 8, -1.0 / 4};
    double target_x, target_y, target_z, dx, dy, dz, horizontal, distance;
    double desired_yaw, desired_pitch, turn, speed, ground, clearance, terrain_pitch;
    if (!fighter->enabled || dt <= 0) return 0;
    dx = delta(fighter->x - player->x);
    dz = delta(fighter->z - player->z);
    if (fabs(floor(player->x + dx) - floor(player->x)) > 5
        || fabs(floor(player->z + dz) - floor(player->z)) > 5) return 0;
    if (fighter->state == TV_FIGHTER_TAKEOFF) {
        fighter->y += .25 * dt;
        fighter->yaw += pi / 8 * dt;
        if (fighter->y > tv_terrain_height(terrain, fighter->x, fighter->z) + 255.0 / 64)
            fighter->state = TV_FIGHTER_ATTACK;
        return 0;
    }
    target_x = player->x + 0.5 * sin(player->yaw) * cos(player->pitch);
    target_y = player->y + 0.5 * sin(player->pitch);
    target_z = player->z + 0.5 * cos(player->yaw) * cos(player->pitch);
    dx = delta(target_x - fighter->x);
    dy = target_y - fighter->y;
    dz = delta(target_z - fighter->z);
    horizontal = hypot(dx, dz);
    if (horizontal >= 5.0) return 0;
    distance = hypot(horizontal, dy);
    if (fighter->state == TV_FIGHTER_ATTACK
        && distance < definition->attack_retreat[1] / 16.0)
        fighter->state = TV_FIGHTER_BREAK_OFF;
    else if (fighter->state == TV_FIGHTER_BREAK_OFF
             && distance > definition->attack_retreat[0] / 16.0)
        fighter->state = TV_FIGHTER_ATTACK;
    desired_yaw = atan2(dx, dz);
    desired_pitch = atan2(dy, horizontal);
    if (fighter->state == TV_FIGHTER_BREAK_OFF) {
        desired_yaw += heading[object_index % 4] * pi;
        desired_pitch += pitch_bias[object_index % 4] * pi;
    }
    clearance = fmax(fighter->clearance, fmax(.1, definition->radius / tile) + .1);
    speed = definition->motion_weapon.speed / tile;
    ground = fighter_ground(terrain, fighter->x, fighter->z, clearance - .1) + clearance;
    terrain_pitch = atan2(ground - fighter->y, fmax(.1, speed));
    for (int sample = 1; sample <= 16 && speed > 0; ++sample) {
        double ahead = speed * 2 * sample / 16;
        double a = fighter_ground(terrain, fighter->x + sin(fighter->yaw) * ahead,
                                   fighter->z + cos(fighter->yaw) * ahead, clearance - .1);
        double b = fighter_ground(terrain, fighter->x + sin(desired_yaw) * ahead,
                                   fighter->z + cos(desired_yaw) * ahead, clearance - .1);
        terrain_pitch = fmax(terrain_pitch, atan2(fmax(a, b) + clearance - fighter->y, ahead));
    }
    desired_pitch = fmax(desired_pitch, terrain_pitch);
    turn = definition->motion_weapon.turn / 65536.0 * dt;
    if (turn < 0) turn = 0;
    if (turn > 1) turn = 1;
    fighter->yaw += remainder(desired_yaw - fighter->yaw, 2 * pi) * turn;
    fighter->pitch += (desired_pitch - fighter->pitch) * turn;
    if (fighter->y + sin(fighter->pitch) * speed * dt < ground)
        fighter->pitch = fmax(.35, terrain_pitch);
    fighter->x = wrap(fighter->x + sin(fighter->yaw) * cos(fighter->pitch) * speed * dt);
    fighter->z = wrap(fighter->z + cos(fighter->yaw) * cos(fighter->pitch) * speed * dt);
    fighter->y += sin(fighter->pitch) * speed * dt;
    ground = fighter_ground(terrain, fighter->x, fighter->z, clearance - .1) + clearance;
    if (fighter->y < ground) {
        fighter->y = ground;
        fighter->pitch = fmax(.35, fighter->pitch);
    }
    if (fighter->state == TV_FIGHTER_ATTACK && definition->motion_weapon.fire_interval > 0) {
        double interval = definition->motion_weapon.fire_interval / 65536.0;
        fighter->fire_clock += dt;
        if (fighter->fire_clock > interval) {
            fighter->fire_clock -= interval;
            return horizontal < 2.5;
        }
    }
    return 0;
}

void tv_fighter_shot_init(TvFighterShot *shot, const TvFighter *fighter,
                          const TvObjectDefinition *definition)
{
    double speed = definition->second_weapon[3] / tile;
    *shot = (TvFighterShot){
        fighter->x, fighter->y, fighter->z,
        sin(fighter->yaw) * cos(fighter->pitch) * speed,
        sin(fighter->pitch) * speed,
        cos(fighter->yaw) * cos(fighter->pitch) * speed,
        0, definition->motion_weapon.shot_type, definition->motion_weapon.shot_damage, 1, 0, 0
    };
}

void tv_player_health_step(TvPlayerHealth *health, double dt)
{
    if (dt > 0) {
        health->grace = fmax(0, health->grace - dt);
        if (health->shields > 0) {
            health->invisibility_time = fmax(0, health->invisibility_time - dt);
            health->invincibility_time = fmax(0, health->invincibility_time - dt);
        }
    }
}

int tv_player_health_protected(const TvPlayerHealth *health)
{
    return health->invulnerable || health->invisibility_time > 0 || health->invincibility_time > 0;
}

int32_t tv_player_damage_amount(const TvPlayerHealth *health, int32_t damage)
{
    if (damage <= 0) return 0;
    return health->difficulty == TV_DIFFICULTY_EASY ? damage / 2 + 1 : damage;
}

int tv_fighter_shot_step_collide(TvFighterShot *shot, const TvTerrain *terrain,
                                const TvFlightCamera *player, TvPlayerHealth *health, double dt,
                                TvFlightCollision collision, void *context)
{
    int i;
    double step;
    if (!shot->active || dt <= 0) return 0;
    step = fmin(dt, 2.0 - shot->age) / 8.0;
    for (i = 0; i < 8; ++i) {
        double before = 0;
        if (collision) {
            TvFlightCamera start = {.x = shot->x, .y = shot->y, .z = shot->z};
            TvFlightCamera end = {.x = shot->x + shot->vx * step,
                .y = shot->y + shot->vy * step, .z = shot->z + shot->vz * step};
            if (collision(context, &start, &end, shot->damage)) {
                shot->active = 0;
                return 0;
            }
        }
        if (player && !shot->proximity_played)
            before = hypot(hypot(delta(shot->x - player->x), delta(shot->z - player->z)),
                           shot->y - player->y);
        shot->x += shot->vx * step;
        shot->y += shot->vy * step;
        shot->z += shot->vz * step;
        if (terrain) { shot->x = wrap(shot->x); shot->z = wrap(shot->z); }
        if (terrain && shot->y < tv_terrain_height(terrain, shot->x, shot->z)) {
            shot->active = 0;
            return 0;
        }
        if (player && !shot->proximity_played) {
            double after = hypot(hypot(delta(shot->x - player->x), delta(shot->z - player->z)),
                                 shot->y - player->y);
            if (after < 1.0 && after < before) {
                shot->proximity_played = 1;
                shot->proximity_pending = 1;
            }
        }
        if (player && health && health->shields > 0 && health->grace <= 0
            && fabs(delta(shot->x - player->x)) < 1.0 / 16.0
            && fabs(shot->y - player->y) < 1.0 / 16.0
            && fabs(delta(shot->z - player->z)) < 1.0 / 16.0) {
            int32_t damage = tv_player_damage_amount(health, shot->damage);
            if (!tv_player_health_protected(health))
                health->shields = damage >= health->shields ? 0 : health->shields - damage;
            health->grace = 1.0;
            shot->active = 0;
            return 1;
        }
    }
    shot->age += dt;
    if (shot->age >= 2.0) shot->active = 0;
    return 0;
}

int tv_fighter_shot_step_player(TvFighterShot *shot, const TvTerrain *terrain,
                                const TvFlightCamera *player, TvPlayerHealth *health, double dt)
{
    return tv_fighter_shot_step_collide(shot, terrain, player, health, dt, NULL, NULL);
}

void tv_fighter_shot_step(TvFighterShot *shot, const TvTerrain *terrain, double dt)
{
    (void)tv_fighter_shot_step_player(shot, terrain, NULL, NULL, dt);
}
