#ifndef TV_TERRAIN_H
#define TV_TERRAIN_H

#include <stddef.h>

enum { TV_MAP_SIZE = 256, TV_TILE_SIZE = 64, TV_MAX_TEXTURES = 256,
       TV_FOG_LEVELS = 16, TV_PALETTE_SIZE = 256, TV_TERRAIN_SUBDIVISIONS = 4 };

typedef struct {
    double sky[3], ground[3];
    double sunlight;
    int enabled;
} TvOutdoorLight;

typedef struct {
    unsigned char heights[TV_MAP_SIZE * TV_MAP_SIZE];
    float *smooth_heights;
    int smooth_enabled;
    int bounded; /* Editor only. Flight uses periodic sampling. */
    unsigned char tiles[TV_MAP_SIZE * TV_MAP_SIZE];
    unsigned char palette[256 * 3];
    unsigned char fog[TV_FOG_LEVELS * TV_PALETTE_SIZE];
    unsigned char *textures;
    unsigned char *texture_sources[TV_MAX_TEXTURES];
    char texture_names[TV_MAX_TEXTURES][33];
    size_t texture_count;
    int star_sky;
    TvOutdoorLight light;
    struct {
        double color[3], height;
        int enabled;
    } atmosphere;
} TvTerrain;

int tv_terrain_load(const char *pod_path, TvTerrain *terrain);
int tv_terrain_load_level(const char *pod_path, const char *level, TvTerrain *terrain);
int tv_terrain_load_fog(const char *pod_path, const char *level, TvTerrain *terrain);
void tv_terrain_apply_sky_palette(TvTerrain *terrain, const unsigned char sky_palette[256 * 3]);
void tv_terrain_skylight(TvTerrain *terrain, const unsigned char sky_pixels[4096],
                         const unsigned char sky_palette[768]);
double tv_terrain_height(const TvTerrain *terrain, double x, double z);
/* Game-supplied classifier: returns non-zero when `texture_name` represents
   natural rolling ground eligible for smooth Catmull-Rom interpolation. */
typedef int (*TvTerrainGroundPredicate)(const char *texture_name);
void tv_terrain_set_ground_predicate(TvTerrainGroundPredicate predicate);
int tv_terrain_tile_natural(const TvTerrain *terrain, unsigned texture);
void tv_terrain_gradient(const TvTerrain *terrain, double x, double z, double *dx, double *dz);
int tv_terrain_smooth(TvTerrain *terrain);
void tv_terrain_free(TvTerrain *terrain);

#endif
