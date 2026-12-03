#ifndef TV_FIGHTER_H
#define TV_FIGHTER_H

#include "flight.h"
#include "objects.h"

typedef enum {
    TV_FIGHTER_ATTACK,
    TV_FIGHTER_BREAK_OFF
} TvFighterState;

typedef struct {
    int enabled;
    double x, y, z, yaw, pitch;
    TvFighterState state;
    double fire_clock;
} TvFighter;

typedef struct {
    double x, y, z, vx, vy, vz, age;
    int32_t type, damage;
    int active;
    int proximity_played, proximity_pending;
} TvFighterShot;

typedef struct {
    int32_t shields;
    double grace;
    int invulnerable;
    double invisibility_time, invincibility_time;
} TvPlayerHealth;

void tv_fighter_init(TvFighter *fighter, const TvObject *object,
                     const TvObjectDefinition *definition, const TvTerrain *terrain);
int tv_fighter_step(TvFighter *fighter, const TvObjectDefinition *definition,
                    size_t object_index, const TvTerrain *terrain,
                    const TvFlightCamera *player, double dt);
void tv_fighter_init_tunnel(TvFighter *fighter, const TvObject *object,
                            const TvObjectDefinition *definition);
int tv_fighter_step_tunnel(TvFighter *fighter, const TvObjectDefinition *definition,
                           const TvFlightCamera *player, double dt);
void tv_fighter_shot_init(TvFighterShot *shot, const TvFighter *fighter,
                          const TvObjectDefinition *definition);
void tv_fighter_shot_step(TvFighterShot *shot, const TvTerrain *terrain, double dt);
void tv_player_health_step(TvPlayerHealth *health, double dt);
int tv_player_health_protected(const TvPlayerHealth *health);
int tv_fighter_shot_step_player(TvFighterShot *shot, const TvTerrain *terrain,
                                const TvFlightCamera *player, TvPlayerHealth *health, double dt);
int tv_fighter_shot_step_collide(TvFighterShot *shot, const TvTerrain *terrain,
                                 const TvFlightCamera *player, TvPlayerHealth *health, double dt,
                                 TvFlightCollision collision, void *context);

#endif
