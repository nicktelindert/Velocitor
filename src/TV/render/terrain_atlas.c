/* The terrain atlas and sky loader, split from game.c per the clean-code
   pass: the level tile textures (with their fog rows) assemble into the
   split atlas — a virtual grid of texture cells chopped into GPU textures
   sized to the renderer's limit (the bug list's texture extension: the 4x
   AI cells exceed any single-texture budget at 16 columns, so the atlas
   splits by total size instead of one fixed layout; a smaller limit only
   produces more splits) — optionally through the AI upscaler with a
   per-split PNG cache, and the sky archive provides the sky bitmap and
   palette. */
#include "terrain_atlas.h"
#include "model_render.h"
#include "texture.h"
#include "ai_scale.h"
#include "text_resource.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The virtual atlas: 16 columns of tile textures, each with its 16 fog
   rows. The AI texture mode quadruples the cell (64 -> 256 texels): the
   first fog row of every cell runs through the AI upscaler (cached per
   level as PNGs), the other fog rows keep a nearest copy, since the GPU
   path only samples the first row. */
enum { TV_ATLAS_COLUMNS = 16 };

/* The split budget floor: a renderer limit below one quadrupled cell
   would be useless, and this keeps the planner total even when the
   driver reports nothing. */
enum { TV_ATLAS_MIN_BUDGET = TV_TILE_SIZE * 4 };

static float terrain_atlas_cell = TV_TILE_SIZE;

float tv_terrain_atlas_cell(void)
{
    return terrain_atlas_cell;
}

void tv_terrain_atlas_free(TvTerrainAtlas *atlas)
{
    int i, count;
    if (!atlas) return;
    count = atlas->split_count_x * atlas->split_count_y;
    if (atlas->splits) {
        for (i = 0; i < count; ++i)
            if (atlas->splits[i]) SDL_DestroyTexture(atlas->splits[i]);
        free(atlas->splits);
    }
    free(atlas);
}

/* Nearest copy of one indexed tile cell into the atlas at `cell` texels
   per side: the fallback when the model is unavailable, and the treatment
   of every fog row but the first. The cell's fog variant `level` sits at
   split-local row `local_row`, column `local_column`; the fog palette row
   tints it when fog is on. */
static void blit_cell(SDL_Surface *target, int local_column, int local_row,
                      int level, const unsigned char *indices,
                      const TvTerrain *terrain, int fog_enabled, int cell)
{
    unsigned char *base = (unsigned char *)target->pixels
        + (size_t)local_row * cell * target->pitch
        + (size_t)local_column * cell * 4;
    for (int y = 0; y < cell; ++y) {
        unsigned char *pixels = base + (size_t)y * target->pitch;
        const unsigned char *source = indices
            + (size_t)(y * TV_TILE_SIZE / cell) * TV_TILE_SIZE;
        for (int x = 0; x < cell; ++x) {
            unsigned index = source[x * TV_TILE_SIZE / cell];
            if (fog_enabled) index = terrain->fog[level * TV_PALETTE_SIZE + index];
            memcpy(pixels + 4 * x, terrain->palette + index * 3, 3);
            pixels[4 * x + 3] = 255;
        }
    }
}

/* --- The AI batch strip layout ------------------------------------------
   Every cell of the strip sits one clamp pad away from its neighbours:
   [pad | tile | pad] per cell. The pad mirrors the cell's own edge texels
   (clamp-to-edge), so the model never sees a neighbour's pixels and every
   cell upscales exactly as it would alone. */

int tv_terrain_atlas_strip_pad(void)
{
    /* One source tile of clamp on each side: enough context for the model
       without any cross-cell bleed. */
    return TV_TILE_SIZE;
}

int tv_terrain_atlas_strip_stride(void)
{
    return tv_terrain_atlas_strip_pad() * 2 + TV_TILE_SIZE;
}

SDL_Rect tv_terrain_atlas_strip_interior(unsigned cell)
{
    const int pad = tv_terrain_atlas_strip_pad();
    return (SDL_Rect){(int)cell * tv_terrain_atlas_strip_stride() + pad, pad,
                      TV_TILE_SIZE, TV_TILE_SIZE};
}

