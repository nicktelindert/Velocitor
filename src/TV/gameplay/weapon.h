#ifndef TV_WEAPON_H
#define TV_WEAPON_H

#include "fighter.h"
#include "tank.h"
#include "model.h"

enum { TV_PLAYER_SHOT_LIMIT = 128 };

typedef enum {
    TV_GUN_PAC, TV_GUN_ION, TV_GUN_RTL, TV_GUN_MAM, TV_GUN_SAD, TV_GUN_SWT, TV_GUN_DAM
} TvGun;

typedef struct {
    double x, y, z, vx, vy, vz, age;
    int active;
    double yaw, pitch, roll;
    int ion;
    TvGun gun;
    int32_t target;
    int target_acquired;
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
    int ion_ammo, ion_spread;
    TvGun selected;
    int pac_mode, pac_ammo, rtl_mode, rtl_ammo;
    int mam_ammo, sad_ammo, swt_ammo, dam_ammo;
    int bomb_pending;
    TvWeaponImpact impacts[TV_PLAYER_SHOT_LIMIT];
    size_t impact_count;
} TvPlayerWeapon;

typedef struct {
    double x, y, z, half_x, half_y, half_z;
    double center_x, center_y, center_z, yaw, pitch;
    double body_half_x, body_half_y, body_half_z;
    const TvModel *body_model;
    int invulnerable;
} TvWeaponTarget;

typedef struct {
    double fraction, depth, normal[3];
} TvTargetContact;

void tv_weapon_target_bounds(TvWeaponTarget *target, const TvModel *model, int logic);
int tv_weapon_target_contact(const TvWeaponTarget *target, const TvFlightCamera *from,
                              const TvFlightCamera *to, int wrapped, double margin,
                              TvTargetContact *contact);
int tv_weapon_fire(TvPlayerWeapon *weapon, const TvFlightCamera *player,
                   double speed, int firing, int alive, double dt);
int tv_weapon_ammo(const TvPlayerWeapon *weapon, TvGun gun);
void tv_weapon_select(TvPlayerWeapon *weapon, TvGun gun);
size_t tv_weapon_bomb(TvPlayerWeapon *weapon, TvPlayerHealth *health, TvObjects *objects, TvFighter *fighters,
                      TvTank *tanks, const TvWeaponTarget *targets, const TvTerrain *terrain,
                      const TvFlightCamera *player, size_t start);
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
