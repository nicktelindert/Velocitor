#ifndef TV_TERRAIN_H
#define TV_TERRAIN_H

#include <stddef.h>

enum { TV_MAP_SIZE = 256, TV_TILE_SIZE = 64, TV_MAX_TEXTURES = 256 };

typedef struct {
    unsigned char heights[TV_MAP_SIZE * TV_MAP_SIZE];
    unsigned char tiles[TV_MAP_SIZE * TV_MAP_SIZE];
    unsigned char palette[256 * 3];
    unsigned char *textures;
    size_t texture_count;
} TvTerrain;

int tv_terrain_load(const char *pod_path, TvTerrain *terrain);
double tv_terrain_height(const TvTerrain *terrain, double x, double z);
void tv_terrain_free(TvTerrain *terrain);

#endif