SDL_Rect tv_terrain_atlas_strip_interior_upscaled(unsigned cell)
{
    SDL_Rect interior = tv_terrain_atlas_strip_interior(cell);
    return (SDL_Rect){interior.x * 2, interior.y * 2,
                      interior.w * 2, interior.h * 2};
}

SDL_Rect tv_terrain_atlas_strip_interior_4x(unsigned cell)
{
    SDL_Rect interior = tv_terrain_atlas_strip_interior(cell);
    return (SDL_Rect){interior.x * 4, interior.y * 4,
                      interior.w * 4, interior.h * 4};
}

SDL_Surface *tv_terrain_atlas_strip(const TvTerrain *terrain, size_t first,
                                     unsigned cells, int fog_enabled)
{
    const int tile = TV_TILE_SIZE, pad = tv_terrain_atlas_strip_pad();
    const int stride = tv_terrain_atlas_strip_stride();
    const int strip_w = (int)cells * stride, strip_h = stride;
    SDL_Surface *strip = SDL_CreateSurface(strip_w, strip_h, SDL_PIXELFORMAT_RGBA32);
    unsigned cell;
    if (!strip) { fprintf(stderr, "Cannot allocate the AI strip: %s\n", SDL_GetError()); return NULL; }
    /* Clamp-to-edge padding around every cell, and each cell's own interior
       copied from the terrain's indexed textures. The cell's window starts
       one pad before its interior; x runs over the window, not the
       interior, or every cell would bleed one pad into its neighbour. */
    for (cell = 0; cell < cells; ++cell) {
        const unsigned char *indices = terrain->textures + first * tile * tile
                                       + (size_t)cell * tile * tile;
        SDL_Rect interior = tv_terrain_atlas_strip_interior(cell);
        int window_x = interior.x - pad;
        for (int y = 0; y < strip_h; ++y) {
            unsigned char *out = (unsigned char *)strip->pixels + (size_t)y * strip->pitch
                                 + (size_t)window_x * 4;
            /* The vertical clamp reaches into the cell's own rows. */
            int ly = y - pad;
            if (ly < 0) ly = 0;
            if (ly >= tile) ly = tile - 1;
            for (int x = 0; x < stride; ++x) {
                /* The horizontal clamp reaches into the cell's own columns:
                   the pads mirror the cell's edge, never a neighbour. */
                int lx = x - pad;
                if (lx < 0) lx = 0;
                if (lx >= tile) lx = tile - 1;
                unsigned index = indices[ly * tile + lx];
                if (fog_enabled) index = terrain->fog[index];
                memcpy(out + 4 * x, terrain->palette + index * 3, 3);
                out[4 * x + 3] = 255;
            }
        }
    }
    return strip;
}

/* --- The split plan -------------------------------------------------------
   The virtual atlas (columns x fog_rows cells of `cell` texels) chops into
   splits of at most `budget` texels per side: cells_per_split along each
   axis, then ceil to the split counts. A smaller budget only produces more
   splits — never a smaller atlas. */
static void plan_splits(int columns, int fog_rows, int budget, int cell,
                        int *cells_per_split_x, int *split_count_x,
                        int *cells_per_split_y, int *split_count_y)
{
    *cells_per_split_x = budget / cell;
    if (*cells_per_split_x < 1) *cells_per_split_x = 1;
    if (*cells_per_split_x > columns) *cells_per_split_x = columns;
    *split_count_x = (columns + *cells_per_split_x - 1) / *cells_per_split_x;
    *cells_per_split_y = budget / cell;
    if (*cells_per_split_y < 1) *cells_per_split_y = 1;
    if (*cells_per_split_y > fog_rows) *cells_per_split_y = fog_rows;
    *split_count_y = (fog_rows + *cells_per_split_y - 1) / *cells_per_split_y;
}

/* Fills one AI (first fog) row of a split: the level 4x model's cells
   upscale in batches of strip cells — ONE pass per batch, straight to
   `cell` = 256 texels. The batch size keeps the strip inside the model's
   input cap. Returns 0 only on a blit failure. */
