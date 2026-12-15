#ifndef TV_FIGHTER_H
#define TV_FIGHTER_H

#include "flight.h"
#include "objects.h"
#include "tunnel.h"

typedef enum {
    TV_FIGHTER_ATTACK,
    TV_FIGHTER_BREAK_OFF,
    TV_FIGHTER_TAKEOFF
} TvFighterState;

typedef struct {
    int enabled;
    double x, y, z, yaw, pitch;
    TvFighterState state;
    double fire_clock;
    double clearance;
    /* The ground robots (logic 19) walk the surface instead of flying. */
    int walker;
    /* Ground-seated units (logic 19 walkers and logic 25 missile pads) keep
       their terrain height and must not be lifted by tv_fighter_set_radius. */
    int grounded;
    double roll;
    int maneuver;
    double maneuver_angle;
    double aux_timer;
    int substate;
    double home_x, home_y, home_z;
} TvFighter;

typedef struct {
    double x, y, z, vx, vy, vz, age;
    int32_t type, damage;
    int active;
    int proximity_played, proximity_pending;
} TvFighterShot;

typedef enum {
    TV_DIFFICULTY_NORMAL, TV_DIFFICULTY_EASY, TV_DIFFICULTY_HARD, TV_DIFFICULTY_TERMINAL
} TvDifficulty;

/* The original game jolts the view for this long after a hit (the hit
   shake of bug list 2), in game seconds. */
#define TV_PLAYER_HIT_SHAKE (0.5 * TV_GAME_SECOND)

typedef struct {
    int32_t shields;
    double grace;
    int invulnerable;
    double invisibility_time, invincibility_time;
    TvDifficulty difficulty;
    /* The hit shake (bug list 2): the original game jolts the view for a
       beat after the ship takes damage. It counts down in game seconds. */
    double shake_time;
} TvPlayerHealth;

void tv_fighter_init(TvFighter *fighter, const TvObject *object,
                     const TvObjectDefinition *definition, const TvTerrain *terrain);
void tv_fighter_set_radius(TvFighter *fighter, const TvTerrain *terrain, double radius);
int tv_fighter_step(TvFighter *fighter, const TvObjectDefinition *definition,
                    size_t object_index, const TvTerrain *terrain,
                    const TvFlightCamera *player, double dt);
void tv_fighter_init_tunnel(TvFighter *fighter, const TvObject *object,
                            const TvObjectDefinition *definition, const TvTunnel *tunnel);
int tv_fighter_step_tunnel(TvFighter *fighter, const TvObjectDefinition *definition,
                           const TvTunnel *tunnel, const TvFlightCamera *player, double dt);
void tv_fighter_shot_init(TvFighterShot *shot, const TvFighter *fighter,
                          const TvObjectDefinition *definition);
void tv_fighter_shot_step(TvFighterShot *shot, const TvTerrain *terrain, double dt);
void tv_player_health_step(TvPlayerHealth *health, double dt);
int tv_player_health_protected(const TvPlayerHealth *health);
int32_t tv_player_damage_amount(const TvPlayerHealth *health, int32_t damage);
int tv_fighter_shot_step_player(TvFighterShot *shot, const TvTerrain *terrain,
                                const TvFlightCamera *player, TvPlayerHealth *health, double dt);
int tv_fighter_shot_step_collide(TvFighterShot *shot, const TvTerrain *terrain,
                                 const TvFlightCamera *player, TvPlayerHealth *health, double dt,
                                 TvFlightCollision collision, void *context);

#endif
