#ifndef TV_TERRAIN_ATLAS_H
#define TV_TERRAIN_ATLAS_H

#include <SDL3/SDL.h>
#include "terrain.h"

/* The terrain atlas and sky loader: the level textures assembled into one
   GPU upload, with the optional AI 2x upscaling and the PNG cache, plus the
   sky archive parser. Split from game.c per the bug list's clean-code pass:
   building the atlas is one behaviour with its own state (the cell size). */

/* Builds the level terrain atlas. `ai_textures` doubles the cells through the
   level AI model (cached per level); the result samples nearest. */
SDL_Texture *tv_terrain_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
                              int fog_enabled, const char *level_name, int ai_textures);
/* The atlas cell size in texels of the last build: the flight batch and the
   GPU terrain upload share it. */
float tv_terrain_atlas_cell(void);
/* Loads the sky bitmap and palette from the level archive into `*sky` and
   applies the sky palette to the terrain. */
int tv_sky_load(const char *path, const char *level_name, SDL_Renderer *renderer,
                TvTerrain *terrain, SDL_Texture **sky);

#endif