static int fill_ai_row(SDL_Surface *surface, const TvTerrain *terrain,
                       int columns, int texture_count, int texture_row,
                       int local_row, int split_columns, int first_column,
                       int cell, int fog_enabled)
{
    const int stride = tv_terrain_atlas_strip_stride();
    unsigned batch_cells = (unsigned)(TV_AI_MAX_INPUT_SIDE / (stride * 2));
    if (batch_cells < 1) batch_cells = 1;
    int offset = 0;
    while (offset < split_columns) {
        int in_batch = (int)batch_cells;
        if (in_batch > split_columns - offset) in_batch = split_columns - offset;
        /* The batch's source cells: existing textures only, or the strip
           would read past the level's textures. */
        size_t first_index = (size_t)texture_row * columns + (size_t)(first_column + offset);
        if ((long long)first_index >= (long long)texture_count) break;
        {
            long long existing = (long long)texture_count - (long long)first_index;
            if (existing < in_batch) in_batch = (int)existing;
        }
        SDL_Surface *strip = tv_terrain_atlas_strip(terrain, first_index,
                                                    (unsigned)in_batch, fog_enabled);
        SDL_Surface *upscaled = strip ? tv_ai_scale_level_4x(strip) : NULL;
        for (int c = 0; c < in_batch; ++c) {
            const unsigned char *indices = terrain->textures
                + (first_index + (size_t)c) * TV_TILE_SIZE * TV_TILE_SIZE;
            int local_column = offset + c;
            if (upscaled) {
                SDL_Rect src = tv_terrain_atlas_strip_interior_4x((unsigned)c);
                SDL_Rect dst = {local_column * cell, local_row * cell, cell, cell};
                if (!SDL_BlitSurface(upscaled, &src, surface, &dst)) {
                    fprintf(stderr, "Cannot place the AI texture cell: %s\n",
                            SDL_GetError());
                    SDL_DestroySurface(upscaled);
                    SDL_DestroySurface(strip);
                    return 0;
                }
            } else {
                /* The model is unavailable or the inference failed: the
                   nearest copy at the planned cell size keeps the atlas
                   consistent. */
                blit_cell(surface, local_column, local_row, 0,
                          indices, terrain, fog_enabled, cell);
            }
        }
        SDL_DestroySurface(upscaled);
        SDL_DestroySurface(strip);
        offset += in_batch;
    }
    return 1;
}

