#ifndef TV_TERRAIN_ATLAS_H
#define TV_TERRAIN_ATLAS_H

#include <SDL3/SDL.h>
#include "../gameplay/flight.h"
#include "terrain.h"

/* The terrain atlas and sky loader: the level textures assembled into the
   split GPU atlas from single cached BC7 (.dds) tiles (`orig_` 64x64 or
   `up_` 256x256 via the 4x AI upscaler), plus the sky archive parser.

   The atlas is a virtual grid of TV_ATLAS_COLUMNS tile-texture columns
   (1 row per texture row on the GPU path, or TV_FOG_LEVELS fog rows on the
   legacy software path), chopped into split GPU textures capped at 8192x8192
   and the renderer's texture limit. */

/* Builds the level terrain atlas. `ai_textures` selects Original 64x64 tiles
   (0, `orig_*.dds`), High 256x256 1-pass 4x AI tiles (1, `up_*.dds`), or Ultra
   512x512 2-pass 4x AI tiles downsampled from 1024x1024 (2, `ultra_*.dds`),
   converting and caching missing tiles on first level load. */
typedef void (*TvTerrainProgressFn)(const char *stage, int current, int total, void *userdata);
/* Optional progress callback invoked while upscaling/encoding terrain tiles
   and PBR maps; pass NULL to disable. */
void tv_terrain_atlas_set_progress(TvTerrainProgressFn fn, void *userdata);

TvTerrainAtlas *tv_terrain_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
                                  int fog_enabled, const char *level_name, int ai_textures);
/* Releases the atlas and every split texture. NULL is allowed. */
void tv_terrain_atlas_free(TvTerrainAtlas *atlas);
/* The atlas cell size in texels of the last build: the flight batch and the
   GPU terrain upload share it. */
float tv_terrain_atlas_cell(void);
/* Loads the sky bitmap and palette from the level archive into `*sky` and
   applies the sky palette to the terrain. `ai_textures` selects Original
   64x64 (0), High 256x256 (1), or Ultra 512x512 (2) with seamless periodic
   wrap padding and per-level cache. */
int tv_sky_load_mode(const char *path, const char *level_name, SDL_Renderer *renderer,
                     TvTerrain *terrain, int ai_textures, SDL_Texture **sky);
int tv_sky_load(const char *path, const char *level_name, SDL_Renderer *renderer,
                TvTerrain *terrain, SDL_Texture **sky);
void tv_terrain_atlas_set_skip_pbr(int skip);

/* --- The AI batch strip layout (bug list) -------------------------------
   The AI texture mode upscales an atlas row's cells in batches: the
   batch's source cells are assembled into one strip with clamp-to-edge
   padding one source tile wide on each side of EVERY cell, so every cell
   upscales exactly as it would alone while the model processes one large
   input instead of many tiny ones. The geometry is shared between the
   strip fill and the upscaled blits, and exposed here for the layout
   regression test. The 4x path runs the same strip through two 2x passes
   (64 -> 128 -> 256), so the interior rect comes in 2x and 4x flavours. */

/* The clamp pad width around each cell, in source texels. */
int tv_terrain_atlas_strip_pad(void);
/* The per-cell stride of the strip: pad + tile + pad. */
int tv_terrain_atlas_strip_stride(void);
/* The source rectangle of cell `cell`'s own pixels inside the strip. */
SDL_Rect tv_terrain_atlas_strip_interior(unsigned cell);
/* The same rectangle in the 2x upscaled strip's coordinates. */
SDL_Rect tv_terrain_atlas_strip_interior_upscaled(unsigned cell);
/* The same rectangle in the 4x (two-pass) upscaled strip's coordinates. */
SDL_Rect tv_terrain_atlas_strip_interior_4x(unsigned cell);
/* Builds the strip for cells [first, first + cells): a fresh RGBA32
   surface of cells * stride wide and stride high, or NULL. */
SDL_Surface *tv_terrain_atlas_strip(const TvTerrain *terrain, size_t first,
                                     unsigned cells, int fog_enabled);

#endif