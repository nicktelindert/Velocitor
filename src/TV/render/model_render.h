#ifndef TV_MODEL_RENDER_H
#define TV_MODEL_RENDER_H

#include "objects.h"
#include "terrain.h"
#include "flight.h"
#include "fighter.h"
#include "model.h"
#include <SDL3/SDL.h>
#include "texture_warmup.h"

typedef struct TvModelScene TvModelScene;

void tv_model_scene_set_texture_mode(int ai_textures);
void tv_warm_models(const TvTerrain *terrain, const TvObjects *objects, TvWarmup *job);
int tv_warm_model_resource(TvWarmup *job, const TvPod *pod, const char *name,
                           const unsigned char *palette, int masked);
void tv_model_scene_set_load_all(int enable);
/* Builds a cached BC7 + SPAN PBR SDL_Texture (or NULL on non-BC7/software
   renderers) for a square 64x64 or 256x256 indexed resource. */
SDL_Texture *tv_model_build_pbr_texture(SDL_Renderer *renderer, const char *resource,
                                        const unsigned char *pixels, int side,
                                        const unsigned char palette[768], int masked);

typedef void (*TvModelProgressFn)(const char *stage, int current, int total, void *userdata);
/* Optional progress callback invoked while loading/upscaling 3D models. */
void tv_model_scene_set_progress(TvModelProgressFn fn, void *userdata);

TvModelScene *tv_model_scene_create(const char *path, SDL_Renderer *renderer,
                                    const TvTerrain *terrain, const TvObjects *objects);
int tv_model_scene_draw(TvModelScene *scene, SDL_Renderer *renderer,
                        const TvTerrain *terrain, const TvObjects *objects,
                        float zoom, float pan_x, float pan_y);
void tv_model_scene_free(TvModelScene *scene);
/* Advances the pickup billboard animation clock (texture frame cycling). */
void tv_model_scene_set_time(TvModelScene *scene, double time);
const TvModel *tv_model_scene_model(const TvModelScene *scene, size_t index);
const TvModel *tv_model_scene_current(const TvModelScene *scene, size_t index);
const TvModel *tv_model_scene_wreck(const TvModelScene *scene, size_t index);
double tv_model_scene_object_radius(const TvModelScene *scene, const TvObject *object);
double tv_model_scene_player_radius(const TvModelScene *scene);
double tv_model_scene_departure_radius(const TvModelScene *scene);
int tv_model_scene_load_player(TvModelScene *scene, const char *path, SDL_Renderer *renderer,
                               const TvTerrain *terrain);
int tv_model_scene_load_departure(TvModelScene *scene, const char *path, SDL_Renderer *renderer,
                                  const TvTerrain *terrain);
int tv_model_scene_draw_departure(TvModelScene *scene, SDL_Renderer *renderer,
                                  const TvTerrain *terrain, const TvWaypoint *point,
                                  const TvFlightCamera *camera);
int tv_model_scene_load_projectiles(TvModelScene *scene, const char *path, SDL_Renderer *renderer,
                                    const TvTerrain *terrain, const char *const *names, size_t count);
size_t tv_model_scene_projectile_count(const TvModelScene *scene);
int tv_model_scene_draw_projectile(TvModelScene *scene, SDL_Renderer *renderer,
                                   const TvTerrain *terrain, const TvFlightCamera *camera,
                                   size_t index, double x, double y, double z,
                                   double yaw, double pitch, double roll);
/* Sets elapsed seconds since the player's last shield hit (< 0 disables).
   Draws the original 4-frame SHEILD0..3.RAW ripple around the ship for 0.25s. */
void tv_model_scene_set_player_shield(TvModelScene *scene, double elapsed);
int tv_model_scene_draw_player(TvModelScene *scene, SDL_Renderer *renderer,
                               const TvTerrain *terrain, const TvFlightCamera *player,
                               const TvFlightCamera *camera);
/* Submits the player ship's mesh directly to the dynamic sun shadow map at
   true aircraft world scale (works in both 1st-person and 3rd-person views
   without near-plane clipping or self-shadowing the visible 3rd-person mesh). */
int tv_model_scene_draw_player_shadow(const TvModelScene *scene,
                                      const TvFlightCamera *player,
                                      const TvFlightCamera *camera,
                                      const float sun_world[3], double scale);
int tv_model_scene_load_briefing(TvModelScene *scene, const char *path, const char *texture_path, SDL_Renderer *renderer,
                                 const TvTerrain *terrain, const char *model, const char *texture);
int tv_model_scene_draw_briefing(TvModelScene *scene, SDL_Renderer *renderer,
                                 const TvTerrain *terrain, int width, int height, double time);
int tv_model_scene_draw_flight_object(TvModelScene *scene, SDL_Renderer *renderer,
                                      const TvTerrain *terrain, const TvObjects *objects,
                                      size_t object_index, const TvFlightCamera *camera,
                                      const TvFighter *fighter);
int tv_model_scene_flight_object_visible(const TvModelScene *scene, const TvTerrain *terrain,
                                         const TvObjects *objects, size_t object_index,
                                         const TvFlightCamera *camera, const TvFighter *fighter);

#endif