TvTerrainAtlas *tv_terrain_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
                                 int fog_enabled, const char *level_name, int ai_textures)
{
    SDL_PropertiesID properties = SDL_GetRendererProperties(renderer);
    int max_texture_size = (int)SDL_GetNumberProperty(properties,
        SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    const int columns = TV_ATLAS_COLUMNS;
    const int texture_rows = (terrain->texture_count + columns - 1) / columns;
    const int fog_rows = texture_rows * TV_FOG_LEVELS;
    int budget = max_texture_size > TV_ATLAS_MIN_BUDGET
        ? max_texture_size : TV_ATLAS_MIN_BUDGET;
    int cells_per_split_x, split_count_x, cells_per_split_y, split_count_y;
    char cache_prefix[64];
    TvTerrainAtlas *atlas;
    int split_x, split_y;
    if (tv_gpu_scene_get(renderer)) fog_enabled = 0;
    if (!properties || terrain->texture_count <= 0) {
        fprintf(stderr, "No level textures for the terrain atlas\n");
        return NULL;
    }
    /* The AI mode needs the genuine level-4x model: without it the atlas
       keeps the original textures (the level-2x flow is retired). The UI
       models are unaffected. */
    if (ai_textures && !tv_ai_scale_level_4x_available()) {
        fprintf(stderr, "AI upscaler: no level 4x model "
                        "(assets/ai/level-4x.*); keeping the original textures\n");
        ai_textures = 0;
    }
    const int ai_cell = ai_textures ? TV_TILE_SIZE * 4 : TV_TILE_SIZE;
    if (ai_textures && budget < ai_cell) {
        fprintf(stderr, "AI texture atlas for %s exceeds the renderer limit; "
                        "keeping the original textures\n", level_name);
        ai_textures = 0;
    }
    /* The cache name carries the layout version: the v3 layout splits the
       atlas per the model's cell size, so v2 atlases regenerate. */
    if (ai_textures) snprintf(cache_prefix, sizeof(cache_prefix), "level-v3-%s", level_name);
    else cache_prefix[0] = 0;
    /* The plan derives everything from the budget and the model's cell. */
    plan_splits(columns, fog_rows, budget, ai_textures ? ai_cell : TV_TILE_SIZE,
                &cells_per_split_x, &split_count_x, &cells_per_split_y, &split_count_y);
    atlas = (TvTerrainAtlas *)calloc(1, sizeof(*atlas));
    if (!atlas) { fprintf(stderr, "Cannot allocate the terrain atlas\n"); return NULL; }
    atlas->splits = (SDL_Texture **)calloc((size_t)split_count_x * split_count_y,
                                            sizeof(*atlas->splits));
    if (!atlas->splits) {
        fprintf(stderr, "Cannot allocate the atlas split list\n");
        free(atlas);
        return NULL;
    }
    atlas->split_count_x = split_count_x;
    atlas->split_count_y = split_count_y;
    atlas->cells_per_split_x = cells_per_split_x;
    atlas->cells_per_split_y = cells_per_split_y;
    atlas->columns = columns;
    atlas->fog_rows = fog_rows;
    atlas->cell = (float)(ai_textures ? ai_cell : TV_TILE_SIZE);
    terrain_atlas_cell = atlas->cell;
    for (split_y = 0; split_y < split_count_y; ++split_y) {
        for (split_x = 0; split_x < split_count_x; ++split_x) {
            int split_columns = columns - split_x * cells_per_split_x;
            int split_rows = fog_rows - split_y * cells_per_split_y;
            const int cell = (int)atlas->cell;
            const int width = split_columns * cell, height = split_rows * cell;
            const int split = split_y * split_count_x + split_x;
            const int first_column = split_x * cells_per_split_x;
            SDL_Surface *surface;
            SDL_Texture *texture = NULL;
            int loaded = 0;
            if (split_columns > cells_per_split_x) split_columns = cells_per_split_x;
            if (split_rows > cells_per_split_y) split_rows = cells_per_split_y;
            surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
            if (!surface) {
                fprintf(stderr, "Cannot allocate terrain atlas split: %s\n", SDL_GetError());
                tv_terrain_atlas_free(atlas);
                return NULL;
            }
            /* The fresh surface is not zeroed: the virtual cells past the
               level's last texture stay transparent black, so the cache and
               the GPU never carry noise. */
            memset(surface->pixels, 0, (size_t)height * surface->pitch);
            if (ai_textures) {
                /* The per-split cache: every split is its own PNG, loaded by
                   exact size so a stale or partial cache never mixes in. */
                char cache_name[96];
                SDL_Surface *cached;
                snprintf(cache_name, sizeof(cache_name), "%s-%d-%d",
                         cache_prefix, split_x, split_y);
                cached = tv_texture_cache_load(cache_name);
                if (cached && cached->w == width && cached->h == height) {
                    texture = tv_gpu_texture_from_surface_flat(renderer, cached);
                    if (texture) loaded = 1;
                    else fprintf(stderr, "Cannot use the cached AI atlas split: %s\n",
                                 SDL_GetError());
                }
                if (cached) SDL_DestroySurface(cached);
                if (!loaded) {
                    int ok = 1, local_row, local_column;
                    for (local_row = 0; local_row < split_rows && ok; ++local_row) {
                        const int fog_row = split_y * cells_per_split_y + local_row;
                        const int texture_row = fog_row / TV_FOG_LEVELS;
                        const int level = fog_row % TV_FOG_LEVELS;
                        if (ai_textures && level == 0) {
                            /* The AI row: the level model's batched one-pass
                               upscale fills this whole split row. */
                            ok = fill_ai_row(surface, terrain, columns,
                                             terrain->texture_count, texture_row,
                                             local_row, split_columns, first_column,
                                             cell, fog_enabled);
                        } else for (local_column = 0; local_column < split_columns; ++local_column) {
                            const size_t i = (size_t)texture_row * columns
                                             + (size_t)(first_column + local_column);
                            if (i >= (size_t)terrain->texture_count) continue;
                            blit_cell(surface, local_column, local_row, level,
                                      terrain->textures + i * TV_TILE_SIZE * TV_TILE_SIZE,
                                      terrain, fog_enabled, cell);
                        }
                    }
                    if (ok && !tv_texture_cache_store(cache_name, surface))
                        fprintf(stderr, "The AI atlas split of %s will regenerate next time\n",
                                level_name);
                    if (ok) texture = tv_gpu_texture_from_surface_flat(renderer, surface);
                }
            } else {
                /* The original atlas: every fog row is a plain nearest copy
                   straight into the split. */
                int ok = 1, local_row, local_column;
                for (local_row = 0; local_row < split_rows && ok; ++local_row) {
                    const int fog_row = split_y * cells_per_split_y + local_row;
                    const int texture_row = fog_row / TV_FOG_LEVELS;
                    const int level = fog_row % TV_FOG_LEVELS;
                    for (local_column = 0; local_column < split_columns; ++local_column) {
                        const size_t i = (size_t)texture_row * columns
                                         + (size_t)(first_column + local_column);
                        if (i >= (size_t)terrain->texture_count) continue;
                        blit_cell(surface, local_column, local_row, level,
                                  terrain->textures + i * TV_TILE_SIZE * TV_TILE_SIZE,
                                  terrain, fog_enabled, cell);
                    }
                }
                if (ok) texture = tv_gpu_texture_from_surface_flat(renderer, surface);
            }
            SDL_DestroySurface(surface);
            if (!texture || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)) {
                fprintf(stderr, "Cannot create terrain atlas split: %s\n", SDL_GetError());
                if (texture) SDL_DestroyTexture(texture);
                tv_terrain_atlas_free(atlas);
                return NULL;
            }
            atlas->splits[split] = texture;
        }
    }
    return atlas;
}

