/* The terrain atlas and sky loader: single level tile textures (64x64
   original `orig_` or 256x256 4x AI upscaled `up_`) are compressed in memory
   to BC7 via bc7enc, cached per level as individual .dds files, and packed
   directly into split BC7 GPU atlas textures capped at 8192x8192. On the GPU
   path volumetric fog runs in a shader, so each texture row occupies a single
   atlas row (no 16x fog-row duplication); the legacy software fallback keeps
   TV_FOG_LEVELS fog rows per texture row. */
#include "terrain_atlas.h"
#include "model_render.h"
#include "texture.h"
#include "ai_scale.h"
#include "bc7_cache.h"
#include "text_resource.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TV_ATLAS_COLUMNS = 16 };
enum { TV_ATLAS_MIN_BUDGET = TV_TILE_SIZE * 4 };
enum { TV_ATLAS_MAX_BUDGET = 8192 };

static float terrain_atlas_cell = TV_TILE_SIZE;

float tv_terrain_atlas_cell(void)
{
    return terrain_atlas_cell;
}

void tv_terrain_atlas_free(TvTerrainAtlas *atlas)
{
    int i, count;
    if (!atlas) return;
    if (atlas->array_device) {
        if (atlas->normal_array)
            SDL_ReleaseGPUTexture(atlas->array_device, atlas->normal_array);
        if (atlas->roughness_array)
            SDL_ReleaseGPUTexture(atlas->array_device, atlas->roughness_array);
        if (atlas->height_array)
            SDL_ReleaseGPUTexture(atlas->array_device, atlas->height_array);
        if (atlas->array_texture)
            SDL_ReleaseGPUTexture(atlas->array_device, atlas->array_texture);
    }
    count = atlas->split_count_x * atlas->split_count_y;
    if (atlas->splits) {
        for (i = 0; i < count; ++i)
            if (atlas->splits[i]) SDL_DestroyTexture(atlas->splits[i]);
        free(atlas->splits);
    }
    free(atlas);
}

/* Nearest copy of one indexed tile cell into an RGBA32 surface at `cell`
   texels per side: used for legacy software fog rows and as fallback if AI
   inference fails on a tile. */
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

