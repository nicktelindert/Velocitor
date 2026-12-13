#ifndef TV_RENDER_CHECK_H
#define TV_RENDER_CHECK_H

#include <SDL3/SDL.h>
#include "../../photex/resources/tv_data.h"
#include "../../photex/world/tunnel.h"
#include "../../photex/world/objects.h"
#include "../../photex/world/pickup.h"
#include "../gameplay/game_pickup.h"
#include "flight_view.h"
#include "model_render.h"
#include "weapon.h"

/* The neighbouring-level tunnel cache, the weapon-target bounds and the
   standalone rendering checks, split from game.c per the bug list's
   clean-code pass. The main loop and the checks share the tunnel scene
   cache, so it lives here with its lifetime management. */

typedef struct {
    TvTunnelFlight flight;
    TvPickups pickups;
    TvObjects objects;
    TvModelScene *models;
    TvFighter *fighters;
    TvTank *tanks;
    TvWeaponTarget *targets;
} TvTunnelScene;

void tv_tunnel_scene_free(TvTunnelScene *scene);
void tv_tunnel_scene_swap(TvTunnelScene *scene, TvTunnelFlight *flight, TvPickups *pickups,
                          TvObjects *objects, TvModelScene **models, TvFighter **fighters,
                          TvTank **tanks, TvWeaponTarget **targets);
int tv_tunnel_scene_load(TvTunnelScene *scene, const char *path, const char *level, size_t index,
                         SDL_Renderer *renderer, const TvTerrain *terrain,
                         const double radii[TV_PICKUP_TYPES], TvDifficulty difficulty);
int tv_tunnel_scene_draw_mouths(const TvTunnelFlight *active, const TvTunnelScene *others,
                                size_t count, SDL_Renderer *renderer, const TvTerrain *terrain,
                                const TvFlightCamera *camera);

/* The overlay context of the surface tunnel mouths: the active level's
   tunnel plus the cached neighbouring ones. `hidden` suppresses them (the
   boss waypoint forbids the detour). */
typedef struct {
    const TvTunnelFlight *active;
    const TvTunnelScene *others;
    size_t count;
    int hidden;
} TvTunnelMouths;

/* The per-tile overlay callback of the flight view (the tunnel mouths). */
int tv_draw_surface_tunnel_mouths(void *context, SDL_Renderer *renderer,
                                  const TvTerrain *terrain, const TvFlightCamera *camera);

/* Refreshes the target bounds of every object: the wreck model of destroyed
   objects, the live simulation pose or the definition placement. */
int tv_update_weapon_targets(TvWeaponTarget *targets, const TvObjects *objects,
                             const TvFighter *fighters, const TvTank *tanks,
                             const TvTerrain *terrain, const TvModelScene *models,
                             int32_t cave_boss);

/* --- The standalone rendering checks ------------------------------------ */

/* --check-terrain-buffer: the cached GPU terrain buffer against the sliced
   CPU path over 21 views, with a near-plane graze exemption. */
int tv_check_gpu_terrain(SDL_Renderer *renderer, const TvTerrain *terrain,
                         const TvTerrainAtlas *atlas, SDL_Texture *sky,
                         const TvFlightCamera *spawn, const char *output);
/* --check-portals: the tunnel mouth occlusion by foreground terrain. */
int tv_check_surface_portal(SDL_Renderer *renderer, TvTerrain *terrain, const TvTerrainAtlas *atlas,
                            SDL_Texture *sky, TvTunnelFlight *tunnel, int gpu_terrain);
/* --check-models: the surface model occlusion by terrain tile boundaries. */
int tv_check_surface_models(SDL_Renderer *renderer, const TvTerrain *source,
                            TvModelScene *models, const TvObjects *objects, int gpu_terrain);

#endif