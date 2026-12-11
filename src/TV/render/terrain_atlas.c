/* The terrain atlas and sky loader, split from game.c per the clean-code
   pass: the level tile textures (with their fog rows) assemble into one GPU
   upload, optionally through the AI 2x upscaler with a PNG cache, and the
   sky archive provides the sky bitmap and palette. */
#include "terrain_atlas.h"
#include "../gameplay/flight.h"
#include "model_render.h"
#include "texture.h"
#include "ai_scale.h"
#include "text_resource.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The terrain atlas: 16 columns of tile textures, each with its fog rows.
   The optional AI texture mode doubles the cell: the first fog row of every
   cell runs through the AI 2x upscaler (cached per level as a PNG) while
   the other fog rows keep the original pixels at 2x, since the GPU path
   only samples the first row. */
enum { TV_ATLAS_COLUMNS = 16 };
static float terrain_atlas_cell = TV_TILE_SIZE;

float tv_terrain_atlas_cell(void)
{
    return terrain_atlas_cell;
}

/* Nearest-2x copy of one indexed tile cell into the doubled atlas. */
static void blit_cell_2x(SDL_Surface *target, unsigned column, unsigned row, int level,
                         const unsigned char *indices, const TvTerrain *terrain, int fog_enabled)
{
    int side = (int)terrain_atlas_cell;
    unsigned char *base = (unsigned char *)target->pixels
        + ((size_t)row * TV_FOG_LEVELS + level) * side * target->pitch
        + (size_t)column * side * 4;
    for (int y = 0; y < side; ++y) {
        unsigned char *pixels = base + (size_t)y * target->pitch;
        const unsigned char *source = indices + (size_t)(y / 2) * TV_TILE_SIZE;
        for (int x = 0; x < side; ++x) {
            unsigned index = source[x / 2];
            if (fog_enabled) index = terrain->fog[level * TV_PALETTE_SIZE + index];
            memcpy(pixels + 4 * x, terrain->palette + index * 3, 3);
            pixels[4 * x + 3] = 255;
        }
    }
}