int tv_sky_load(const char *path, const char *level_name, SDL_Renderer *renderer, TvTerrain *terrain, SDL_Texture **sky)
{
    TvPod pod = {0};
    TextFile level = {0};
    char name[33], line[128], sky_name[33] = {0}, palette_name[33] = {0};
    unsigned char pixels[4096], palette[768];
    const TvPodEntry *entry;
    int i, ok = 0;
    if (!tv_pod_read(path, &pod)) { fprintf(stderr, "Cannot open sky archive: %s\n", path); goto done; }
    if (!tv_resource_name(name, "LEVELS\\", level_name)
        || !tv_read_text(path, &pod, name, &level)) goto done;
    for (i = 0; i <= 11; ++i) {
        if (!tv_next_line(&level, line, sizeof(line))) {
            fprintf(stderr, "Invalid level sky descriptor\n");
            goto done;
        }
        if (i == 10 && !tv_resource_name(sky_name, "ART\\", line)) goto done;
        if (i == 11 && !tv_resource_name(palette_name, "ART\\", line)) goto done;
    }
    strcpy(name, sky_name);
    entry = tv_pod_find(&pod, name);
    if (!strcmp(sky_name, "ART\\STARS.VOX") && entry && !entry->size) {
        memset(pixels, 0, sizeof(pixels));
        memset(palette, 0, sizeof(palette));
        terrain->star_sky = 1;
        tv_terrain_apply_sky_palette(terrain, palette);
        tv_terrain_skylight(terrain, pixels, palette);
        *sky = tv_texture_indexed(renderer, pixels, 64, 64, palette, 0, 1);
        ok = *sky != NULL;
        goto done;
    }
    if (!entry || entry->size != sizeof(pixels)
        || !tv_pod_read_entry(path, entry, pixels, sizeof(pixels))) {
        fprintf(stderr, "Cannot load sky texture: %s\n", name); goto done;
    }
    entry = tv_pod_find(&pod, palette_name);
    if (!entry || entry->size != sizeof(palette)
        || !tv_pod_read_entry(path, entry, palette, sizeof(palette))) {
        fprintf(stderr, "Cannot load sky palette: %s\n", palette_name); goto done;
    }
    tv_terrain_apply_sky_palette(terrain, palette);
    memcpy(palette + 240 * 3, palette + 192 * 3, 16 * 3);
    tv_terrain_skylight(terrain, pixels, palette);
    *sky = tv_texture_indexed(renderer, pixels, 64, 64, palette, 0, 1);
    ok = *sky != NULL;
done:
    free(level.data);
    tv_pod_free(&pod);
    return ok;
}