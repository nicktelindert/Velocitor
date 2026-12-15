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
    /* Ground-seated units (logic 19 walkers and logic 25 missile pads) keep
       their terrain seat and must not be lifted off the surface. */
    if (fighter->enabled && !fighter->grounded && fighter->state != TV_FIGHTER_TAKEOFF)
        fighter->y = fmax(fighter->y, fighter_ground(terrain, fighter->x, fighter->z,
                                                   fighter->clearance - .1) + fighter->clearance);
}

/* The movers of the original AI switch (FUN_00028610): the aircraft (7, 8,
   17, 28, 29, 32, 38, 39), the straight chasers (2, 4), the tumbling
   asteroids (18), the ground walkers (19, C-Nome family), and the launching
   missiles (25). */
static int fighter_moves(int32_t logic)
{
    return logic == 2 || logic == 4 || logic == 7 || logic == 8 || logic == 17
        || logic == 18 || logic == 19 || logic == 25
        || logic == 28 || logic == 29 || logic == 32 || logic == 38 || logic == 39;
}

void tv_fighter_init(TvFighter *fighter, const TvObject *object,
                     const TvObjectDefinition *definition, const TvTerrain *terrain)
{
    double ground_x = tv_world_to_map(object->x);
    double ground_z = tv_world_to_map(object->z);
    int grounded;
    *fighter = (TvFighter){0};
    if (object->strength <= 0 || !fighter_moves(definition->logic)) return;
    fighter->enabled = 1;
    fighter->walker = definition->logic == 19;
    fighter->grounded = fighter->walker || definition->logic == 25;
    grounded = fighter->grounded || definition->logic == 18;
    fighter->x = tv_world_offset_to_map(object->x, definition->offset_x);
    fighter->z = tv_world_offset_to_map(object->z, definition->offset_z);
    /* The original seats the flying defs half a model radius above the
       ground; walkers and anchored/pad logics sit at their placement height. */
    fighter->y = tv_terrain_height(terrain, ground_x, ground_z)
               + (definition->offset_y
                  + (grounded ? 0.0 : definition->radius / 2.0)) / tile;
    fighter->home_x = fighter->x;
    fighter->home_y = fighter->y;
    fighter->home_z = fighter->z;
    fighter->yaw = object->yaw * (2.0 * pi / 65536.0);
    fighter->pitch = -object->pitch * (2.0 * pi / 65536.0);
    fighter->state = (definition->logic == 28 || definition->logic == 17
                      || definition->logic == 32)
        ? TV_FIGHTER_TAKEOFF : TV_FIGHTER_ATTACK;
    tv_fighter_set_radius(fighter, terrain, definition->radius / tile);
}

static void snap_tunnel_center(TvFighter *fighter, const TvTunnel *tunnel)
{
    double cx, cy, dx, dy;
    if (!tv_tunnel_center_at(tunnel, fighter->z, &cx, &cy, &dx, &dy)) return;
    fighter->x = cx;
    fighter->y = cy;
    fighter->yaw = atan2(dx, -1.0);
    fighter->pitch = atan2(dy, hypot(dx, 1.0));
    fighter->roll = 0;
}

void tv_fighter_init_tunnel(TvFighter *fighter, const TvObject *object,
                            const TvObjectDefinition *definition, const TvTunnel *tunnel)
{
    *fighter = (TvFighter){0};
    if ((definition->logic != 16 && definition->logic != 7) || object->strength <= 0) return;
    fighter->enabled = 1;
    fighter->x = (object->x + (double)definition->offset_x) / tile;
    fighter->y = (object->y + (double)definition->offset_y) / tile;
    fighter->z = (object->z + (double)definition->offset_z) / tile;
    fighter->yaw = object->yaw * (2 * pi / 65536.0);
    fighter->pitch = -object->pitch * (2 * pi / 65536.0);
    /* GAME.EXE 0x26e60 snaps tunnel flyers onto the tunnel segment centerline;
       some .DEF files (e.g. MINE-T1, LAVA-T5, ASTRO-T1) place raw coords outside
       the tunnel walls until centerline tracking engages. */
    if (tunnel && tunnel->count) snap_tunnel_center(fighter, tunnel);
}

