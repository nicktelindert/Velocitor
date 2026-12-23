#ifndef TV_EFFECTS_H
#define TV_EFFECTS_H

#include "weapon.h"

typedef struct TvEffects TvEffects;

/* The explosion frames live in the startup archive, the cloud layer texture
   in the mission archive. */
TvEffects *tv_effects_load(const char *startup, const char *archive,
                           SDL_Renderer *renderer, const TvTerrain *terrain);
void tv_effects_add(TvEffects *effects, const TvWeaponImpact *impact);
void tv_effects_step(TvEffects *effects, double dt);
void tv_effects_clear(TvEffects *effects);
void tv_effects_projectiles(TvEffects *effects, const TvPlayerWeapon *weapon,
                            const TvFighterShot *shots, size_t count, const TvTerrain *terrain);
/* Emits terrain-driven weather & low-altitude downwash particles (e.g. blowing
   snow plumes when skimming over Arctic snow and gentle snowfall flurries). */
void tv_effects_terrain_particles(TvEffects *effects, const TvTerrain *terrain,
                                  double x, double y, double z,
                                  double yaw, double speed, double dt);
/* The cloud layer only exists outdoors; tunnel rendering passes zero. */
int tv_effects_draw(const TvEffects *effects, SDL_Renderer *renderer,
                    const TvFlightCamera *camera, int clouds);
typedef struct {
    double x, y, z, yaw, pitch, roll;
    size_t model_index;
} TvDebrisPose;

size_t tv_effects_collect_debris(const TvEffects *effects, TvDebrisPose *out, size_t max_count);
int tv_effects_draw_enemy(const TvEffects *effects, SDL_Renderer *renderer, const TvFlightCamera *camera,
                          const TvFighterShot *shot, const TvTerrain *terrain);
typedef struct {
    double x, y, z;
    float radius, r, g, b, intensity;
} TvEffectLight;

/* Collects dynamic point lights for active explosions into `out`. */
size_t tv_effects_collect_lights(const TvEffects *effects, TvEffectLight *out, size_t max_count);
/* True when the level's game data provides a cloud deck: space levels with a
   star sky have none. */
int tv_effects_has_clouds(const TvEffects *effects);
void tv_effects_free(TvEffects *effects);

#endif
