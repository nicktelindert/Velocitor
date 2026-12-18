#ifndef TV_TERRAIN_ATLAS_H
#define TV_TERRAIN_ATLAS_H

#include <SDL3/SDL.h>
#include "texture_warmup.h"
#include "../gameplay/flight.h"
#include "terrain.h"

/* The terrain atlas and sky loader share content-keyed BC7 images.

   The atlas is a virtual grid of TV_ATLAS_COLUMNS tile-texture columns
   (1 row per texture row on the GPU path, or TV_FOG_LEVELS fog rows on the
   legacy software path), chopped into split GPU textures capped at 8192x8192
   and the renderer's texture limit. */

typedef void (*TvTerrainProgressFn)(const char *stage, int current, int total, void *userdata);
/* Optional progress callback invoked while upscaling/encoding terrain tiles
   and PBR maps; pass NULL to disable. */
void tv_terrain_atlas_set_progress(TvTerrainProgressFn fn, void *userdata);

/* Presets 0, 1 and 2 select 64, 256 and 512 texel cells. */
TvTerrainAtlas *tv_terrain_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
                                  int fog_enabled, int ai_textures);
/* Caller owns the decoded preview, or NULL if this layer is uncached. */
SDL_Surface *tv_terrain_preview(const TvTerrain *terrain, const TvTerrainAtlas *atlas, size_t index);
/* Releases one atlas reference. NULL is allowed. */
void tv_terrain_atlas_free(TvTerrainAtlas *atlas);
/* The atlas cell size in texels of the last build: the flight batch and the
   GPU terrain upload share it. */
float tv_terrain_atlas_cell(void);
/* Loads the sky bitmap and palette from the level archive into `*sky` and
   applies the sky palette to the terrain. `ai_textures` selects Original
   64x64 (0), High 256x256 (1), or Ultra 512x512 (2) with seamless periodic
   wrap padding. A NULL renderer only prepares the shared cache. */
int tv_sky_load_mode(const char *path, const char *level_name, SDL_Renderer *renderer,
                     TvTerrain *terrain, int ai_textures, SDL_Texture **sky);
int tv_sky_load(const char *path, const char *level_name, SDL_Renderer *renderer,
                TvTerrain *terrain, SDL_Texture **sky);
void tv_warm_terrain(TvTerrain *terrain, TvWarmup *job);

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