int tv_fighter_step_tunnel(TvFighter *fighter, const TvObjectDefinition *definition,
                           const TvTunnel *tunnel, const TvFlightCamera *player, double dt)
{
    double dx, dy, dz, horizontal, speed;
    if (!fighter->enabled || dt <= 0) return 0;
    dx = player->x - fighter->x; dy = player->y - fighter->y; dz = player->z - fighter->z;
    horizontal = hypot(dx, dz);
    if (hypot(horizontal, dy) > 5) return 0;
    speed = definition->motion_weapon.speed / tile;
    if (tunnel && tunnel->count) {
        /* GAME.EXE 0x26e60 / 0x34ee0: fly backward along the tunnel centerline
           and deactivate once past segment 0. */
        fighter->z -= speed * dt;
        if (fighter->z <= 0) {
            fighter->enabled = 0;
            return 0;
        }
        snap_tunnel_center(fighter, tunnel);
        horizontal = hypot(player->x - fighter->x, player->z - fighter->z);
    } else {
        double desired_yaw = atan2(dx, dz);
        double desired_pitch = atan2(dy, horizontal);
        double turn = fmin(1.0, fmax(0.0, definition->motion_weapon.turn / 65536.0 * dt));
        fighter->yaw += remainder(desired_yaw - fighter->yaw, 2 * pi) * turn;
        fighter->pitch += (desired_pitch - fighter->pitch) * turn;
        fighter->x += sin(fighter->yaw) * cos(fighter->pitch) * speed * dt;
        fighter->y += sin(fighter->pitch) * speed * dt;
        fighter->z += cos(fighter->yaw) * cos(fighter->pitch) * speed * dt;
    }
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

/* The per-slot bias of the original (9.a): the low two bits of the placement
   row add to both the turn factor and the speed. */
static double slot_bias(size_t slot)
{
    return (double)(slot & 3) * 16384.0;
}

/* A deterministic stand-in for the original's rand(): the crawler only
   needs a uniform 1/16 chance once a game second (FUN_00027250). */
static unsigned int crawler_dice(void)
{
    static unsigned int state = 0x1e317d5u;
    state = state * 1103515245u + 12345u;
    return (state >> 16) & 0x7fffu;
}

/* The C-Nome family (logic 19, FUN_00027250): run at the player along the
   ground, scatter at double speed inside a quarter tile, and never fire.
   Beyond the five-tile window nothing moves. */
static int crawler_step(TvFighter *fighter, const TvObjectDefinition *definition,
                        size_t slot, const TvTerrain *terrain,
                        const TvFlightCamera *player, double dt)
{
    /* The scatter headings of the original, by slot: 90, 180, 270 and 45
       degrees (SCATTER_HEADINGS). */
    static const double scatter[4] = {0.25, 0.5, 0.75, 0.125};
    double lead_x = player->x + 0.5 * sin(player->yaw) * cos(player->pitch);
    double lead_z = player->z + 0.5 * cos(player->yaw) * cos(player->pitch);
    double dx = delta(lead_x - fighter->x), dz = delta(lead_z - fighter->z);
    double distance, turn, speed, yaw;
    if (hypot(dx, dz) >= 5.0) return 0;
    distance = hypot(hypot(delta(player->x - fighter->x), delta(player->z - fighter->z)),
                     player->y - fighter->y);
    if (distance > 2.0) fighter->state = TV_FIGHTER_ATTACK;
    if (distance < 0.25) fighter->state = TV_FIGHTER_BREAK_OFF;
    fighter->fire_clock += dt / TV_GAME_SECOND;
    if (fighter->fire_clock >= 1.0) {
        fighter->fire_clock -= floor(fighter->fire_clock);
        if (crawler_dice() < 0x800)
            fighter->state = fighter->state == TV_FIGHTER_ATTACK
                ? TV_FIGHTER_BREAK_OFF : TV_FIGHTER_ATTACK;
    }
    yaw = fighter->state == TV_FIGHTER_BREAK_OFF
        ? scatter[slot & 3] * 2 * pi : atan2(dx, dz);
    turn = (definition->motion_weapon.turn + slot_bias(slot)) / 65536.0 * dt;
    if (turn < 0) turn = 0;
    if (turn > 1) turn = 1;
    fighter->yaw += remainder(yaw - fighter->yaw, 2 * pi) * turn;
    speed = (definition->motion_weapon.speed + slot_bias(slot))
        * (fighter->state == TV_FIGHTER_BREAK_OFF ? 2.0 : 1.0) / tile;
    fighter->x = wrap(fighter->x + sin(fighter->yaw) * speed * dt);
    fighter->z = wrap(fighter->z + cos(fighter->yaw) * speed * dt);
    /* The walker glues itself to the surface every frame and stays upright. */
    fighter->y = tv_terrain_height(terrain, fighter->x, fighter->z)
               + definition->offset_y / tile;
    fighter->pitch = 0;
    return 0;
}

/* The straight chasers (logic 2 and 4, FUN_00025110/FUN_000252d0): fly
   right at the player inside the window and fire along the body inside
   1.25 tiles. */
static int chaser_step(TvFighter *fighter, const TvObjectDefinition *definition,
                       size_t slot, const TvTerrain *terrain,
                       const TvFlightCamera *player, double dt)
{
    double dx = delta(player->x - fighter->x), dy = player->y - fighter->y,
           dz = delta(player->z - fighter->z);
    double horizontal = hypot(dx, dz), turn, speed, ground;
    if (horizontal >= 5.0) return 0;
    turn = (definition->motion_weapon.turn + slot_bias(slot)) / 65536.0 * dt;
    if (turn < 0) turn = 0;
    if (turn > 1) turn = 1;
    fighter->yaw += remainder(atan2(dx, dz) - fighter->yaw, 2 * pi) * turn;
    fighter->pitch += (atan2(dy, horizontal) - fighter->pitch) * turn;
    speed = (definition->motion_weapon.speed + slot_bias(slot)) / tile;
    fighter->x = wrap(fighter->x + sin(fighter->yaw) * cos(fighter->pitch) * speed * dt);
    fighter->y += sin(fighter->pitch) * speed * dt;
    fighter->z = wrap(fighter->z + cos(fighter->yaw) * cos(fighter->pitch) * speed * dt);
    /* The mover keeps a model radius above the ground (FUN_00024c30). */
    ground = fighter_ground(terrain, fighter->x, fighter->z, fighter->clearance - .1)
        + fighter->clearance;
    if (fighter->y < ground) {
        fighter->y = ground;
        fighter->pitch = fmax(.35, fighter->pitch);
    }
    if (definition->motion_weapon.fire_interval > 0) {
        double interval = definition->motion_weapon.fire_interval / 65536.0;
        fighter->fire_clock += dt;
        if (fighter->fire_clock > interval) {
            fighter->fire_clock -= interval;
            return horizontal < 1.25;
        }
    }
    return 0;
}

/* Logic 17 (EMC Transport, GAME.EXE 0x27070): rises to cruise altitude, then
   cruises smoothly forward while avoiding terrain and firing defensive shots. */
static int transport_step(TvFighter *fighter, const TvObjectDefinition *definition,
                          const TvTerrain *terrain, const TvFlightCamera *player, double dt)
{
    double dx = delta(fighter->x - player->x), dz = delta(fighter->z - player->z);
    double speed, clearance, ground, terrain_pitch, desired_pitch = 0;
    if (fabs(floor(player->x + dx) - floor(player->x)) > 5
        || fabs(floor(player->z + dz) - floor(player->z)) > 5) return 0;
    clearance = fmax(fighter->clearance, fmax(.1, definition->radius / tile) + .1);
    if (fighter->state == TV_FIGHTER_TAKEOFF) {
        fighter->y += .25 * dt;
        fighter->yaw += pi / 8 * dt;
        if (fighter->y > tv_terrain_height(terrain, fighter->x, fighter->z) + 1.5)
            fighter->state = TV_FIGHTER_ATTACK;
        return 0;
    }
    speed = definition->motion_weapon.speed / tile;
    ground = fighter_ground(terrain, fighter->x, fighter->z, clearance - .1) + clearance;
    terrain_pitch = atan2(ground - fighter->y, fmax(.1, speed));
    for (int sample = 1; sample <= 16 && speed > 0; ++sample) {
        double ahead = speed * 2 * sample / 16;
        double h = fighter_ground(terrain, fighter->x + sin(fighter->yaw) * ahead,
                                  fighter->z + cos(fighter->yaw) * ahead, clearance - .1);
        terrain_pitch = fmax(terrain_pitch, atan2(h + clearance - fighter->y, ahead));
    }
    desired_pitch = fmax(desired_pitch, terrain_pitch);
    fighter->yaw += (definition->motion_weapon.turn / 65536.0) * 0.25 * dt;
    fighter->pitch += (desired_pitch - fighter->pitch) * fmin(1.0, dt * 2.0);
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
    if (definition->motion_weapon.fire_interval > 0) {
        double interval = definition->motion_weapon.fire_interval / 65536.0;
        fighter->fire_clock += dt;
        if (fighter->fire_clock > interval) {
            fighter->fire_clock -= interval;
            return hypot(dx, dz) < 2.5;
        }
    }
    return 0;
}

/* Logic 18 (falling/tumbling asteroids, GAME.EXE 0x270e0): spawns above the
   terrain with random X/Z scatter, tumbles on all three axes while falling,
   and resets back to the sky upon ground impact. */
static int asteroid_step(TvFighter *fighter, const TvObjectDefinition *definition,
                         const TvTerrain *terrain, double dt)
{
    double ground = tv_terrain_height(terrain, fighter->x, fighter->z)
        + definition->offset_y / tile;
    if (fighter->substate == 0) {
        double ox = ((double)crawler_dice() - 16384.0) / 4096.0;
        double oz = ((double)crawler_dice() - 16384.0) / 4096.0;
        fighter->x = wrap(fighter->home_x + ox);
        fighter->z = wrap(fighter->home_z + oz);
        ground = tv_terrain_height(terrain, fighter->x, fighter->z)
            + definition->offset_y / tile;
        fighter->y = ground + 4.0;
        fighter->substate = 0x1f4;
    }
    fighter->y -= 4.0 * dt;
    fighter->pitch = remainder(fighter->pitch + 2.0 * pi * dt, 2.0 * pi);
    fighter->yaw = remainder(fighter->yaw + 0.5 * pi * dt, 2.0 * pi);
    fighter->roll = remainder(fighter->roll + 0.5 * pi * dt, 2.0 * pi);
    if (fighter->y <= ground) fighter->substate = 0;
    return 0;
}

/* Logic 25 (launching missiles, GAME.EXE 0x278a0): sits on its pad,
   periodically ignites, climbs rapidly skyward, then resets to the pad. */
static int missile_prop_step(TvFighter *fighter, const TvTerrain *terrain,
                             const TvFlightCamera *player, double dt)
{
    double dx = delta(fighter->x - player->x), dz = delta(fighter->z - player->z);
    if (fabs(dx) > 6.0 || fabs(dz) > 6.0) return 0;
    if (fighter->substate == 0) {
        fighter->aux_timer += dt;
        if (fighter->aux_timer >= 0.5) {
            fighter->aux_timer = 0;
            if (crawler_dice() < 0x1000) fighter->substate = 0x2bc;
        }
    } else if (fighter->substate == 0x2bc) {
        double ground = tv_terrain_height(terrain, fighter->home_x, fighter->home_z);
        fighter->y += 2.5 * dt;
        if (fighter->y > ground + 6.0) {
            fighter->x = fighter->home_x;
            fighter->y = fighter->home_y;
            fighter->z = fighter->home_z;
            fighter->substate = 0;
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
    if (!fighter->enabled || dt <= 0) return 0;
    if (fighter->walker) return crawler_step(fighter, definition, object_index, terrain, player, dt);
    if (definition->logic == 2 || definition->logic == 4)
        return chaser_step(fighter, definition, object_index, terrain, player, dt);
    if (definition->logic == 17)
        return transport_step(fighter, definition, terrain, player, dt);
    if (definition->logic == 18)
        return asteroid_step(fighter, definition, terrain, dt);
    if (definition->logic == 25)
        return missile_prop_step(fighter, terrain, player, dt);
    double target_x, target_y, target_z, dx, dy, dz, horizontal, distance;
    double desired_yaw, desired_pitch, turn, speed, ground, clearance, terrain_pitch;
    double yaw_step, target_roll;
    dx = delta(fighter->x - player->x);
    dz = delta(fighter->z - player->z);
    if (fabs(floor(player->x + dx) - floor(player->x)) > 5
        || fabs(floor(player->z + dz) - floor(player->z)) > 5) return 0;
    if (fighter->state == TV_FIGHTER_TAKEOFF) {
        double lift = definition->logic == 32 ? 1.0 : 255.0 / 64;
        fighter->y += .25 * dt;
        fighter->yaw += pi / 8 * dt;
        if (fighter->y > tv_terrain_height(terrain, fighter->x, fighter->z) + lift)
            fighter->state = TV_FIGHTER_ATTACK;
        return 0;
    }
    /* Logic 32 (hover/patrol helicopter, GAME.EXE 0x27df0): alternates every
       ~16 seconds between hovering/firing like a turret (substate 0x384) and
       flying like a fighter. */
    if (definition->logic == 32) {
        fighter->aux_timer += dt;
        if (fighter->aux_timer >= 16.0) {
            fighter->aux_timer -= 16.0;
            fighter->substate = fighter->substate == 0x384 ? 0 : 0x384;
        }
        if (fighter->substate == 0x384) {
            double hdx = delta(player->x - fighter->x), hdy = player->y - fighter->y,
                   hdz = delta(player->z - fighter->z);
            double hdist = hypot(hdx, hdz);
            double hturn = fmin(1.0, fmax(0.0, (definition->motion_weapon.turn
                                                + slot_bias(object_index)) / 65536.0 * dt));
            fighter->yaw += remainder(atan2(hdx, hdz) - fighter->yaw, 2 * pi) * hturn;
            fighter->pitch += (atan2(hdy, hdist) - fighter->pitch) * hturn;
            fighter->roll *= exp(-4.0 * dt);
            if (definition->motion_weapon.fire_interval > 0) {
                double interval = definition->motion_weapon.fire_interval / 65536.0;
                fighter->fire_clock += dt;
                if (fighter->fire_clock > interval) {
                    fighter->fire_clock -= interval;
                    return hdist < 2.5;
                }
            }
            return 0;
        }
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
    speed = (definition->motion_weapon.speed + slot_bias(object_index)) / tile;
    if (fighter->state == TV_FIGHTER_ATTACK
        && distance < definition->attack_retreat[1] / 16.0) {
        fighter->state = TV_FIGHTER_BREAK_OFF;
        /* Match GAME.EXE 0x2599d: ~25% barrel roll on break-off when moving. */
        if (speed > 0 && !fighter->maneuver && crawler_dice() >= 0x6000) {
            fighter->maneuver = 1;
            fighter->maneuver_angle = 0;
        }
    } else if (fighter->state == TV_FIGHTER_BREAK_OFF
               && distance > definition->attack_retreat[0] / 16.0) {
        fighter->state = TV_FIGHTER_ATTACK;
    }
    desired_yaw = atan2(dx, dz);
    desired_pitch = atan2(dy, horizontal);
    if (fighter->state == TV_FIGHTER_BREAK_OFF) {
        desired_yaw += heading[object_index % 4] * pi;
        desired_pitch += pitch_bias[object_index % 4] * pi;
    }
    clearance = fmax(fighter->clearance, fmax(.1, definition->radius / tile) + .1);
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
    turn = (definition->motion_weapon.turn + slot_bias(object_index)) / 65536.0 * dt;
    if (turn < 0) turn = 0;
    if (turn > 1) turn = 1;
    yaw_step = remainder(desired_yaw - fighter->yaw, 2 * pi) * turn;
    fighter->yaw += yaw_step;
    fighter->pitch += (desired_pitch - fighter->pitch) * turn;
    if (fighter->maneuver == 1) {
        fighter->maneuver_angle += 2.0 * pi * dt;
        if (fighter->maneuver_angle >= 2.0 * pi) {
            fighter->maneuver = 0;
            fighter->maneuver_angle = 0;
            fighter->roll = 0;
        } else {
            fighter->roll = fighter->maneuver_angle;
        }
    } else {
        target_roll = fmax(-0.85, fmin(0.85, -yaw_step / fmax(dt, 1e-3) * 0.45));
        fighter->roll += (target_roll - fighter->roll) * (1.0 - exp(-6.0 * dt));
    }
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
        health->shake_time = fmax(0, health->shake_time - dt);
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
            health->shake_time = TV_PLAYER_HIT_SHAKE;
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
