#ifndef TV_FLIGHT_H
#define TV_FLIGHT_H

#include <SDL3/SDL.h>
#include "camera.h"
#include "mission.h"
#include "terrain.h"
#include "gpu_scene.h"

/* Original DOS GAME.EXE cloud deck altitude (dseg[0x7888] = 0x800000 = 8.0 tiles)
   and outdoor flight ceiling (0x12bb4: 2 * 0x800000 = 16.0 tiles). */
#define TV_CLOUD_DECK_ALTITUDE 8.0
#define TV_FLIGHT_MAX_ALTITUDE 16.0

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

/* --- The split terrain atlas (the bug list's texture extension) ---------
   The terrain atlas is a grid of split GPU textures sized to the
   renderer's texture limit, so any atlas extent works: a smaller limit
   just produces more splits. terrain_atlas.c builds and fills this; the
   flight batch and the GPU terrain upload map texture indices into
   their split. */

/* The half-texel inset of the atlas cell mapping: filtered sampling stops
   at the outer texel centres instead of crossing into the next cell. */
#define TV_TILE_UV_INSET 0.5f

typedef struct {
    /* Mipmapped BC7 2D texture array (one layer per level tile) on the GPU
       path; NULL on software/fallback or hand-built 2D test atlases. */
    SDL_GPUTexture *array_texture;
    /* Optional SPAN-generated PBR 2D texture arrays (normal, roughness,
       height), cached with the corresponding albedo. */
    SDL_GPUTexture *normal_array;
    SDL_GPUTexture *roughness_array;
    SDL_GPUTexture *height_array;
    SDL_GPUDevice *array_device;
    int array_layers, array_mips;
    unsigned extra_references;
    /* The split textures: [split_y * split_count_x + split_x], row-major
       over the virtual atlas grid (used when array_texture is NULL). */
    SDL_Texture **splits;
    int split_count_x, split_count_y;
    /* The cell counts of a full split; the edge splits may be smaller. */
    int cells_per_split_x, cells_per_split_y;
    /* The virtual atlas extent in cells: the tile-texture columns, total
       rows, and fog rows per texture row (1 on GPU, TV_FOG_LEVELS on CPU). */
    int columns, fog_rows, fog_levels;
    /* The cell size in texels: the AI texture mode quadruples it. */
    float cell;
} TvTerrainAtlas;

/* Finds the split holding cell (column, fog_row): the split's texture,
   the cell's position inside it and the split's size in texels (for the
   UV normalization). NULL when the atlas is empty or out of range. */
SDL_Texture *tv_flight_atlas_split(const TvTerrainAtlas *atlas, int column, int fog_row,
                                   int *local_column, int *local_row,
                                   float *width, float *height);
/* Wraps one texture as a single-split atlas of `columns` x `fog_rows` cells
   of `cell` texels: the standalone rendering checks' hand-built marker
   textures. An empty atlas (splits NULL) when the arguments are invalid. */
void tv_flight_atlas_from_texture(TvTerrainAtlas *atlas, SDL_Texture *texture,
                                  int columns, int fog_rows, float cell);
/* The atlas UV mapping of one [0,1] tile coordinate inside its cell:
   `origin` the cell's texel offset inside its split, `extent` the split's
   texel size along the axis. The half-texel inset keeps linear, mipmap and
   anisotropic sampling inside the cell, so the filtered terrain never
   bleeds the neighbouring cell in as a stripe along the tiling edges. */
float tv_flight_atlas_uv(float local, float origin, float cell, float extent);

typedef struct {
    SDL_Renderer *renderer;
    /* The current split texture of the terrain batch, or the plain texture
       of a model batch. */
    SDL_Texture *texture;
    SDL_Color color;
    float texture_width, texture_height;
    int texture_scale;
    /* The terrain atlas cell size in texels (0 = the plain tile size). */
    float texture_cell;
    /* The split terrain atlas of a terrain batch (NULL = a plain model
       batch around one texture). */
    const TvTerrainAtlas *atlas;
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

/* Configurable outdoor draw distance in terrain tiles (default 10). */
void tv_flight_set_draw_distance(int radius);
int tv_flight_draw_distance(void);

void tv_flight_sort_items(TvFlightDrawItem *items, size_t count);
int tv_flight_tile_in_window(const TvFlightCamera *camera, int x, int z);
double tv_flight_adjust_speed(double speed, double input, double dt);
double tv_afterburner_step(TvAfterburner *burner, double throttle, int held, int alive, double dt);
/* Displacement from START across surface seams, in tiles. */
typedef struct { double x, z; } TvFlightOffset;
int tv_flight_limit_custom_area(TvFlightOffset *offset, const TvFlightCamera *previous,
                                TvFlightCamera *camera);
TvFlightCamera tv_flight_spawn(const TvMission *mission, const TvTerrain *terrain);
double tv_flight_depth(const TvFlightCamera *camera, const TvFlightVertex *point);
int tv_flight_sphere_visible(const TvFlightCamera *camera, double x, double y, double z, double radius);
int tv_flight_fog_level(double depth);
/* A terrain batch over the split atlas: the split texture is chosen per
   polygon and flushed on change; the cell size comes from the atlas. */
int tv_flight_batch_init_terrain(TvFlightBatch *batch, SDL_Renderer *renderer,
                                 const TvTerrainAtlas *atlas);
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
