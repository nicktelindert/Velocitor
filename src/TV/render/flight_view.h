#ifndef TV_FLIGHT_VIEW_H
#define TV_FLIGHT_VIEW_H

#include <SDL3/SDL.h>
#include "flight.h"
#include "objects.h"
#include "terrain.h"
#include "tunnel_flight.h"
#include "route.h"
#include "transition.h"
#include "mission.h"
#include "fighter.h"
#include "tank.h"
#include "enemy_shots.h"
#include "pickup.h"
#include "player_weapon.h"
#include "effects.h"
#include "model_render.h"
#include "gpu_scene.h"

/* The 3D flight view, split from game.c per the bug list's clean-code pass:
   it owns the session render settings (the ambient occlusion, the slope UV
   correction and the MSAA/anisotropy filter levels) and draws the terrain,
   sky, models and projectiles. */

/* A per-tile surface overlay drawn between the terrain batches (the tunnel
   mouths of the active and the neighbouring levels). */
typedef int (*TvSurfaceTileOverlay)(void *context, SDL_Renderer *renderer,
                                     const TvTerrain *terrain, const TvFlightCamera *camera);

/* --- Session render settings ------------------------------------------- */

/* The ambient occlusion pass toggle. */
void tv_flight_view_set_ambient_occlusion(int enable);
/* The anti-aliasing sample count (1/2/4/8) and the anisotropic texture
   filtering level (0 = the pixel-exact nearest sampler; 2..16 softens the
   textures and is opt-in). */
void tv_flight_view_set_filter(int msaa_samples, int anisotropy);
int tv_flight_view_filter_msaa(void);
int tv_flight_view_filter_anisotropy(void);
/* Hybrid raytracing preset: 0 = Off, 1 = Medium, 2 = High. */
void tv_flight_view_set_raytracing(int mode);
int tv_flight_view_raytracing(void);
/* Applies the render settings to the next tv_gpu_scene_create. */
void tv_flight_view_scene_preset(SDL_Renderer *renderer);

/* --- Shared flight helpers ---------------------------------------------- */

/* The effective pose of world object `index`: the live fighter or tank
   simulation, the parked cave boss, or NULL. */
const TvFighter *tv_world_object_pose(const TvTerrain *terrain, const TvObjects *objects,
                                      const TvFighter *fighters, const TvTank *tanks,
                                      size_t index, int32_t cave_boss, TvFighter *scratch);
/* The boss object of a cave waypoint, or -1 outside cave levels. */
int32_t tv_cave_boss_id(const TvMission *mission, const TvRoute *route, TvWorldSpace space);
/* Adds the terrain/surface slices of one item (kind 0 = a plain tile) to the
   draw list; the GPU path clips objects to one window slice instead. */
int tv_flight_surface_item_add(TvFlightDrawItem **items, size_t *count, size_t *capacity,
                               const TvFlightCamera *camera, double x, double z, double radius,
                               size_t index, int kind, int range);
/* Uploads the terrain height/UV buffer of `terrain` into the GPU scene,
   with the UVs mapped through the split atlas. */
int tv_upload_gpu_terrain(TvGpuScene *scene, const TvTerrain *terrain,
                          const TvTerrainAtlas *atlas);

/* --- The frame ----------------------------------------------------------- */

int tv_flight_draw_view(SDL_Renderer *renderer, const TvTerrain *terrain,
                        const TvTerrainAtlas *atlas, SDL_Texture *sky,
                        TvModelScene *models, const TvObjects *objects,
                        TvModelScene *pickup_models, const TvObjects *pickup_objects,
                        const TvPickups *pickups, const TvFlightCamera *player,
                        const TvFighter *fighters, const TvTank *tanks,
                        const TvEnemyShots *shots, int third_person, const TvFlightCamera *eye,
                        const TvMission *mission, int ship_visible,
                        TvWorldSpace space, int32_t cave_boss,
                        TvSurfaceTileOverlay overlay, void *overlay_context,
                        const TvPlayerWeapon *weapon, TvEffects *effects, int gpu_terrain);
int tv_flight_draw(SDL_Renderer *renderer, const TvTerrain *terrain,
                   const TvTerrainAtlas *atlas, SDL_Texture *sky,
                   TvModelScene *models, const TvObjects *objects,
                   TvModelScene *pickup_models, const TvObjects *pickup_objects,
                   const TvPickups *pickups, const TvFlightCamera *player,
                   const TvFighter *fighters, const TvTank *tanks,
                   const TvEnemyShots *shots, int third_person);

#endif