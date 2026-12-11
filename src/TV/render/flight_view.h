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
   it owns the session render settings (the FSR1 frame upscale, the ambient
   occlusion, the slope UV correction and the native-path MSAA/anisotropy
   filter levels) and draws the terrain, sky, models and projectiles. */

/* A per-tile surface overlay drawn between the terrain batches (the tunnel
   mouths of the active and the neighbouring levels). */
typedef int (*TvSurfaceTileOverlay)(void *context, SDL_Renderer *renderer,
                                     const TvTerrain *terrain, const TvFlightCamera *camera);

/* --- Session render settings ------------------------------------------- */

/* The FSR1 frame upscale factor: 0 = off (native resolution), 2 = quality
   (half resolution), 4 = performance (quarter). */
void tv_flight_view_set_mode(int fsr1_factor);
int tv_flight_view_mode(void);
/* The slope UV correction (F8) and the ambient occlusion pass. */
void tv_flight_view_toggle_uv_correction(void);
int tv_flight_view_uv_correction(void);
void tv_flight_view_set_ambient_occlusion(int enable);
/* The native-resolution anti-aliasing and texture filtering levels
   (0 = off). They apply while the FSR1 frame upscale is off; the quality
   preset keeps its fixed 8x/16x pair and the performance preset its 4x/8x. */
void tv_flight_view_set_filter(int msaa_samples, int anisotropy);
int tv_flight_view_filter_msaa(void);
int tv_flight_view_filter_anisotropy(void);
/* Applies the render settings to the next tv_gpu_scene_create: the FSR1
   presets carry their fixed MSAA/anisotropy pairs, the native path the
   persisted filter settings. */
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
/* Uploads the terrain height/UV buffer of `terrain` into the GPU scene. */
int tv_upload_gpu_terrain(TvGpuScene *scene, const TvTerrain *terrain, SDL_Texture *textures);

/* --- The frame ----------------------------------------------------------- */

int tv_flight_draw_view(SDL_Renderer *renderer, const TvTerrain *terrain,
                        SDL_Texture *textures, SDL_Texture *sky,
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
                   SDL_Texture *textures, SDL_Texture *sky,
                   TvModelScene *models, const TvObjects *objects,
                   TvModelScene *pickup_models, const TvObjects *pickup_objects,
                   const TvPickups *pickups, const TvFlightCamera *player,
                   const TvFighter *fighters, const TvTank *tanks,
                   const TvEnemyShots *shots, int third_person);

#endif