static void fill_strip_cell(SDL_Surface *strip, const TvTerrain *terrain,
                            size_t tile_index, unsigned cell, int fog_enabled)
{
    const int tile = TV_TILE_SIZE, pad = tv_terrain_atlas_strip_pad();
    const int stride = tv_terrain_atlas_strip_stride();
    const unsigned char *indices = terrain->textures + tile_index * tile * tile;
    SDL_Rect interior = tv_terrain_atlas_strip_interior(cell);
    int window_x = interior.x - pad;
    for (int y = 0; y < stride; ++y) {
        unsigned char *out = (unsigned char *)strip->pixels + (size_t)y * strip->pitch
                             + (size_t)window_x * 4;
        int ly = y - pad;
        if (ly < 0) ly = 0;
        if (ly >= tile) ly = tile - 1;
        for (int x = 0; x < stride; ++x) {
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

SDL_Surface *tv_terrain_atlas_strip(const TvTerrain *terrain, size_t first,
                                     unsigned cells, int fog_enabled)
{
    const int stride = tv_terrain_atlas_strip_stride();
    SDL_Surface *strip = SDL_CreateSurface((int)cells * stride, stride, SDL_PIXELFORMAT_RGBA32);
    unsigned cell;
    if (!strip) {
        fprintf(stderr, "Cannot allocate the AI strip: %s\n", SDL_GetError());
        return NULL;
    }
    for (cell = 0; cell < cells; ++cell)
        fill_strip_cell(strip, terrain, first + (size_t)cell, cell, fog_enabled);
    return strip;
}

static SDL_Surface *build_strip_indices(const TvTerrain *terrain, const size_t *indices,
                                        unsigned cells, int fog_enabled)
{
    const int stride = tv_terrain_atlas_strip_stride();
    SDL_Surface *strip = SDL_CreateSurface((int)cells * stride, stride, SDL_PIXELFORMAT_RGBA32);
    unsigned cell;
    if (!strip) {
        fprintf(stderr, "Cannot allocate the AI strip: %s\n", SDL_GetError());
        return NULL;
    }
    for (cell = 0; cell < cells; ++cell)
        fill_strip_cell(strip, terrain, indices[cell], cell, fog_enabled);
    return strip;
}

static void tile_cache_name(const TvTerrain *terrain, size_t index, char out[48])
{
    if (index < TV_MAX_TEXTURES && terrain->texture_names[index][0] != '\0')
        snprintf(out, 48, "%s", terrain->texture_names[index]);
    else
        snprintf(out, 48, "tile_%03zu", index);
}

static void free_bc7_tiles(TvBc7Image *tiles, size_t count)
{
    if (!tiles) return;
    for (size_t i = 0; i < count; ++i) tv_bc7_free(&tiles[i]);
    free(tiles);
}

/* Loads or generates single BC7 tiles for every texture in the level.
   AI mode caches 256x256 tiles prefixed with `up_`; original mode caches
   64x64 tiles prefixed with `orig_`. If AI mode has cache misses and the
   level-4x model is unavailable, falls back cleanly to original (`orig_`). */
static TvBc7Image *prepare_bc7_tiles(const TvTerrain *terrain, const char *level_name,
                                     int fog_enabled, int *ai_textures)
{
    const size_t count = terrain->texture_count;
    TvBc7Image *tiles = (TvBc7Image *)calloc(count, sizeof(*tiles));
    size_t *missing = NULL;
    size_t missing_count = 0;
    if (!tiles) {
        fprintf(stderr, "Cannot allocate BC7 tile table\n");
        return NULL;
    }

    if (*ai_textures) {
        const int cell = TV_TILE_SIZE * 4;
        const int mips = tv_bc7_mip_count(cell, cell);
        missing = (size_t *)malloc(count * sizeof(*missing));
        if (!missing) {
            fprintf(stderr, "Cannot allocate AI miss list\n");
            free_bc7_tiles(tiles, count);
            return NULL;
        }
        for (size_t i = 0; i < count; ++i) {
            char name[48];
            tile_cache_name(terrain, i, name);
            if (!tv_texture_cache_load_bc7(level_name, "up_", name, &tiles[i])
                || tiles[i].width != cell || tiles[i].height != cell
                || tiles[i].mip_levels != mips) {
                tv_bc7_free(&tiles[i]);
                missing[missing_count++] = i;
            }
        }
        if (missing_count > 0 && !tv_ai_scale_level_4x_available()) {
            fprintf(stderr, "AI upscaler: no level 4x model "
                            "(assets/ai/level-4x.*); keeping the original textures\n");
            for (size_t i = 0; i < count; ++i) tv_bc7_free(&tiles[i]);
            free(missing);
            missing = NULL;
            *ai_textures = 0;
        } else if (missing_count > 0) {
            const int stride = tv_terrain_atlas_strip_stride();
            unsigned batch_cells = (unsigned)(TV_AI_MAX_INPUT_SIDE / (stride * 2));
            size_t offset = 0;
            if (batch_cells < 1) batch_cells = 1;
            while (offset < missing_count) {
                unsigned in_batch = batch_cells;
                if ((size_t)in_batch > missing_count - offset)
                    in_batch = (unsigned)(missing_count - offset);
                SDL_Surface *strip = build_strip_indices(terrain, missing + offset,
                                                         in_batch, fog_enabled);
                SDL_Surface *upscaled = strip ? tv_ai_scale_level_4x(strip) : NULL;
                for (unsigned c = 0; c < in_batch; ++c) {
                    const size_t idx = missing[offset + c];
                    SDL_Surface *tile_surface = SDL_CreateSurface(cell, cell, SDL_PIXELFORMAT_RGBA32);
                    int ok = 0;
                    if (!tile_surface) {
                        fprintf(stderr, "Cannot allocate upscaled tile surface: %s\n", SDL_GetError());
                        SDL_DestroySurface(upscaled);
                        SDL_DestroySurface(strip);
                        free(missing);
                        free_bc7_tiles(tiles, count);
                        return NULL;
                    }
                    if (upscaled) {
                        SDL_Rect src = tv_terrain_atlas_strip_interior_4x(c);
                        SDL_Rect dst = {0, 0, cell, cell};
                        ok = SDL_BlitSurface(upscaled, &src, tile_surface, &dst) ? 1 : 0;
                    } else {
                        blit_cell(tile_surface, 0, 0, 0,
                                  terrain->textures + idx * TV_TILE_SIZE * TV_TILE_SIZE,
                                  terrain, fog_enabled, cell);
                        ok = 1;
                    }
                    if (!ok || !tv_bc7_encode_surface_mips(tile_surface, &tiles[idx])) {
                        fprintf(stderr, "Cannot BC7-encode upscaled tile %zu\n", idx);
                        SDL_DestroySurface(tile_surface);
                        SDL_DestroySurface(upscaled);
                        SDL_DestroySurface(strip);
                        free(missing);
                        free_bc7_tiles(tiles, count);
                        return NULL;
                    }
                    if (upscaled && level_name && *level_name) {
                        char name[48];
                        tile_cache_name(terrain, idx, name);
                        tv_texture_cache_store_bc7(level_name, "up_", name, &tiles[idx]);
                    }
                    SDL_DestroySurface(tile_surface);
                }
                SDL_DestroySurface(upscaled);
                SDL_DestroySurface(strip);
                offset += in_batch;
            }
        }
        free(missing);
    }

    if (!*ai_textures) {
        const int cell = TV_TILE_SIZE;
        const int mips = tv_bc7_mip_count(cell, cell);
        SDL_Surface *tile_surface = SDL_CreateSurface(cell, cell, SDL_PIXELFORMAT_RGBA32);
        if (!tile_surface) {
            fprintf(stderr, "Cannot allocate original tile surface: %s\n", SDL_GetError());
            free_bc7_tiles(tiles, count);
            return NULL;
        }
        for (size_t i = 0; i < count; ++i) {
            char name[48];
            tile_cache_name(terrain, i, name);
            if (tv_texture_cache_load_bc7(level_name, "orig_", name, &tiles[i])
                && tiles[i].width == cell && tiles[i].height == cell
                && tiles[i].mip_levels == mips) {
                continue;
            }
            tv_bc7_free(&tiles[i]);
            blit_cell(tile_surface, 0, 0, 0,
                      terrain->textures + i * TV_TILE_SIZE * TV_TILE_SIZE,
                      terrain, fog_enabled, cell);
            if (!tv_bc7_encode_surface_mips(tile_surface, &tiles[i])) {
                fprintf(stderr, "Cannot BC7-encode original tile %zu\n", i);
                SDL_DestroySurface(tile_surface);
                free_bc7_tiles(tiles, count);
                return NULL;
            }
            if (level_name && *level_name)
                tv_texture_cache_store_bc7(level_name, "orig_", name, &tiles[i]);
        }
        SDL_DestroySurface(tile_surface);
    }

    return tiles;
}

static const char *pbr_cache_prefix(int ai_textures, TvAiPbrMap map)
{
    static const char *const kOrigPrefixes[TV_AI_PBR_COUNT] = {
        "orig_norm_", "orig_rough_", "orig_height_"
    };
    static const char *const kUpPrefixes[TV_AI_PBR_COUNT] = {
        "up_norm_", "up_rough_", "up_height_"
    };
    if (map < 0 || map >= TV_AI_PBR_COUNT) return NULL;
    return ai_textures ? kUpPrefixes[map] : kOrigPrefixes[map];
}

/* Copies one decoded RGBA32 tile into a clamp-to-edge padded strip cell so
   SPAN's convolutional receptive field never sees neighbour tiles. */
static void fill_pbr_strip_cell(SDL_Surface *strip, const SDL_Surface *tile,
                                unsigned cell_idx, int cell, int pad)
{
    const int stride = cell + pad * 2;
    const int origin_x = (int)cell_idx * stride;
    for (int y = 0; y < stride; ++y) {
        int sy = y - pad;
        if (sy < 0) sy = 0;
        if (sy >= cell) sy = cell - 1;
        const unsigned char *srow = (const unsigned char *)tile->pixels
            + (size_t)sy * (size_t)tile->pitch;
        unsigned char *drow = (unsigned char *)strip->pixels
            + (size_t)y * (size_t)strip->pitch + (size_t)origin_x * 4u;
        for (int x = 0; x < stride; ++x) {
            int sx = x - pad;
            if (sx < 0) sx = 0;
            if (sx >= cell) sx = cell - 1;
            memcpy(drow + (size_t)x * 4u, srow + (size_t)sx * 4u, 4u);
        }
    }
}

/* Loads or generates one optional PBR 2D texture array (normal, roughness, or
   height) for the active tile set (`orig_` or `up_`). Returns NULL cleanly if
   cache misses exist and the corresponding SPAN model is absent. */
static SDL_GPUTexture *prepare_pbr_array(SDL_Renderer *renderer, const TvTerrain *terrain,
                                         const char *level_name, int ai_textures, int cell,
                                         const TvBc7Image *albedo_tiles,
                                         SDL_Surface **decoded_albedo, TvAiPbrMap map)
{
    const char *pbr_env = getenv("TV_AI_PBR");
    const char *prefix = pbr_cache_prefix(ai_textures, map);
    const size_t count = terrain->texture_count;
    const int mips = tv_bc7_mip_count(cell, cell);
    TvBc7Image *pbr_tiles = NULL;
    size_t *missing = NULL;
    size_t missing_count = 0;
    SDL_GPUTexture *gpu_array = NULL;

    if ((pbr_env && !strcmp(pbr_env, "0")) || !prefix || count == 0) return NULL;

    pbr_tiles = (TvBc7Image *)calloc(count, sizeof(*pbr_tiles));
    missing = (size_t *)malloc(count * sizeof(*missing));
    if (!pbr_tiles || !missing) {
        free(missing);
        free_bc7_tiles(pbr_tiles, count);
        return NULL;
    }

    for (size_t i = 0; i < count; ++i) {
        char name[48];
        tile_cache_name(terrain, i, name);
        if (!tv_texture_cache_load_bc7(level_name, prefix, name, &pbr_tiles[i])
            || pbr_tiles[i].width != cell || pbr_tiles[i].height != cell
            || pbr_tiles[i].mip_levels != mips) {
            tv_bc7_free(&pbr_tiles[i]);
            missing[missing_count++] = i;
        }
    }

    if (missing_count > 0) {
        if (!tv_ai_pbr_available(map)) {
            free(missing);
            free_bc7_tiles(pbr_tiles, count);
            return NULL;
        }
        /* 32-texel clamp pad exceeds SPAN's ~20px receptive-field radius. */
        const int pad = 32;
        const int stride = cell + pad * 2;
        unsigned batch_cells = (unsigned)(TV_AI_MAX_INPUT_SIDE / stride);
        size_t offset = 0;
        if (batch_cells < 1) batch_cells = 1;
        while (offset < missing_count) {
            unsigned in_batch = batch_cells;
            if ((size_t)in_batch > missing_count - offset)
                in_batch = (unsigned)(missing_count - offset);
            SDL_Surface *strip = SDL_CreateSurface((int)in_batch * stride, stride,
                                                   SDL_PIXELFORMAT_RGBA32);
            if (!strip) {
                free(missing);
                free_bc7_tiles(pbr_tiles, count);
                return NULL;
            }
            for (unsigned c = 0; c < in_batch; ++c) {
                const size_t idx = missing[offset + c];
                if (!decoded_albedo[idx])
                    decoded_albedo[idx] = tv_bc7_decode_surface(&albedo_tiles[idx]);
                if (!decoded_albedo[idx]) {
                    SDL_DestroySurface(strip);
                    free(missing);
                    free_bc7_tiles(pbr_tiles, count);
                    return NULL;
                }
                fill_pbr_strip_cell(strip, decoded_albedo[idx], c, cell, pad);
            }
            SDL_Surface *generated = tv_ai_pbr_generate(strip, map);
            if (!generated) {
                SDL_DestroySurface(strip);
                free(missing);
                free_bc7_tiles(pbr_tiles, count);
                return NULL;
            }
            const int out_scale = generated->w / strip->w;
            for (unsigned c = 0; c < in_batch; ++c) {
                const size_t idx = missing[offset + c];
                SDL_Surface *tile_surface = SDL_CreateSurface(cell, cell, SDL_PIXELFORMAT_RGBA32);
                if (!tile_surface) {
                    SDL_DestroySurface(generated);
                    SDL_DestroySurface(strip);
                    free(missing);
                    free_bc7_tiles(pbr_tiles, count);
                    return NULL;
                }
                SDL_Rect src = {
                    ((int)c * stride + pad) * out_scale,
                    pad * out_scale,
                    cell * out_scale,
                    cell * out_scale
                };
                SDL_Rect dst = {0, 0, cell, cell};
                int ok = out_scale == 1
                    ? (SDL_BlitSurface(generated, &src, tile_surface, &dst) ? 1 : 0)
                    : (SDL_BlitSurfaceScaled(generated, &src, tile_surface, &dst,
                                             SDL_SCALEMODE_LINEAR) ? 1 : 0);
                if (ok) {
                    ok = (map == TV_AI_PBR_NORMAL)
                        ? tv_bc7_encode_surface_normal_mips(tile_surface, &pbr_tiles[idx])
                        : tv_bc7_encode_surface_linear_mips(tile_surface, &pbr_tiles[idx]);
                }
                if (ok && level_name && *level_name) {
                    char name[48];
                    tile_cache_name(terrain, idx, name);
                    tv_texture_cache_store_bc7(level_name, prefix, name, &pbr_tiles[idx]);
                }
                SDL_DestroySurface(tile_surface);
                if (!ok) {
                    SDL_DestroySurface(generated);
                    SDL_DestroySurface(strip);
                    free(missing);
                    free_bc7_tiles(pbr_tiles, count);
                    return NULL;
                }
            }
            SDL_DestroySurface(generated);
            SDL_DestroySurface(strip);
            offset += in_batch;
        }
    }
    free(missing);

    TvGpuBc7Layer *layers = (TvGpuBc7Layer *)malloc(count * sizeof(*layers));
    if (layers) {
        SDL_GPUDevice *unused_device = NULL;
        for (size_t i = 0; i < count; ++i) {
            layers[i].blocks = pbr_tiles[i].blocks;
            layers[i].size = pbr_tiles[i].size;
        }
        gpu_array = tv_gpu_texture_from_bc7_array(renderer, cell, cell, mips,
                                                  layers, count, &unused_device);
        free(layers);
    }
    free_bc7_tiles(pbr_tiles, count);
    return gpu_array;
}

/* --- The split plan -------------------------------------------------------
   The virtual atlas (columns x fog_rows cells of `cell` texels) chops into
   splits of at most `budget` texels per side (capped at 8192x8192). */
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

TvTerrainAtlas *tv_terrain_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
                                 int fog_enabled, const char *level_name, int ai_textures)
{
    SDL_PropertiesID properties = SDL_GetRendererProperties(renderer);
    int max_texture_size = (int)SDL_GetNumberProperty(properties,
        SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    const int is_gpu = tv_gpu_scene_get(renderer) != NULL;
    const int use_bc7 = is_gpu && tv_gpu_supports_bc7(renderer);
    const int columns = TV_ATLAS_COLUMNS;
    const int texture_rows = (int)((terrain->texture_count + columns - 1) / columns);
    const int fog_levels = is_gpu ? 1 : TV_FOG_LEVELS;
    const int fog_rows = texture_rows * fog_levels;
    int budget = max_texture_size > TV_ATLAS_MIN_BUDGET
        ? max_texture_size : TV_ATLAS_MIN_BUDGET;
    int cells_per_split_x, split_count_x, cells_per_split_y, split_count_y;
    TvBc7Image *tiles = NULL;
    TvTerrainAtlas *atlas = NULL;
    int cell, split_x, split_y;

    if (budget > TV_ATLAS_MAX_BUDGET) budget = TV_ATLAS_MAX_BUDGET;
    if (is_gpu) fog_enabled = 0;
    if (!properties || terrain->texture_count <= 0) {
        fprintf(stderr, "No level textures for the terrain atlas\n");
        return NULL;
    }
    if (ai_textures && budget < TV_TILE_SIZE * 4) {
        fprintf(stderr, "AI texture atlas for %s exceeds the renderer limit; "
                        "keeping the original textures\n", level_name ? level_name : "");
        ai_textures = 0;
    }

    tiles = prepare_bc7_tiles(terrain, level_name, fog_enabled, &ai_textures);
    if (!tiles) return NULL;

    cell = ai_textures ? TV_TILE_SIZE * 4 : TV_TILE_SIZE;
    atlas = (TvTerrainAtlas *)calloc(1, sizeof(*atlas));
    if (!atlas) {
        fprintf(stderr, "Cannot allocate the terrain atlas\n");
        free_bc7_tiles(tiles, terrain->texture_count);
        return NULL;
    }
    atlas->columns = columns;
    atlas->fog_rows = fog_rows;
    atlas->fog_levels = fog_levels;
    atlas->cell = (float)cell;
    terrain_atlas_cell = atlas->cell;

    if (use_bc7) {
        /* Mipmapped BC7 2D texture array: one layer per level tile, full Kaiser
           mip chain per tile, zero cross-tile bleed and one GPU texture bind. */
        const int mips = tv_bc7_mip_count(cell, cell);
        TvGpuBc7Layer *layers = (TvGpuBc7Layer *)malloc(terrain->texture_count * sizeof(*layers));
        if (!layers) {
            fprintf(stderr, "Cannot allocate BC7 2D array layer table\n");
            free(atlas);
            free_bc7_tiles(tiles, terrain->texture_count);
            return NULL;
        }
        for (size_t i = 0; i < terrain->texture_count; ++i) {
            layers[i].blocks = tiles[i].blocks;
            layers[i].size = tiles[i].size;
        }
        atlas->array_texture = tv_gpu_texture_from_bc7_array(renderer, cell, cell, mips,
                                                             layers, terrain->texture_count,
                                                             &atlas->array_device);
        free(layers);
        if (!atlas->array_texture) {
            free_bc7_tiles(tiles, terrain->texture_count);
            free(atlas);
            return NULL;
        }
        atlas->array_layers = (int)terrain->texture_count;
        atlas->array_mips = mips;

        /* Optional SPAN PBR 2D arrays (normal, roughness, height), cached per
           tile under `orig_` or `up_` prefixes. Missing models leave their
           array NULL so the shader falls back to neutral defaults. */
        {
            SDL_Surface **decoded = (SDL_Surface **)calloc(terrain->texture_count, sizeof(*decoded));
            if (decoded) {
                atlas->normal_array = prepare_pbr_array(renderer, terrain, level_name, ai_textures,
                                                        cell, tiles, decoded, TV_AI_PBR_NORMAL);
                atlas->roughness_array = prepare_pbr_array(renderer, terrain, level_name, ai_textures,
                                                           cell, tiles, decoded, TV_AI_PBR_ROUGHNESS);
                atlas->height_array = prepare_pbr_array(renderer, terrain, level_name, ai_textures,
                                                        cell, tiles, decoded, TV_AI_PBR_HEIGHT);
                for (size_t i = 0; i < terrain->texture_count; ++i)
                    if (decoded[i]) SDL_DestroySurface(decoded[i]);
                free(decoded);
            }
        }
        free_bc7_tiles(tiles, terrain->texture_count);
        return atlas;
    }

    plan_splits(columns, fog_rows, budget, cell,
                &cells_per_split_x, &split_count_x, &cells_per_split_y, &split_count_y);
    atlas->splits = (SDL_Texture **)calloc((size_t)split_count_x * split_count_y,
                                            sizeof(*atlas->splits));
    if (!atlas->splits) {
        fprintf(stderr, "Cannot allocate the atlas split list\n");
        free(atlas);
        free_bc7_tiles(tiles, terrain->texture_count);
        return NULL;
    }
    atlas->split_count_x = split_count_x;
    atlas->split_count_y = split_count_y;
    atlas->cells_per_split_x = cells_per_split_x;
    atlas->cells_per_split_y = cells_per_split_y;

    for (split_y = 0; split_y < split_count_y; ++split_y) {
        for (split_x = 0; split_x < split_count_x; ++split_x) {
            int split_columns = columns - split_x * cells_per_split_x;
            int split_rows = fog_rows - split_y * cells_per_split_y;
            const int split = split_y * split_count_x + split_x;
            const int first_column = split_x * cells_per_split_x;
            SDL_Texture *texture = NULL;
            if (split_columns > cells_per_split_x) split_columns = cells_per_split_x;
            if (split_rows > cells_per_split_y) split_rows = cells_per_split_y;
            const int width = split_columns * cell, height = split_rows * cell;

            if (use_bc7) {
                const size_t max_regions = (size_t)split_columns * (size_t)split_rows;
                TvGpuBc7Region *regions = (TvGpuBc7Region *)malloc(max_regions * sizeof(*regions));
                size_t region_count = 0;
                if (!regions) {
                    fprintf(stderr, "Cannot allocate BC7 atlas region list\n");
                    free_bc7_tiles(tiles, terrain->texture_count);
                    tv_terrain_atlas_free(atlas);
                    return NULL;
                }
                for (int local_row = 0; local_row < split_rows; ++local_row) {
                    const int texture_row = split_y * cells_per_split_y + local_row;
                    for (int local_column = 0; local_column < split_columns; ++local_column) {
                        const size_t i = (size_t)texture_row * (size_t)columns
                                         + (size_t)(first_column + local_column);
                        if (i >= terrain->texture_count) continue;
                        regions[region_count++] = (TvGpuBc7Region){
                            .x = local_column * cell,
                            .y = local_row * cell,
                            .width = tiles[i].width,
                            .height = tiles[i].height,
                            .blocks = tiles[i].blocks,
                            .size = tiles[i].size
                        };
                    }
                }
                texture = tv_gpu_texture_from_bc7_atlas(renderer, width, height,
                                                        regions, region_count);
                free(regions);
            } else {
                /* Fallback for non-BC7 GPUs or the legacy software renderer:
                   decode the single BC7 tiles into the split surface. */
                SDL_Surface *surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
                int ok = 1;
                if (!surface) {
                    fprintf(stderr, "Cannot allocate terrain atlas split: %s\n", SDL_GetError());
                    free_bc7_tiles(tiles, terrain->texture_count);
                    tv_terrain_atlas_free(atlas);
                    return NULL;
                }
                memset(surface->pixels, 0, (size_t)height * (size_t)surface->pitch);
                for (int local_row = 0; local_row < split_rows && ok; ++local_row) {
                    const int fog_row = split_y * cells_per_split_y + local_row;
                    const int texture_row = fog_row / fog_levels;
                    const int level = fog_row % fog_levels;
                    for (int local_column = 0; local_column < split_columns && ok; ++local_column) {
                        const size_t i = (size_t)texture_row * (size_t)columns
                                         + (size_t)(first_column + local_column);
                        if (i >= terrain->texture_count) continue;
                        if (level == 0) {
                            SDL_Surface *decoded = tv_bc7_decode_surface(&tiles[i]);
                            if (!decoded) {
                                ok = 0;
                            } else {
                                SDL_Rect dst = {local_column * cell, local_row * cell, cell, cell};
                                if (!SDL_BlitSurface(decoded, NULL, surface, &dst)) ok = 0;
                                SDL_DestroySurface(decoded);
                            }
                        } else {
                            blit_cell(surface, local_column, local_row, level,
                                      terrain->textures + i * TV_TILE_SIZE * TV_TILE_SIZE,
                                      terrain, fog_enabled, cell);
                        }
                    }
                }
                if (ok) texture = tv_gpu_texture_from_surface_flat(renderer, surface);
                SDL_DestroySurface(surface);
            }

            if (!texture || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)) {
                fprintf(stderr, "Cannot create terrain atlas split: %s\n", SDL_GetError());
                if (texture) SDL_DestroyTexture(texture);
                free_bc7_tiles(tiles, terrain->texture_count);
                tv_terrain_atlas_free(atlas);
                return NULL;
            }
            atlas->splits[split] = texture;
        }
    }

    free_bc7_tiles(tiles, terrain->texture_count);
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
