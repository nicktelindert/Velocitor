#ifndef TV_WEAPON_H
#define TV_WEAPON_H

#include "fighter.h"
#include "tank.h"
#include "model.h"

enum { TV_PLAYER_SHOT_LIMIT = 128 };

typedef struct {
    double x, y, z, vx, vy, vz, age;
    int active;
    double yaw, pitch, roll;
    int ion;
} TvPlayerShot;

typedef enum {
    TV_IMPACT_HIT,
    TV_IMPACT_AIR,
    TV_IMPACT_GROUND,
    TV_IMPACT_BILLOW
} TvImpactType;

typedef struct {
    double x, y, z, size;
    int destroyed;
    TvImpactType type;
    size_t object_index;
    int destroyed_wreck;
} TvWeaponImpact;

typedef struct {
    TvPlayerShot shots[TV_PLAYER_SHOT_LIMIT];
    double fire_clock;
    int next_muzzle;
    int ion_ammo, selected_ion, ion_spread;
    TvWeaponImpact impacts[TV_PLAYER_SHOT_LIMIT];
    size_t impact_count;
} TvPlayerWeapon;

typedef struct {
    double x, y, z, half_x, half_y, half_z;
    double center_x, center_y, center_z, yaw, pitch;
} TvWeaponTarget;

void tv_weapon_target_bounds(TvWeaponTarget *target, const TvModel *model, int logic);
int tv_weapon_fire(TvPlayerWeapon *weapon, const TvFlightCamera *player,
                   double speed, int firing, int alive, double dt);
void tv_weapon_clear_projectiles(TvPlayerWeapon *weapon);
TvImpactType tv_weapon_impact_type(int logic);
int tv_weapon_step(TvPlayerWeapon *weapon, TvObjects *objects, TvFighter *fighters,
                   TvTank *tanks, const TvWeaponTarget *targets,
                   const TvTerrain *terrain, double dt);
int tv_weapon_step_collide(TvPlayerWeapon *weapon, TvObjects *objects, TvFighter *fighters,
                           TvTank *tanks, const TvWeaponTarget *targets,
                           const TvTerrain *terrain, double dt,
                           TvFlightCollision collision, void *context);

#endif