SDL_Texture *tv_terrain_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
                              int fog_enabled, const char *level_name, int ai_textures)
{
    SDL_Texture *original = NULL;
    SDL_PropertiesID properties = SDL_GetRendererProperties(renderer);
    int max_texture_size = (int)SDL_GetNumberProperty(properties, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    int columns = TV_ATLAS_COLUMNS, side = TV_TILE_SIZE, width, height;
    unsigned rows = (unsigned)(terrain->texture_count + columns - 1) / columns;
    SDL_Surface *surface;
    char cache_name[64];
    if (tv_gpu_scene_get(renderer)) fog_enabled = 0;
    if (!properties) return NULL;
    /* The AI atlas doubles the cells; levels whose doubled atlas would
       exceed the renderer limit keep the original textures. */
    if (ai_textures) {
        snprintf(cache_name, sizeof(cache_name), "level-%s", level_name);
        if ((int)(rows * TV_FOG_LEVELS * TV_TILE_SIZE * 2) > max_texture_size && max_texture_size) {
            fprintf(stderr, "AI texture atlas for %s exceeds the renderer limit; "
                            "keeping the original textures\n", level_name);
            ai_textures = 0;
        }
    } else cache_name[0] = 0;
    if (ai_textures) {
        SDL_Surface *cached = tv_texture_cache_load(cache_name);
        if (cached && cached->w == columns * TV_TILE_SIZE * 2
            && cached->h == (int)(rows * TV_FOG_LEVELS * TV_TILE_SIZE * 2)) {
            original = tv_gpu_texture_from_surface_mips(renderer, cached);
            SDL_DestroySurface(cached);
            if (original) {
                terrain_atlas_cell = TV_TILE_SIZE * 2;
                goto done;
            }
            fprintf(stderr, "Cannot use the cached AI texture atlas: %s\n", SDL_GetError());
        } else SDL_DestroySurface(cached);
    }
    side = ai_textures ? TV_TILE_SIZE * 2 : TV_TILE_SIZE;
    /* The cell size must be current before any cell is blitted. */
    terrain_atlas_cell = (float)side;
    width = columns * side;
    height = (int)(rows * TV_FOG_LEVELS) * side;
    surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) { fprintf(stderr, "Cannot allocate terrain atlas: %s\n", SDL_GetError()); return NULL; }
    for (unsigned row = 0; row < rows; ++row) {
        unsigned cells = terrain->texture_count - row * columns;
        if (cells > (unsigned)columns) cells = columns;
        if (ai_textures) {
            /* One level-model inference per atlas row: the row's source
               cells are assembled into a strip with clamp-to-edge padding
               (one source tile wide), so every cell upscales exactly as it
               would alone while the GPU processes one large input instead
               of many tiny ones. */
            const int tile = TV_TILE_SIZE;
            const int pad = tile;
            const int strip_w = cells * tile + 2 * pad, strip_h = tile + 2 * pad;
            SDL_Surface *strip = SDL_CreateSurface(strip_w, strip_h, SDL_PIXELFORMAT_RGBA32);
            SDL_Surface *upscaled = NULL;
            fprintf(stderr, "AI texture atlas: row %u/%u\n", row + 1, rows);
            if (strip) {
                for (int y = 0; y < strip_h; ++y) {
                    unsigned char *out = (unsigned char *)strip->pixels + (size_t)y * strip->pitch;
                    int ly = y - pad;
                    if (ly < 0) ly = 0;
                    if (ly >= tile) ly = tile - 1;
                    for (int x = 0; x < strip_w; ++x) {
                        int cx = x - pad, c, lx;
                        unsigned index;
                        const unsigned char *indices;
                        if (cx < 0) { c = 0; lx = 0; }
                        else {
                            c = cx / (tile + 2 * pad);
                            lx = cx - c * (tile + 2 * pad) - pad;
                            if (c >= (int)cells) { c = (int)cells - 1; lx = tile - 1; }
                            if (lx < 0) lx = 0;
                            if (lx >= tile) lx = tile - 1;
                        }
                        indices = terrain->textures
                            + (size_t)(row * columns + c) * tile * tile;
                        index = indices[ly * tile + lx];
                        if (fog_enabled) index = terrain->fog[index];
                        memcpy(out + 4 * x, terrain->palette + index * 3, 3);
                        out[4 * x + 3] = 255;
                    }
                }
                upscaled = tv_ai_scale_level_2x(strip);
            }
            for (unsigned c = 0; c < cells; ++c) {
                size_t i = row * columns + c;
                const unsigned char *indices = terrain->textures + i * tile * tile;
                if (upscaled) {
                    SDL_Rect src = {2 * pad + (int)c * 2 * (tile + 2 * pad), 2 * pad,
                                    tile * 2, tile * 2};
                    SDL_Rect dst = {(int)(c * side), (int)(row * TV_FOG_LEVELS) * side,
                                    side, side};
                    if (!SDL_BlitSurface(upscaled, &src, surface, &dst)) {
                        fprintf(stderr, "Cannot place the AI texture cell: %s\n", SDL_GetError());
                        SDL_DestroySurface(upscaled);
                        SDL_DestroySurface(strip);
                        SDL_DestroySurface(surface);
                        return NULL;
                    }
                } else {
                    /* The model is unavailable or the inference failed: the
                       nearest 2x copy keeps the atlas consistent. */
                    blit_cell_2x(surface, c, row, 0, indices, terrain, fog_enabled);
                }
                for (int level = 1; level < TV_FOG_LEVELS; ++level)
                    blit_cell_2x(surface, c, row, level, indices, terrain, fog_enabled);
            }
            SDL_DestroySurface(upscaled);
            SDL_DestroySurface(strip);
        } else {
            for (unsigned c = 0; c < cells; ++c) {
                size_t i = row * columns + c;
                const unsigned char *indices = terrain->textures + i * side * side;
                for (int level = 0; level < TV_FOG_LEVELS; ++level) {
                    for (int y = 0; y < side; ++y) {
                        unsigned char *out = (unsigned char *)surface->pixels
                            + ((row * TV_FOG_LEVELS + level) * side + y) * surface->pitch
                            + (size_t)c * side * 4;
                        for (int x = 0; x < side; ++x) {
                            unsigned index = indices[y * side + x];
                            if (fog_enabled) index = terrain->fog[level * TV_PALETTE_SIZE + index];
                            memcpy(out + 4 * x, terrain->palette + index * 3, 3);
                            out[4 * x + 3] = 255;
                        }
                    }
                }
            }
        }
    }
    if (ai_textures && !tv_texture_cache_store(cache_name, surface))
        fprintf(stderr, "The AI texture atlas of %s will regenerate next time\n", level_name);
    original = tv_gpu_texture_from_surface_mips(renderer, surface);
    SDL_DestroySurface(surface);
    if (!original || !SDL_SetTextureScaleMode(original, SDL_SCALEMODE_NEAREST)) {
        fprintf(stderr, "Cannot create terrain atlas: %s\n", SDL_GetError());
        SDL_DestroyTexture(original);
        return NULL;
    }
done:
    if (!SDL_SetTextureScaleMode(original, SDL_SCALEMODE_NEAREST)) {
        fprintf(stderr, "Cannot create terrain atlas: %s\n", SDL_GetError());
        SDL_DestroyTexture(original);
        original = NULL;
    }
    return original;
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