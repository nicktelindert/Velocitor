#ifndef TV_FLIGHT_H
#define TV_FLIGHT_H

#include <SDL3/SDL.h>
#include "camera.h"
#include "mission.h"
#include "terrain.h"
#include "gpu_scene.h"

typedef struct {
    double rotation[4];
    int initialized;
} TvChaseCamera;

typedef struct {
    double width, height, focal;
} TvFlightProjection;

TvFlightProjection tv_flight_projection(const TvFlightCamera *camera);
TvGpuFog tv_flight_atmosphere(const TvFlightCamera *camera, const TvTerrain *terrain);
int tv_flight_draw_stars(SDL_Renderer *renderer, const TvFlightCamera *camera);

typedef int (*TvFlightCollision)(void *context, const TvFlightCamera *previous,
                                  TvFlightCamera *position, int32_t damage);

typedef struct {
    double turn_input, pitch_input;
} TvFlightControls;

typedef struct {
    int fuel, active;
    double burn_clock;
    int unlimited;
} TvAfterburner;

typedef struct {
    double x, y, z;
    float u, v;
} TvFlightVertex;

SDL_Color tv_flight_light_color(const TvOutdoorLight *light, const TvFlightVertex points[3],
                                SDL_Color color, double fog);

typedef struct {
    double distance_squared;
    int x, z;
    size_t object_index;
    int is_object;
} TvFlightDrawItem;

enum { TV_FLIGHT_BATCH_VERTICES = 3072 };
typedef struct {
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    SDL_Color color;
    float texture_width, texture_height;
    int texture_scale;
    /* The terrain atlas cell size in texels (0 = the plain tile size). */
    float texture_cell;
    TvFlightProjection projection;
    SDL_Vertex vertices[TV_FLIGHT_BATCH_VERTICES];
    int count;
} TvFlightBatch;

/* Approximate steady-state speeds in terrain tiles per real second. */
#define TV_FLIGHT_START_SPEED (0.5 * 1.0115)
#define TV_FLIGHT_MIN_SPEED (0.25 * 1.0115)
#define TV_FLIGHT_MAX_SPEED (1.0115 * 65535.0 / 65536.0)
#define TV_FLIGHT_AFTERBURNER_SPEED (3.0 * 1.0115)
#define TV_FLIGHT_SPEED_CHANGE_RATE 1.0115
#define TV_FLIGHT_SURFACE_CLEARANCE 0.4
#define TV_FLIGHT_TERRAIN_RADIUS 10
#define TV_GAME_SECOND 0.98864

void tv_flight_sort_items(TvFlightDrawItem *items, size_t count);
int tv_flight_tile_in_window(const TvFlightCamera *camera, int x, int z);
double tv_flight_adjust_speed(double speed, double input, double dt);
double tv_afterburner_step(TvAfterburner *burner, double throttle, int held, int alive, double dt);
TvFlightCamera tv_flight_spawn(const TvMission *mission, const TvTerrain *terrain);
double tv_flight_depth(const TvFlightCamera *camera, const TvFlightVertex *point);
int tv_flight_sphere_visible(const TvFlightCamera *camera, double x, double y, double z, double radius);
int tv_flight_fog_level(double depth);
/* Maps a local [0,1] tile coordinate into the terrain atlas cell of
   `texture_index` (u) and its fog row `level` (v); `cell` is the atlas cell
   size in texels (the AI texture mode doubles it). The half-texel inset
   keeps linear, mipmap and anisotropic sampling inside the cell, so the
   filtered terrain never bleeds the neighbouring cell in as a stripe
   along the tiling edges. */
float tv_flight_atlas_u(float local, unsigned texture_index, unsigned columns,
                        float cell, float atlas_width);
float tv_flight_atlas_v(float local, unsigned texture_index, unsigned level,
                        unsigned columns, float cell, float atlas_height);
int tv_flight_fog_polygon(SDL_Renderer *renderer, SDL_Texture *const textures[TV_FOG_LEVELS],
                          const TvFlightCamera *camera, const TvFlightVertex points[3]);
int tv_flight_batch_init(TvFlightBatch *batch, SDL_Renderer *renderer, SDL_Texture *texture);
int tv_flight_batch_flush(TvFlightBatch *batch);
int tv_flight_fog_atlas_polygon(TvFlightBatch *batch, unsigned texture_index,
                                const TvFlightCamera *camera, const TvFlightVertex points[3]);
int tv_flight_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                      const TvFlightCamera *camera, const TvFlightVertex *points,
                      size_t count, SDL_Color color);
int tv_flight_particle_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                               const TvFlightCamera *camera, const TvFlightVertex *points,
                               size_t count, SDL_Color color);
int tv_flight_polygon_batch(TvFlightBatch *batch, SDL_Texture *texture,
                            const TvFlightCamera *camera, const TvFlightVertex *points,
                            size_t count, SDL_Color color);
int tv_flight_perspective_polygon_batch(TvFlightBatch *batch, SDL_Texture *texture,
                                        const TvFlightCamera *camera, const TvFlightVertex *points,
                                        size_t count, SDL_Color color);
int tv_flight_perspective_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                                  const TvFlightCamera *camera, const TvFlightVertex *points,
                                  size_t count, SDL_Color color);
int tv_flight_tunnel_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                             const TvFlightCamera *camera, const TvFlightVertex *points,
                             size_t count, SDL_Color color);
void tv_flight_advance(TvFlightCamera *camera, const TvTerrain *terrain,
                       double dt, double turn, double pitch, double speed);
void tv_flight_controlled_advance(TvFlightCamera *camera, TvFlightControls *controls,
                                  const TvTerrain *terrain, double dt,
                                  double turn, double pitch, double speed);
void tv_flight_controlled_advance_surface(TvFlightCamera *camera, TvFlightControls *controls,
                                          const TvTerrain *terrain, double clearance, double dt,
                                          double turn, double pitch, double speed);
void tv_flight_controlled_advance_world(TvFlightCamera *camera, TvFlightControls *controls,
                                        double dt, double turn, double pitch, double speed);
void tv_flight_controlled_advance_tunnel(TvFlightCamera *camera, TvFlightControls *controls,
                                         double dt, double turn, double pitch, double speed);
TvFlightCamera tv_flight_chase_camera(const TvFlightCamera *player);
TvFlightCamera tv_flight_chase_step(TvChaseCamera *state, const TvFlightCamera *player, double dt);

#endif
