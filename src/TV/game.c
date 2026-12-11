#include "game.h"
#include "app.h"
#include "render_readback.h"
#include "flight.h"
#include "audio.h"
#include "hud.h"
#include "mission.h"
#include "notice.h"
#include "model_render.h"
#include "player_weapon.h"
#include "objects.h"
#include "terrain.h"
#include "tank.h"
#include "text_resource.h"
#include "weapon.h"
#include "effects.h"
#include "enemy_shots.h"
#include "cave.h"
#ifdef TV_FLIGHT_CHECK
#include "test_pilot.h"
#include "test_recording.h"
#endif
#include "tunnel_flight.h"
#include "transition.h"
#include "game_pickup.h"
#include "game_combat.h"
#include "player_collision.h"
#include "cinematic.h"
#include "frontend.h"
#include "ai_scale.h"
#include "texture.h"
#include "campaign.h"
#include "movie.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 1024, HEIGHT = 768, RANGE = TV_FLIGHT_TERRAIN_RADIUS };

/* The last path separator of a string, for either separator style. */
static const char *last_separator(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *back = strrchr(path, '\\');
    return back && (!slash || back > slash) ? back : slash;
}

static int ambient_occlusion = 1;
/* The FSR1 frame upscale: 0 = off, 2 = quality (half resolution render),
   4 = performance (quarter resolution render). Set from TV_FSR1. */
static int fsr1_factor;

static int play_frontend_movie(TvFrontend *front, const char *archive, SDL_Renderer *renderer, int sound
#ifdef TV_FLIGHT_CHECK
                               , TvTestRecording *recording, long *frames, long frame_limit
#endif
                               )
{
    const char *name = front->screen == TV_FRONT_END_MOVIE ? "ENDG.TVI" : front->leave_movie;
    const char *slash = last_separator(archive);
    size_t directory = slash ? (size_t)(slash - archive + 1) : 0;
    char *path = malloc(directory + sizeof("TVI/") + strlen(name));
    if (!path) {
        fprintf(stderr, "Cannot allocate movie path\n");
        return 0;
    }
    memcpy(path, archive, directory);
    memcpy(path + directory, "TVI/", 4);
    SDL_strlcpy(path + directory + 4, name, strlen(name) + 1);
    for (char *p = path + directory + 4; *p; ++p) {
        if (*p == '/' || *p == '\\' || *p == ':') {
            fprintf(stderr, "Invalid movie resource name: %s\n", name);
            free(path);
            return 0;
        }
        *p = (char)SDL_toupper((unsigned char)*p);
    }
    TvMovie *movie = tv_movie_load(path, front->movie_palette);
    int result = 0;
    if (movie) {
#ifdef TV_FLIGHT_CHECK
        if (recording) {
            result = tv_test_recording_movie(recording, movie, front->sound_volume, frames, frame_limit);
            if (result == 2) result = 4;
            else if (result == 3) result = 2;
        } else
#endif
            result = tv_movie_play(movie, renderer, sound, front->sound_volume);
    }
    tv_movie_free(movie);
    free(path);
    return result;
}

static SDL_Texture *indexed_texture(SDL_Renderer *renderer, const unsigned char *data,
                                    int size, const unsigned char *palette,
                                    const unsigned char *remap)
{
    unsigned char mapped[768];
    if (remap) {
        for (int i = 0; i < 256; ++i) memcpy(mapped + i * 3, palette + remap[i] * 3, 3);
        palette = mapped;
    }
    return tv_texture_indexed(renderer, data, size, size, palette, 0, 1);
}

/* Profiling timestamps (TV_PROFILE=1) for the waits the bug list tracks:
   the level load, the factor switch and the shutdown teardown. */
#define PROFILE_STEP(name) \
    do { if (tv_texture_profile()) \
        fprintf(stderr, "[profile] %8.1f ms %s\n", tv_texture_profile_ms(), name); } while (0)

/* The terrain atlas: 16 columns of tile textures, each with its fog rows.
   The optional AI texture mode doubles the cell: the first fog row of every
   cell runs through the AI 2x upscaler (cached per level as a PNG) while
   the other fog rows keep the original pixels at 2x, since the GPU path
   only samples the first row. */
enum { TV_ATLAS_COLUMNS = 16 };
static float terrain_atlas_cell = TV_TILE_SIZE;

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

/* One fog-level-0 tile cell as RGBA32, the input of the AI upscaler. */
static SDL_Surface *cell_surface(const unsigned char *indices, const TvTerrain *terrain,
                                 int fog_enabled)
{
    SDL_Surface *cell = SDL_CreateSurface(TV_TILE_SIZE, TV_TILE_SIZE, SDL_PIXELFORMAT_RGBA32);
    if (!cell) return NULL;
    for (int y = 0; y < TV_TILE_SIZE; ++y) {
        unsigned char *row = (unsigned char *)cell->pixels + (size_t)y * cell->pitch;
        for (int x = 0; x < TV_TILE_SIZE; ++x) {
            unsigned index = indices[y * TV_TILE_SIZE + x];
            if (fog_enabled) index = terrain->fog[index];
            memcpy(row + 4 * x, terrain->palette + index * 3, 3);
            row[4 * x + 3] = 255;
        }
    }
    return cell;
}

static SDL_Texture *terrain_atlas(SDL_Renderer *renderer, const TvTerrain *terrain,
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

static int sky_load(const char *path, const char *level_name, SDL_Renderer *renderer, TvTerrain *terrain, SDL_Texture **sky)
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
        *sky = indexed_texture(renderer, pixels, 64, palette, NULL);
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
    *sky = indexed_texture(renderer, pixels, 64, palette, NULL);
    ok = *sky != NULL;
done:
    free(level.data);
    tv_pod_free(&pod);
    return ok;
}

typedef int (*SurfaceTileOverlay)(void *context, SDL_Renderer *renderer,
                                   const TvTerrain *terrain, const TvFlightCamera *camera);

static const TvFighter *world_object_pose(const TvTerrain *terrain, const TvObjects *objects,
                                          const TvFighter *fighters, const TvTank *tanks,
                                          size_t index, int32_t cave_boss, TvFighter *scratch)
{
    const TvObject *obj = &objects->objects[index];
    const TvObjectDefinition *def = &objects->definitions[obj->definition];
    if (fighters && fighters[index].enabled) return &fighters[index];
    if (tanks && tanks[index].pose.enabled) return &tanks[index].pose;
    if (index == (size_t)cave_boss && def->logic == 0x1f) {
        double x = tv_world_to_map(obj->x), z = tv_world_to_map(obj->z);
        *scratch = (TvFighter){.enabled = 1, .x = tv_world_offset_to_map(obj->x, def->offset_x),
            .y = tv_cave_ceiling(terrain, x, z), .z = tv_world_offset_to_map(obj->z, def->offset_z),
            .yaw = obj->yaw * (6.283185307179586 / 65536.0)};
        return scratch;
    }
    return NULL;
}

static int32_t cave_boss_id(const TvMission *mission, const TvRoute *route, TvWorldSpace space)
{
    if (space == TV_SPACE_CAVE && route->waypoint < mission->waypoint_count
        && mission->waypoints[route->waypoint].type == 5)
        return mission->waypoints[route->waypoint].boss_id;
    return -1;
}

static int surface_item_add(TvFlightDrawItem **items, size_t *count, size_t *capacity,
                             const TvFlightCamera *camera, double x, double z, double radius,
                             size_t index, int kind, int range)
{
    int cx = (int)floor(camera->x), cz = (int)floor(camera->z);
    int left = (int)floor(fmax(cx - range, x - radius));
    int right = (int)floor(fmin(cx + range, x + radius));
    int top = (int)floor(fmax(cz - range, z - radius));
    int bottom = (int)floor(fmin(cz + range, z + radius));
    /* GPU depth testing handles object/terrain occlusion without per-tile model slices. */
    if (camera->gpu && kind == 1 && left <= right && top <= bottom) {
        right = left;
        bottom = top;
    }
    for (int tz = top; tz <= bottom; ++tz) for (int tx = left; tx <= right; ++tx) {
        if (*count == *capacity) {
            size_t next = *capacity ? *capacity * 2 : 256;
            TvFlightDrawItem *grown;
            if (next < *capacity || next > SIZE_MAX / sizeof(**items)) {
                fprintf(stderr, "Too many surface geometry slices\n"); return 0;
            }
            grown = realloc(*items, next * sizeof(**items));
            if (!grown) { fprintf(stderr, "Cannot allocate surface geometry slices\n"); return 0; }
            *items = grown; *capacity = next;
        }
        /* Along a viewing ray, grid cells are visited in monotone Manhattan order. */
        (*items)[(*count)++] = (TvFlightDrawItem){abs(tx - cx) + abs(tz - cz), tx, tz, index, kind};
    }
    return 1;
}

enum { TERRAIN_GPU_VERTICES_PER_TILE = TV_TERRAIN_SUBDIVISIONS * TV_TERRAIN_SUBDIVISIONS * 6 };

/* Slope-corrected tile coordinate for one axis: a surface gradient g
   stretches the rendered geometry by sqrt(1 + g*g) per map unit, so the
   tile coordinate scales by the same factor about the cell centre to keep
   the texel density constant, clamped to the tile. Flat ground keeps the
   original mapping, while steep walls compress the texture instead of
   stretching it. The stretch saturates at SLOPE_UV_STRETCH_MAX so the
   clamped edge bands stay a minority of the tile on the steepest cliffs. */
#define SLOPE_UV_STRETCH_MAX 2.0f

/* F8 turns the slope UV correction on or off. It is separate from the
   terrain smoothing (F7) and from the GPU terrain buffer (F9). */
static int terrain_uv_correction = 1;

static float slope_tile_coordinate(float t, double gradient, int natural)
{
    float stretch, scaled;
    /* The correction only applies to natural ground: constructed tiles
       such as walls keep their original texture mapping. */
    if (!terrain_uv_correction || !natural) return t;
    stretch = sqrtf(1.0f + (float)gradient * (float)gradient);
    if (stretch > SLOPE_UV_STRETCH_MAX) stretch = SLOPE_UV_STRETCH_MAX;
    scaled = 0.5f + (t - 0.5f) * stretch;
    return scaled < 0 ? 0 : scaled > 1 ? 1 : scaled;
}

static int upload_gpu_terrain(TvGpuScene *scene, const TvTerrain *terrain, SDL_Texture *textures)
{
    const unsigned size = TV_MAP_SIZE * TV_TERRAIN_SUBDIVISIONS;
    const size_t count = (size_t)TV_MAP_SIZE * TV_MAP_SIZE * TERRAIN_GPU_VERTICES_PER_TILE;
    TvGpuTerrainVertex *vertices = malloc(count * sizeof(*vertices));
    size_t index = 0;
    float width, height;
    int ok = 0;
    if (!vertices) { fprintf(stderr, "Cannot allocate terrain vertex buffer\n"); return 0; }
    if (!terrain->smooth_heights || !SDL_GetTextureSize(textures, &width, &height) || width < TV_TILE_SIZE) {
        fprintf(stderr, "Cannot prepare GPU terrain: %s\n", SDL_GetError()); goto done;
    }
    unsigned columns = (unsigned)width / (unsigned)terrain_atlas_cell;
    for (unsigned z = 0; z < TV_MAP_SIZE; ++z) for (unsigned x = 0; x < TV_MAP_SIZE; ++x) {
        TvFlightVertex grid[TV_TERRAIN_SUBDIVISIONS + 1][TV_TERRAIN_SUBDIVISIONS + 1];
        unsigned tex = terrain->tiles[z * TV_MAP_SIZE + x];
        int natural = tv_terrain_tile_natural(terrain, tex);
        for (unsigned j = 0; j <= TV_TERRAIN_SUBDIVISIONS; ++j)
            for (unsigned k = 0; k <= TV_TERRAIN_SUBDIVISIONS; ++k) {
                unsigned gx = (x * TV_TERRAIN_SUBDIVISIONS + k) % size;
                unsigned gz = (z * TV_TERRAIN_SUBDIVISIONS + j) % size;
                float u = j / (float)TV_TERRAIN_SUBDIVISIONS, v = k / (float)TV_TERRAIN_SUBDIVISIONS;
                double dx, dz;
                /* The u axis follows world z and the v axis world x; each
                   stretches with the height gradient along its own axis. */
                tv_terrain_gradient(terrain, x + v, z + u, &dx, &dz);
                /* With the terrain smoothing off (F7) the buffer follows the
                   original surface instead of the smoothed heights. */
                float ground = terrain->smooth_enabled ? terrain->smooth_heights[(size_t)gz * size + gx]
                    : (float)tv_terrain_height(terrain, x + v, z + u);
                grid[j][k] = (TvFlightVertex){x + v, ground, z + u,
                    tv_flight_atlas_u(slope_tile_coordinate(u, dz, natural), tex, columns,
                                      terrain_atlas_cell, width),
                    tv_flight_atlas_v(slope_tile_coordinate(v, dx, natural), tex, 0, columns,
                                      terrain_atlas_cell, height)};
            }
        for (unsigned j = 0; j < TV_TERRAIN_SUBDIVISIONS; ++j)
            for (unsigned k = 0; k < TV_TERRAIN_SUBDIVISIONS; ++k) {
                TvFlightVertex triangles[2][3] = {
                    {grid[j][k], grid[j][k + 1], grid[j + 1][k]},
                    {grid[j][k + 1], grid[j + 1][k + 1], grid[j + 1][k]}
                };
                for (unsigned t = 0; t < 2; ++t) {
                    TvFlightVertex normal[3] = {triangles[t][0], triangles[t][2], triangles[t][1]};
                    SDL_Color color = tv_flight_light_color(&terrain->light, normal, (SDL_Color){255, 255, 255, 255}, 0);
                    for (unsigned v = 0; v < 3; ++v) {
                        const TvFlightVertex *p = &triangles[t][v];
                        vertices[index++] = (TvGpuTerrainVertex){{p->x, p->y, p->z}, {p->u, p->v},
                                                                 {color.r, color.g, color.b, color.a}};
                    }
                }
            }
    }
    ok = tv_gpu_scene_terrain_upload(scene, vertices, count);
done:
    free(vertices);
    return ok;
}

static int draw_flight_view(SDL_Renderer *renderer, const TvTerrain *terrain,
                       SDL_Texture *textures, SDL_Texture *sky,
                       TvModelScene *models, const TvObjects *objects,
                       TvModelScene *pickup_models, const TvObjects *pickup_objects,
                       const TvPickups *pickups, const TvFlightCamera *player,
                       const TvFighter *fighters, const TvTank *tanks,
                       const TvEnemyShots *shots, int third_person, const TvFlightCamera *eye,
                       const TvMission *mission, int ship_visible,
                       TvWorldSpace space, int32_t cave_boss,
                       SurfaceTileOverlay overlay, void *overlay_context,
                       const TvPlayerWeapon *weapon, TvEffects *effects, int gpu_terrain)
{
    TvFlightCamera view = eye ? *eye : third_person ? tv_flight_chase_camera(player) : *player;
    view.light = space == TV_SPACE_CAVE ? NULL : &terrain->light;
    /* FSR1 renders the 3D view below the output resolution; the focal and
       the clipping follow the render size, so the field of view stays
       identical and the frame is upscaled by EASU+RCAS at present time.
       Only the full-window flight view qualifies: the frontend preview
       draws into a sub-viewport, where the render scale would shift the
       2D layers. */
    int output_width = view.width, output_height = view.height;
    if (fsr1_factor > 1 && tv_gpu_scene_get(renderer) && !SDL_RenderViewportSet(renderer)) {
        view.width = (output_width + fsr1_factor / 2) / fsr1_factor;
        view.height = (output_height + fsr1_factor / 2) / fsr1_factor;
    }
    const TvFlightCamera *camera = &view;
    TvFlightDrawItem *items = NULL;
    TvFlightBatch batch;
    size_t count = 0, capacity = 0, i;
    int x, z, ok = 0;
    int range = space == TV_SPACE_CAVE ? 7 : RANGE;
    TvFlightProjection projection = tv_flight_projection(camera);
    int width = (int)projection.width, height = (int)projection.height;
    int sky_width = height * 4 / 3;
    double sky_yaw = camera->yaw / 6.283185307179586;
    double sky_pitch = camera->pitch / 6.283185307179586;
    int sky_offset = (int)floor((sky_yaw - floor(sky_yaw)) * sky_width);
    int sky_vertical_offset = (int)floor((sky_pitch - floor(sky_pitch)) * height);
    double sky_half_width = (fabs(cos(camera->roll)) * width + fabs(sin(camera->roll)) * height) / 2;
    double sky_half_height = (fabs(sin(camera->roll)) * width + fabs(cos(camera->roll)) * height) / 2;
    int sky_left = (int)floor((width / 2.0 - sky_half_width + sky_offset) / sky_width);
    int sky_right = (int)ceil((width / 2.0 + sky_half_width + sky_offset) / sky_width) - 1;
    int sky_top = (int)floor((height / 2.0 - sky_half_height - sky_vertical_offset) / height);
    int sky_bottom = (int)ceil((height / 2.0 + sky_half_height - sky_vertical_offset) / height) - 1;
    int sx, sy;
    view.gpu = tv_gpu_scene_get(renderer);
    if (view.gpu && !tv_gpu_scene_begin(view.gpu, width, height)) return 0;
    /* The FSR1 2D layers (the sky, the stars and the CPU-clipped batches)
       draw in render coordinates and scale up to the window. */
    if (view.gpu && fsr1_factor > 1 && !SDL_RenderViewportSet(renderer)) {
        tv_gpu_scene_output_size(view.gpu, output_width, output_height);
        SDL_SetRenderScale(renderer, (float)fsr1_factor, (float)fsr1_factor);
    } else if (view.gpu) {
        tv_gpu_scene_output_size(view.gpu, 0, 0);
    }
    /* terrain.vert clips the near plane in hardware, so dive flights keep the
       GPU path: falling back to the CPU-clipped 2D terrain would drop the
       terrain out of the depth buffer, leaving models unoccluded when
       flying low over them. */
    /* The GPU terrain buffer (F9) does not depend on the terrain smoothing
       (F7): the buffer holds the heights that F7 selects. */
    gpu_terrain = gpu_terrain && view.gpu && space != TV_SPACE_CAVE;
    if (gpu_terrain) {
        TvGpuTerrainCamera gpu_camera = {
            {(float)camera->x, (float)camera->y, (float)camera->z, (float)(camera->near_clip > 0 ? camera->near_clip : .15)},
            {(float)sin(camera->yaw), (float)cos(camera->yaw), (float)sin(camera->pitch), (float)cos(camera->pitch)},
            {(float)sin(camera->roll), (float)cos(camera->roll), (float)projection.focal, 0},
            {(float)projection.width, (float)projection.height, 0, 0}
        };
        if (!tv_gpu_scene_terrain_camera(view.gpu, &gpu_camera)) return 0;
    }
    if (view.gpu && space != TV_SPACE_CAVE && ambient_occlusion
        && !tv_gpu_scene_ambient_occlusion(view.gpu, (float)projection.focal)) return 0;
    if (view.gpu && space != TV_SPACE_CAVE && terrain->atmosphere.enabled) {
        TvGpuFog fog = tv_flight_atmosphere(&view, terrain);
        if (!tv_gpu_scene_volumetric_fog(view.gpu, (float)projection.focal, &fog)) return 0;
    }
    if (!tv_flight_batch_init(&batch, renderer, textures)) return 0;
    batch.texture_cell = terrain_atlas_cell;
    if (space == TV_SPACE_CAVE) {
        if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)) return 0;
    } else if (terrain->star_sky && !tv_flight_draw_stars(renderer, camera)) return 0;
    for (sy = sky_top; space != TV_SPACE_CAVE && !terrain->star_sky && sy <= sky_bottom; ++sy) {
        for (sx = sky_left; sx <= sky_right; ++sx) {
            SDL_FRect sky_rect = {sx * sky_width - sky_offset,
                                 sy * height + sky_vertical_offset, sky_width, height};
            SDL_FPoint center = {width / 2 - sky_rect.x, height / 2 - sky_rect.y};
            if (!SDL_RenderTextureRotated(renderer, tv_texture_resolve(sky), NULL, &sky_rect,
                                 camera->roll * 180.0 / 3.141592653589793,
                                 &center, SDL_FLIP_NONE)) {
                fprintf(stderr, "Cannot draw sky: %s\n", SDL_GetError()); return 0;
            }
        }
    }
    if (gpu_terrain) {
        /* Queue the GPU terrain front-to-back in Chebyshev rings around the
           camera: Early-Z then rejects hidden tiles at 8x MSAA instead of
           paying the full MRT bandwidth for the distant terrain first. */
        int cx = (int)floor(camera->x), cz = (int)floor(camera->z);
        for (int r = 0; r <= range; ++r)
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx) {
                    unsigned tx, tz;
                    double middle = 255.0 / 64.0;
                    if (SDL_max(abs(dx), abs(dz)) != r) continue;
                    tx = (unsigned)(cx + dx) & 255;
                    tz = (unsigned)(cz + dz) & 255;
                    if (tv_flight_sphere_visible(camera, cx + dx + .5, middle, cz + dz + .5,
                                                 hypot(middle, sqrt(.5)))
                        && !tv_gpu_scene_terrain_tile(view.gpu, tv_texture_resolve(textures),
                                                      tz * TV_MAP_SIZE + tx,
                                                      TERRAIN_GPU_VERTICES_PER_TILE)) goto done;
                }
    }
    for (z = (int)floor(camera->z) - range; z <= (int)floor(camera->z) + range; ++z) {
        for (x = (int)floor(camera->x) - range; x <= (int)floor(camera->x) + range; ++x) {
            if (!surface_item_add(&items, &count, &capacity, camera, x + .5, z + .5, 0, 0, 0, range)) goto done;
        }
    }
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        const TvObjectDefinition *def = &objects->definitions[obj->definition];
        if (mission && !SDL_strcasecmp(def->model, "JUMP-PNT.BIN")) continue;
        double dx = tv_world_offset_to_map(obj->x, def->offset_x) - camera->x;
        double dz = tv_world_offset_to_map(obj->z, def->offset_z) - camera->z;
        double radius;
        if (fighters && fighters[i].enabled) {
            dx = fighters[i].x - camera->x;
            dz = fighters[i].z - camera->z;
        } else if (tanks && tanks[i].pose.enabled) {
            dx = tanks[i].pose.x - camera->x;
            dz = tanks[i].pose.z - camera->z;
        }
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        if (!obj->strength) continue;
        radius = tv_model_scene_object_radius(models, obj);
        if (!surface_item_add(&items, &count, &capacity, camera,
                              camera->x + dx, camera->z + dz, radius, i, 1, range)) goto done;
    }
    if (!view.gpu && effects) for (i = 0; i < shots->count; ++i) {
        const TvFighterShot *shot = &shots->shots[i];
        if (!shot->active) continue;
        double x = camera->x + remainder(shot->x - camera->x, 256);
        double z = camera->z + remainder(shot->z - camera->z, 256);
        if (!surface_item_add(&items, &count, &capacity, camera, x, z, .055, i, 2, range)) goto done;
    }
    for (i = 0; i < pickups->count; ++i) {
        const TvPickup *p = &pickups->items[i];
        double dx, dz;
        if (!p->active) continue;
        dx = p->x - camera->x; dz = p->z - camera->z;
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        if (!surface_item_add(&items, &count, &capacity, camera,
                              camera->x + dx, camera->z + dz, p->radius, i, 4, range)) goto done;
    }
    if (mission) {
        for (i = 0; i < mission->waypoint_count; ++i) {
            const TvWaypoint *point = &mission->waypoints[i];
            double dx, dz;
            if (point->type != 3) continue;
            dx = tv_world_to_map(point->x) - camera->x;
            dz = tv_world_to_map(point->z) - camera->z;
            dx -= floor((dx + 128.0) / 256.0) * 256.0;
            dz -= floor((dz + 128.0) / 256.0) * 256.0;
            if (!surface_item_add(&items, &count, &capacity, camera, camera->x + dx, camera->z + dz,
                                  tv_model_scene_departure_radius(models), i, 5, range)) goto done;
        }
    }
    if (ship_visible) {
        double dx = remainder(player->x - camera->x, 256), dz = remainder(player->z - camera->z, 256);
        if (!surface_item_add(&items, &count, &capacity, camera, camera->x + dx, camera->z + dz,
                              tv_model_scene_player_radius(models), 0, 3, range)) goto done;
    }
    tv_flight_sort_items(items, count);
    for (i = 0; i < count; ++i) {
        int x0 = items[i].x, z0 = items[i].z;
        TvFlightCamera slice = *camera;
        slice.clip_x_min = x0; slice.clip_x_max = x0 + 1;
        slice.clip_z_min = z0; slice.clip_z_max = z0 + 1;
        if (view.gpu && items[i].is_object == 1) {
            slice.clip_x_min = floor(camera->x) - range;
            slice.clip_x_max = floor(camera->x) + range + 1;
            slice.clip_z_min = floor(camera->z) - range;
            slice.clip_z_max = floor(camera->z) + range + 1;
        }
        if (items[i].is_object == 1) {
            TvFighter scratch;
            const TvFighter *pose = world_object_pose(terrain, objects, fighters, tanks,
                                                     items[i].object_index, cave_boss, &scratch);
            if (!tv_model_scene_flight_object_visible(models, terrain, objects,
                                                       items[i].object_index, camera, pose)) continue;
        }
        if (items[i].is_object && !tv_flight_batch_flush(&batch)) goto done;
        if (items[i].is_object == 5) {
            slice.light = NULL;
            if (!tv_model_scene_draw_departure(models, renderer, terrain,
                    &mission->waypoints[items[i].object_index], &slice)) goto done;
            continue;
        }
        if (items[i].is_object == 4) {
            slice.light = NULL;
            const TvPickup *p = &pickups->items[items[i].object_index];
            TvFighter pose = {.enabled = 1, .x = p->x, .y = p->y, .z = p->z,
                              .yaw = camera->yaw, .pitch = camera->pitch};
            size_t index = (size_t)p->type;
            if (!tv_model_scene_draw_flight_object(pickup_models, renderer, terrain,
                                                    pickup_objects, index, &slice, &pose)) goto done;
            continue;
        }
        if (items[i].is_object == 3) {
            if (!tv_model_scene_draw_player(models, renderer, terrain, player, &slice)) goto done;
            continue;
        }
        if (items[i].is_object == 2) {
            if (!tv_effects_draw_enemy(effects, renderer, &slice, &shots->shots[items[i].object_index], terrain))
                goto done;
            continue;
        }
        if (items[i].is_object == 1) {
            TvFighter scratch;
            const TvFighter *pose = world_object_pose(terrain, objects, fighters, tanks,
                                                     items[i].object_index, cave_boss, &scratch);
            if (!tv_model_scene_draw_flight_object(models, renderer, terrain, objects,
                                                   items[i].object_index, &slice, pose)) goto done;
            continue;
        }
        if (gpu_terrain) {
            /* The GPU terrain queued front-to-back above; the surface overlay
               draws once per frame below. */
            continue;
        }
        unsigned tx = (unsigned)x0 & 255, tz = (unsigned)z0 & 255;
        unsigned tx1 = (tx + 1) & 255, tz1 = (tz + 1) & 255;
        double h00 = terrain->heights[tz * 256 + tx] / 32.0;
        double h10 = terrain->heights[tz * 256 + tx1] / 32.0;
        double h01 = terrain->heights[tz1 * 256 + tx] / 32.0;
        double h11 = terrain->heights[tz1 * 256 + tx1] / 32.0;
        TvFlightVertex a = {x0,h00,z0,0,0}, b = {x0+1,h10,z0,0,1};
        TvFlightVertex c = {x0,h01,z0+1,1,0}, d = {x0+1,h11,z0+1,1,1};
        TvFlightVertex t1[3] = {a,b,c}, t2[3] = {b,d,c};
        unsigned tex = terrain->tiles[tz * 256 + tx];
        int natural_tile = tv_terrain_tile_natural(terrain, tex);
        if (space != TV_SPACE_CAVE || !tv_cave_solid_tile(terrain, x0, z0)) {
            if (terrain->smooth_enabled) {
                enum { N = TV_TERRAIN_SUBDIVISIONS };
                TvFlightVertex grid[N + 1][N + 1];
                for (int j = 0; j <= N; ++j) for (int k = 0; k <= N; ++k) {
                    double x = x0 + k / (double)N, z = z0 + j / (double)N, dx, dz;
                    tv_terrain_gradient(terrain, x, z, &dx, &dz);
                    grid[j][k] = (TvFlightVertex){x, tv_terrain_height(terrain, x, z), z,
                                                   slope_tile_coordinate(j / (float)N, dz, natural_tile),
                                                   slope_tile_coordinate(k / (float)N, dx, natural_tile)};
                }
                for (int j = 0; j < N; ++j) for (int k = 0; k < N; ++k) {
                    TvFlightVertex p = grid[j][k], q = grid[j][k + 1];
                    TvFlightVertex r = grid[j + 1][k], s = grid[j + 1][k + 1];
                    TvFlightVertex first[3] = {p,q,r}, second[3] = {q,s,r};
                    if (!tv_flight_fog_atlas_polygon(&batch, tex, camera, first)
                        || !tv_flight_fog_atlas_polygon(&batch, tex, camera, second)) goto done;
                    if (space == TV_SPACE_CAVE) {
                        p.y = 510.0 / 32.0 - p.y; q.y = 510.0 / 32.0 - q.y;
                        r.y = 510.0 / 32.0 - r.y; s.y = 510.0 / 32.0 - s.y;
                        TvFlightVertex roof1[3] = {p,r,q}, roof2[3] = {q,r,s};
                        if (!tv_flight_fog_atlas_polygon(&batch, tex, camera, roof1)
                            || !tv_flight_fog_atlas_polygon(&batch, tex, camera, roof2)) goto done;
                    }
                }
            } else {
                if (!tv_flight_fog_atlas_polygon(&batch, tex, camera, t1)
                    || !tv_flight_fog_atlas_polygon(&batch, tex, camera, t2)) goto done;
                if (space == TV_SPACE_CAVE) {
                    a.y = 510.0 / 32.0 - h00; b.y = 510.0 / 32.0 - h10;
                    c.y = 510.0 / 32.0 - h01; d.y = 510.0 / 32.0 - h11;
                    TvFlightVertex roof1[3] = {a,c,b}, roof2[3] = {b,c,d};
                    if (!tv_flight_fog_atlas_polygon(&batch, tex, camera, roof1)
                        || !tv_flight_fog_atlas_polygon(&batch, tex, camera, roof2)) goto done;
                }
            }
        }
        if (overlay && !(view.gpu && space != TV_SPACE_CAVE)) {
            TvFlightCamera tile = *camera;
            tile.light = NULL;
            tile.clip_x_min = x0; tile.clip_x_max = x0 + 1;
            tile.clip_z_min = z0; tile.clip_z_max = z0 + 1;
            if (!tv_flight_batch_flush(&batch) || !overlay(overlay_context, renderer, terrain, &tile))
                goto done;
        }
    }
    if (!tv_flight_batch_flush(&batch)) goto done;
    if (overlay && view.gpu && space != TV_SPACE_CAVE) {
        /* The GPU scene draws the surface overlay once per frame with the
           full range window instead of once per terrain tile. */
        TvFlightCamera whole = *camera;
        whole.light = NULL;
        whole.clip_x_min = (int)floor(camera->x) - range;
        whole.clip_x_max = (int)floor(camera->x) + range + 1;
        whole.clip_z_min = (int)floor(camera->z) - range;
        whole.clip_z_max = (int)floor(camera->z) + range + 1;
        if (!overlay(overlay_context, renderer, terrain, &whole)) goto done;
    }
    if (weapon && view.gpu) {
        TvFlightCamera projectile_view = view;
        projectile_view.light = NULL;
        if (!tv_draw_player_projectiles(renderer, models, terrain, &projectile_view, weapon)) goto done;
    }
    if (effects) {
        tv_effects_projectiles(effects, weapon, view.gpu ? shots->shots : NULL,
                               view.gpu ? shots->count : 0, terrain);
        if (view.gpu && !tv_effects_draw(effects, renderer, &view, 1)) goto done;
    }
    if (view.gpu && !tv_gpu_scene_end(view.gpu)) goto done;
    ok = 1;
done:
    free(items);
    return ok;
}

static int draw_flight(SDL_Renderer *renderer, const TvTerrain *terrain,
                        SDL_Texture *textures, SDL_Texture *sky,
                        TvModelScene *models, const TvObjects *objects,
                        TvModelScene *pickup_models, const TvObjects *pickup_objects,
                        const TvPickups *pickups, const TvFlightCamera *player,
                        const TvFighter *fighters, const TvTank *tanks,
                        const TvEnemyShots *shots, int third_person)
{
    return draw_flight_view(renderer, terrain, textures, sky, models, objects, pickup_models,
        pickup_objects, pickups, player, fighters, tanks, shots, third_person, NULL, NULL, third_person == 1,
        TV_SPACE_SURFACE, -1, NULL, NULL, NULL, NULL, tv_gpu_scene_has_terrain(tv_gpu_scene_get(renderer)));
}

/* True when terrain pokes through the near frustum box. */
static int terrain_near_plane_grazed(const TvTerrain *terrain, const TvFlightCamera *camera,
                                     TvFlightProjection projection)
{
    double sy = sin(camera->yaw), cy = cos(camera->yaw);
    double sp = sin(camera->pitch), cp = cos(camera->pitch);
    double sr = sin(camera->roll), cr = cos(camera->roll);
    double right[3] = {cy * cr - sy * sp * sr, cp * sr, -sy * cr - cy * sp * sr};
    double up[3] = {-sy * sp * cr - cy * sr, cp * cr, -cy * sp * cr + sy * sr};
    double forward[3] = {sy * cp, sp, cy * cp};
    double near = camera->near_clip > 0 ? camera->near_clip : .15;
    double half_width = near * projection.width / (2 * projection.focal);
    double half_height = near * projection.height / (2 * projection.focal);
    double min_x = camera->x, max_x = camera->x, min_z = camera->z, max_z = camera->z, min_y = camera->y;
    for (int i = -1; i <= 1; i += 2) for (int j = -1; j <= 1; j += 2) {
        double x = camera->x + near * forward[0] + i * half_width * right[0] + j * half_height * up[0];
        double y = camera->y + near * forward[1] + i * half_width * right[1] + j * half_height * up[1];
        double z = camera->z + near * forward[2] + i * half_width * right[2] + j * half_height * up[2];
        min_x = fmin(min_x, x); max_x = fmax(max_x, x);
        min_y = fmin(min_y, y);
        min_z = fmin(min_z, z); max_z = fmax(max_z, z);
    }
    int scale = TV_TERRAIN_SUBDIVISIONS;
    for (int z = (int)floor(min_z * scale); z <= (int)ceil(max_z * scale); ++z)
        for (int x = (int)floor(min_x * scale); x <= (int)ceil(max_x * scale); ++x)
            if (tv_terrain_height(terrain, x / (double)scale, z / (double)scale) >= min_y - 1e-6)
                return 1;
    return 0;
}

static int check_gpu_terrain(SDL_Renderer *renderer, const TvTerrain *terrain,
                             SDL_Texture *textures, SDL_Texture *sky, const TvFlightCamera *spawn, const char *output)
{
    TvObjects objects = {0};
    TvPickups pickups = {0};
    TvEnemyShots shots = {0};
    TvFlightCamera camera = *spawn;
    size_t pixels = (size_t)camera.width * camera.height;
    unsigned char *reference = malloc(pixels * 4), *cached = malloc(pixels * 4);
    int ok = 0, cached_views = 0;
    if (!reference || !cached || !tv_gpu_scene_has_terrain(tv_gpu_scene_get(renderer))) {
        fprintf(stderr, "GPU terrain comparison requires a buffer and image memory\n"); goto done;
    }
    for (int view = 0; view < 21; ++view) {
        if (view) {
            camera.x = view == 1 ? 255.9 : view == 2 ? .1 : view == 5 || view == 6 ? 255.999 : 127.9;
            camera.z = view == 1 ? .1 : view == 2 ? 255.9 : view == 5 || view == 6 ? .001 : 128.1;
            if (view >= 9) {
                camera.x = fmod(view * 47.37, TV_MAP_SIZE);
                camera.z = fmod(view * 71.19, TV_MAP_SIZE);
            }
            double clearance = view == 4 ? .03 : view == 7 ? .25 : view >= 8 ? .41 : 1;
            camera.y = tv_terrain_height(terrain, camera.x, camera.z) + clearance;
            camera.yaw = view * 1.4;
            camera.pitch = view == 5 ? -1.2 : view == 6 ? 1.2 : view >= 9 ? -(view % 5) * .25 : -.25;
            camera.roll = view == 3 || view == 6 ? .4 : 0;
        }
        /* A ground-grazing camera renders differently by design: the GPU
           path discards the sub-near terrain fragments while the CPU path
           slices the polygons at the near plane. The comparison only
           applies when the terrain stays outside the near frustum. */
        int grazed = terrain_near_plane_grazed(terrain, &camera, tv_flight_projection(&camera));
        for (int cached_mode = 0; cached_mode < 2; ++cached_mode) {
            if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)
                || !draw_flight_view(renderer, terrain, textures, sky, NULL, &objects, NULL, NULL,
                    &pickups, &camera, NULL, NULL, &shots, 0, &camera, NULL, 0,
                    TV_SPACE_SURFACE, -1, NULL, NULL, NULL, NULL, cached_mode)
                || !tv_render_read_rgba(renderer, NULL, cached_mode ? cached : reference, camera.width * 4))
                goto done;
            if (cached_mode && tv_gpu_scene_terrain_was_drawn(tv_gpu_scene_get(renderer))) ++cached_views;
        }
        size_t changed = 0;
        for (size_t p = 0; p < pixels; ++p) {
            int different = 0;
            for (int c = 0; c < 3; ++c)
                if (abs((int)reference[p * 4 + c] - (int)cached[p * 4 + c]) > 16) different = 1;
            changed += different;
        }
        printf("GPU terrain view %d: %zu / %zu pixels differ by more than 16%s\n",
               view, changed, pixels, grazed ? " (near-plane graze, skipped)" : "");
        if (changed > pixels / 1000 && !grazed) {
            if (output) {
                SDL_Surface *a = SDL_CreateSurfaceFrom(camera.width, camera.height, SDL_PIXELFORMAT_RGBA32, reference, camera.width * 4);
                SDL_Surface *b = SDL_CreateSurfaceFrom(camera.width, camera.height, SDL_PIXELFORMAT_RGBA32, cached, camera.width * 4);
                char first[1024], second[1024];
                snprintf(first, sizeof(first), "%s.reference.bmp", output);
                snprintf(second, sizeof(second), "%s.cached.bmp", output);
                if (!a || !b || !SDL_SaveBMP(a, first) || !SDL_SaveBMP(b, second))
                    fprintf(stderr, "Cannot save GPU terrain comparison: %s\n", SDL_GetError());
                SDL_DestroySurface(a);
                SDL_DestroySurface(b);
            }
            fprintf(stderr, "GPU terrain differs substantially from the original rendering\n"); goto done;
        }
    }
    if (!cached_views) { fprintf(stderr, "GPU terrain comparison never used the buffer\n"); goto done; }
    ok = 1;
done:
    free(reference);
    free(cached);
    return ok;
}

static int draw_shields(SDL_Renderer *renderer, const TvPlayerHealth *health)
{
    SDL_FRect background = {20, 20, 204, 16}, fill = {22, 22, 200 * health->shields / 65535, 12};
    if (!SDL_SetRenderDrawColor(renderer, 25, 25, 25, 255)
        || !SDL_RenderFillRect(renderer, &background)
        || !SDL_SetRenderDrawColor(renderer, 30, 200, 80, 255)
        || !SDL_RenderFillRect(renderer, &fill)) {
        fprintf(stderr, "Cannot draw shields: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}

typedef struct {
    const TvTerrain *terrain;
    TvModelScene *models, *pickup_models, *enemy_models;
    const TvObjects *pickup_objects, *enemies;
    const TvPickups *pickups;
    const TvFighter *fighters;
    const TvTank *tanks;
    const TvPlayerWeapon *weapon;
    const TvEffects *effects;
    const TvFlightCamera *player;
    int third_person;
} TunnelDrawContext;

static int draw_tunnel_contents(void *context, SDL_Renderer *renderer, const TvFlightCamera *slice)
{
    const TunnelDrawContext *scene = context;
    size_t n;
    for (n = 0; n < scene->pickups->count; ++n) {
        const TvPickup *p = &scene->pickups->items[n];
        TvFighter pose = {.enabled = 1, .x = p->x, .y = p->y, .z = p->z,
                          .yaw = slice->yaw, .pitch = slice->pitch};
        if (p->active && fabs(p->z - scene->player->z) < 5
            && !tv_model_scene_draw_flight_object(scene->pickup_models, renderer, scene->terrain,
                scene->pickup_objects, (size_t)p->type, slice, &pose)) return 0;
    }
    for (n = 0; n < scene->enemies->object_count; ++n) {
        const TvFighter *pose = scene->tanks[n].pose.enabled ? &scene->tanks[n].pose : &scene->fighters[n];
        if (pose->enabled && fabs(pose->z - scene->player->z) < 5
            && !tv_model_scene_draw_flight_object(scene->enemy_models, renderer, scene->terrain,
                scene->enemies, n, slice, pose)) return 0;
    }
    return tv_effects_draw(scene->effects, renderer, slice, 0)
        && (!scene->third_person || tv_model_scene_draw_player(scene->models, renderer, scene->terrain,
                                                               scene->player, slice))
        && tv_draw_player_projectiles(renderer, scene->models, scene->terrain, slice, scene->weapon);
}

static int update_weapon_targets(TvWeaponTarget *targets, const TvObjects *objects,
                                 const TvFighter *fighters, const TvTank *tanks,
                                 const TvTerrain *terrain, const TvModelScene *models, int32_t cave_boss)
{
    size_t i;
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        const TvObjectDefinition *def = &objects->definitions[obj->definition];
        TvFighter scratch;
        const TvFighter *pose = world_object_pose(terrain, objects, fighters, tanks, i, cave_boss, &scratch);
        targets[i].invulnerable = 0;
        if (obj->destroyed && obj->strength > 0) {
            const TvModel *wreck = tv_model_scene_wreck(models, obj->definition);
            if (!wreck) return 0;
            tv_weapon_target_bounds(&targets[i], wreck, def->logic);
        }
        targets[i].x = pose ? pose->x : tv_world_offset_to_map(obj->x, def->offset_x);
        targets[i].z = pose ? pose->z : tv_world_offset_to_map(obj->z, def->offset_z);
        targets[i].y = pose ? pose->y
            : tv_terrain_height(terrain, tv_world_to_map(obj->x), tv_world_to_map(obj->z))
              + def->offset_y / 1048576.0;
        targets[i].yaw = pose ? pose->yaw : obj->yaw * (6.283185307179586 / 65536.0);
        targets[i].pitch = pose ? pose->pitch : 0;
    }
    return 1;
}

static int tunnel_shot_collision(void *context, const TvFlightCamera *previous,
                                  TvFlightCamera *position, int32_t damage)
{
    return tv_tunnel_projectile_hit(context, previous, position, damage);
}

typedef struct {
    const TvTerrain *terrain;
    SDL_Texture *textures, *sky;
    TvModelScene *models;
    const TvObjects *objects;
} FrontendPreview;

static int draw_frontend_preview(void *context, SDL_Renderer *renderer,
                                  const TvFrontend *front, SDL_Rect viewport)
{
    FrontendPreview *p = context;
    int ok = 0;
    if (!SDL_SetRenderViewport(renderer, &viewport)
        || !SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255)
        || !SDL_RenderFillRect(renderer, NULL)) goto done;
    if (front->screen == TV_FRONT_TACTICAL) {
        const TvObject *obj = &p->objects->objects[front->report_object];
        const TvObjectDefinition *def = &p->objects->definitions[obj->definition];
        const TvModel *model = tv_model_scene_model(p->models, obj->definition);
        double radius = 0, yaw = front->time * 6.283185307179586 / 4;
        size_t i;
        TvFlightCamera eye = {.width = viewport.w, .height = viewport.h, .near_clip = .002};
        TvPickups pickups = {0};
        TvEnemyShots shots = {0};
        if (!model) goto done;
        for (i = 0; i < model->vertex_count; ++i) {
            const TvModelVertex *v = &model->vertices[i];
            radius = fmax(radius, hypot(hypot(v->x, v->y), v->z) / model->scale / 16);
        }
        radius = fmax(radius, .02);
        eye.x = tv_world_offset_to_map(obj->x, def->offset_x) - 2 * radius * sin(yaw);
        eye.z = tv_world_offset_to_map(obj->z, def->offset_z) - 2 * radius * cos(yaw);
        eye.y = tv_terrain_height(p->terrain, tv_world_to_map(obj->x), tv_world_to_map(obj->z))
              + def->offset_y / 1048576.0 + radius;
        eye.yaw = yaw;
        eye.pitch = -atan(.5);
        ok = draw_flight_view(renderer, p->terrain, p->textures, p->sky, p->models, p->objects,
            NULL, NULL, &pickups, &eye, NULL, NULL, &shots, 0, &eye, NULL, 0, TV_SPACE_SURFACE, -1, NULL, NULL, NULL, NULL, 0);
    } else {
        uint32_t seed = 0x564f5801u;
        float star_size = fmaxf(1.0f, floorf(viewport.h / 140.0f + 0.5f));
        unsigned i;
        for (i = 0; i < 140; ++i) {
            seed = seed * 1664525u + 1013904223u;
            float x = (float)(seed >> 16) / 65536.0f * (viewport.w - star_size);
            seed = seed * 1664525u + 1013904223u;
            float y = (float)(seed >> 16) / 65536.0f * (viewport.h - star_size);
            Uint8 shade = (Uint8)(110 + ((seed >> 12) & 3) * 48);
            SDL_FRect star = {x, y, star_size, star_size};
            if (!SDL_SetRenderDrawColor(renderer, shade, shade, shade, 255)
                || !SDL_RenderFillRect(renderer, &star)) goto done;
        }
        if (front->screen == TV_FRONT_PILOT) {
            if (!p->models) {
                ok = tv_hud_draw_text(renderer, 12, 24, 1, "SHIP PREVIEW UNAVAILABLE", (SDL_Color){226,137,65,255});
            } else {
                double radius = fmax(.02, tv_model_scene_player_radius(p->models));
                TvFlightCamera ship = {.yaw = (front->time + 1) * .785398163397448};
                TvFlightCamera eye = {.y = 1.6 * radius, .z = -4.2 * radius,
                    .pitch = -atan2(1.6, 4.2), .focal_scale = 4.0,
                    .width = viewport.w, .height = viewport.h, .near_clip = .002};
                ok = tv_model_scene_draw_player(p->models, renderer, p->terrain, &ship, &eye);
            }
        } else ok = tv_model_scene_draw_briefing(p->models, renderer, p->terrain,
                                                 viewport.w, viewport.h, front->time);
    }
done:
    if (!SDL_SetRenderViewport(renderer, NULL)) ok = 0;
    return ok;
}

static void debrief_objects(TvDebrief *stats, const TvObjects *objects)
{
    size_t i;
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *o = &objects->objects[i];
        TvImpactType type = tv_weapon_impact_type(objects->definitions[o->definition].logic);
        if (o->initial_strength <= 0 || (o->strength > 0 && !o->destroyed)) continue;
        if (type == TV_IMPACT_BILLOW) ++stats->organic;
        else if (type == TV_IMPACT_GROUND) ++stats->ground;
        else ++stats->air;
    }
}

static int frontend_check_key(SDL_Keycode key)
{
    SDL_Event event;
    SDL_zero(event);
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.key = key;
    event.key.scancode = SDL_GetScancodeFromKey(key, NULL);
    event.key.down = true;
    if (SDL_PushEvent(&event) != 1) {
        fprintf(stderr, "Cannot queue frontend key press: %s\n", SDL_GetError());
        return 0;
    }
    event.type = SDL_EVENT_KEY_UP;
    event.key.down = false;
    if (SDL_PushEvent(&event) != 1) {
        fprintf(stderr, "Cannot queue frontend key release: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}

static int frontend_check_text(const char *text)
{
    SDL_Event event = {.type = SDL_EVENT_TEXT_INPUT};
    event.text.text = text;
    if (SDL_PushEvent(&event) != 1) {
        fprintf(stderr, "Cannot queue frontend text: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}

static Uint32 frontend_movie_check_skip(void *userdata, SDL_TimerID id, Uint32 interval)
{
    (void)userdata; (void)id; (void)interval;
    frontend_check_key(SDLK_ESCAPE);
    return 0;
}

static int frontend_check_capture(SDL_Renderer *renderer, const char *path, const char *suffix)
{
    SDL_Surface *surface = NULL;
    char *filename = NULL;
    int width, height, ok = 0;
    if (SDL_asprintf(&filename, "%s%s", path, suffix) < 0
        || !SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) goto done;
    surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!surface || !tv_render_read_rgba(renderer, NULL, surface->pixels, surface->pitch) || !SDL_SaveBMP(surface, filename)) goto done;
    ok = 1;
done:
    if (!ok) fprintf(stderr, "Cannot capture frontend screen: %s\n", SDL_GetError());
    SDL_DestroySurface(surface);
    SDL_free(filename);
    return ok;
}

typedef struct {
    TvTunnelFlight flight;
    TvPickups pickups;
    TvObjects objects;
    TvModelScene *models;
    TvFighter *fighters;
    TvTank *tanks;
    TvWeaponTarget *targets;
} TunnelScene;

static void tunnel_scene_free(TunnelScene *scene)
{
    tv_tunnel_flight_free(&scene->flight);
    tv_pickups_free(&scene->pickups);
    tv_objects_free(&scene->objects);
    tv_model_scene_free(scene->models);
    free(scene->fighters);
    free(scene->tanks);
    free(scene->targets);
    *scene = (TunnelScene){0};
}

static void tunnel_scene_swap(TunnelScene *scene, TvTunnelFlight *flight, TvPickups *pickups,
                               TvObjects *objects, TvModelScene **models, TvFighter **fighters,
                               TvTank **tanks, TvWeaponTarget **targets)
{
    TunnelScene previous = {*flight, *pickups, *objects, *models, *fighters, *tanks, *targets};
    *flight = scene->flight; *pickups = scene->pickups; *objects = scene->objects;
    *models = scene->models; *fighters = scene->fighters; *targets = scene->targets;
    *tanks = scene->tanks;
    *scene = previous;
}

static int tunnel_scene_draw_mouths(const TvTunnelFlight *active, const TunnelScene *others, size_t count,
                                    SDL_Renderer *renderer, const TvTerrain *terrain,
                                    const TvFlightCamera *camera)
{
    size_t i;
    if (!tv_tunnel_draw_mouth(active, renderer, terrain, camera)) return 0;
    for (i = 0; i < count; ++i)
        if (!tv_tunnel_draw_mouth(&others[i].flight, renderer, terrain, camera)) return 0;
    return 1;
}

typedef struct {
    const TvTunnelFlight *active;
    const TunnelScene *others;
    size_t count;
    int hidden;
} TunnelMouths;

static int draw_surface_tunnel_mouths(void *context, SDL_Renderer *renderer,
                                      const TvTerrain *terrain, const TvFlightCamera *camera)
{
    const TunnelMouths *mouths = context;
    if (mouths->hidden) return 1;
    return tunnel_scene_draw_mouths(mouths->active, mouths->others, mouths->count,
                                    renderer, terrain, camera);
}

static int refresh_check_terrain(TvTerrain *terrain, int smooth)
{
    if (!smooth) return 1;
    free(terrain->smooth_heights);
    terrain->smooth_heights = NULL;
    terrain->smooth_enabled = 0;
    return tv_terrain_smooth(terrain);
}

static int check_surface_portal(SDL_Renderer *renderer, TvTerrain *terrain, SDL_Texture *textures,
                                 SDL_Texture *sky, TvTunnelFlight *tunnel, int gpu_terrain)
{
    TvObjects objects = {0};
    TvPickups pickups = {0};
    TvEnemyShots shots = {0};
    TunnelMouths mouths = {tunnel, NULL, 0, 0};
    TvTunnelPortal saved_portal = tunnel->portals.portals[0];
    TvTunnelSegment saved_segment = tunnel->tunnel.segments[0];
    SDL_Texture *saved_mouth = tunnel->mouth;
    SDL_Surface *surface = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
    unsigned char *pixels = NULL, *heights = NULL;
    float *saved_smooth = terrain->smooth_heights;
    int saved_smooth_enabled = terrain->smooth_enabled;
    size_t bytes;
    int test, ok = 0, width, height, cached_checks = 0;
    terrain->smooth_heights = NULL;
    terrain->smooth_enabled = 0;
    if (!surface || !SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) goto done;
    bytes = (size_t)width * height * 4;
    pixels = malloc(bytes);
    heights = malloc(sizeof(terrain->heights));
    if (heights) memcpy(heights, terrain->heights, sizeof(terrain->heights));
    if (!pixels || !heights) { fprintf(stderr, "Cannot allocate portal occlusion check\n"); goto done; }
    if (!SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, 251, 1, 253, 255))) goto done;
    tunnel->mouth = tv_gpu_texture_from_surface(renderer, surface);
    if (!tunnel->mouth) goto done;
    tunnel->portals.portals[0].entrance[0] = 0;
    tunnel->portals.portals[0].entrance[2] = 3 * 1048576;
    tunnel->portals.portals[0].exit_mode = 0;
    tunnel->tunnel.segments[0].start_rx = tunnel->tunnel.segments[0].start_ry = 3072;
    for (test = 0; test < 5; ++test) {
        TvFlightCamera eye = {.y = 1.5, .pitch = -.4636476090008061, .width = width, .height = height};
        size_t colored = 0, p;
        int distance = test < 3 ? 3 : test == 3 ? 8 : 11;
        tunnel->portals.portals[0].entrance[2] = distance * 1048576;
        if (test >= 3) eye.pitch = atan(-eye.y / distance);
        memset(terrain->heights, 0, sizeof(terrain->heights));
        if (test == 1 || test == 2) memset(terrain->heights + (test == 1 ? 2 : 5) * 256, 128, 256);
        if (!refresh_check_terrain(terrain, saved_smooth_enabled)) goto done;
        if (gpu_terrain && !upload_gpu_terrain(tv_gpu_scene_get(renderer), terrain, textures)) goto done;
        if (!draw_flight_view(renderer, terrain, textures, sky, NULL, &objects, NULL, NULL, &pickups,
                               &eye, NULL, NULL, &shots, 0, &eye, NULL, 0, TV_SPACE_SURFACE, -1,
                               draw_surface_tunnel_mouths, &mouths, NULL, NULL, gpu_terrain)
            || !tv_render_read_rgba(renderer, NULL, pixels, width * 4)) goto done;
        if (gpu_terrain && tv_gpu_scene_terrain_was_drawn(tv_gpu_scene_get(renderer))) ++cached_checks;
        for (p = 0; p < (size_t)width * height; ++p)
            colored += pixels[4 * p] == 251 && pixels[4 * p + 1] == 1 && pixels[4 * p + 2] == 253;
        printf("Portal occlusion %d: %zu visible pixels\n", test, colored);
        if (((test == 1 || test == 4) && colored)
            || ((test == 0 || test == 2 || test == 3) && colored < (test == 3 ? 10 : 100))) {
            fprintf(stderr, "Tunnel mouth visibility did not respect foreground terrain\n"); goto done;
        }
    }
    for (test = 0; test < 3; ++test) {
        TvFlightCamera eye = {.x = .5, .y = 255.0 / 32.0, .z = .5,
                              .pitch = test == 0 ? -1.2 : 1.2, .width = width, .height = height};
        size_t colored = 0;
        memset(terrain->heights, test == 2 ? 255 : 240, sizeof(terrain->heights));
        if (!refresh_check_terrain(terrain, saved_smooth_enabled)) goto done;
        if (!draw_flight_view(renderer, terrain, textures, sky, NULL, &objects, NULL, NULL, &pickups,
                              &eye, NULL, NULL, &shots, 0, &eye, NULL, 0, TV_SPACE_CAVE, -1,
                              NULL, NULL, NULL, NULL, 0)
            || !tv_render_read_rgba(renderer, NULL, pixels, width * 4)) goto done;
        for (size_t p = 0; p < (size_t)width * height; ++p)
            colored += pixels[4 * p] || pixels[4 * p + 1] || pixels[4 * p + 2];
        if ((test < 2 && colored < 100) || (test == 2 && colored != 0)) {
            fprintf(stderr, "Cave %s rendering failed: %zu colored pixels\n",
                    test == 0 ? "floor" : test == 1 ? "ceiling" : "solid rock", colored);
            goto done;
        }
    }
    {
        TvObjectDefinition def = {.logic = 0x1f};
        TvObject object = {.strength = 1};
        TvObjects boss = {.objects = &object, .object_count = 1,
                          .definitions = &def, .definition_count = 1};
        TvFighter scratch;
        TvWeaponTarget target = {0};
        const TvFighter *pose;
        memset(terrain->heights, 220, sizeof(terrain->heights));
        if (!refresh_check_terrain(terrain, saved_smooth_enabled)) goto done;
        pose = world_object_pose(terrain, &boss, NULL, NULL, 0, 0, &scratch);
        if (!pose || !update_weapon_targets(&target, &boss, NULL, NULL, terrain, NULL, 0)
            || fabs(pose->y - tv_cave_ceiling(terrain, 0, 0)) > 1e-9
            || fabs(target.y - pose->y) > 1e-9
            || !update_weapon_targets(&target, &boss, NULL, NULL, terrain, NULL, -1)
            || fabs(target.y - tv_terrain_height(terrain, 0, 0)) > 1e-9) {
            fprintf(stderr, "Cave boss render and target heights disagree\n"); goto done;
        }
    }
    if (gpu_terrain && !cached_checks) {
        fprintf(stderr, "Portal occlusion check never used the GPU terrain buffer\n"); goto done;
    }
    ok = 1;
done:
    if (heights) memcpy(terrain->heights, heights, sizeof(terrain->heights));
    free(terrain->smooth_heights);
    terrain->smooth_heights = saved_smooth;
    terrain->smooth_enabled = saved_smooth_enabled;
    if (tunnel->mouth != saved_mouth) SDL_DestroyTexture(tunnel->mouth);
    tunnel->mouth = saved_mouth;
    tunnel->portals.portals[0] = saved_portal;
    tunnel->tunnel.segments[0] = saved_segment;
    SDL_DestroySurface(surface);
    free(pixels); free(heights);
    if (!ok) fprintf(stderr, "Portal occlusion check failed: %s\n", SDL_GetError());
    return ok;
}

static int check_surface_models(SDL_Renderer *renderer, const TvTerrain *source,
                                TvModelScene *models, const TvObjects *objects, int gpu_terrain)
{
    const unsigned char marker[3] = {251, 1, 253};
    TvObjects empty = {0}, single = *objects;
    TvObject object = {.strength = 1};
    TvPickups pickups = {0};
    TvEnemyShots shots = {0};
    TvTerrain *terrain = malloc(sizeof(*terrain));
    SDL_Surface *surface = NULL;
    SDL_Texture *background = NULL;
    unsigned char *reference = NULL, *pixels = NULL, *background_pixels = NULL;
    size_t bytes, definition = 0;
    double largest = 0;
    int width, height, ok = 0, terrain_initialized = 0, cached_checks = 0;
    single.objects = &object; single.object_count = 1;
    for (size_t i = 0; i < objects->definition_count; ++i) {
        double radius;
        object.definition = (int32_t)i;
        radius = tv_model_scene_object_radius(models, &object);
        if (radius > largest && radius <= .75 && !objects->definitions[i].motion_weapon.speed) {
            largest = radius; definition = i;
        }
    }
    object.definition = (int32_t)definition;
    if (!largest || !terrain || !SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) goto done;
    {
        TvFlightCamera camera = {.x = .5, .z = .5, .gpu = tv_gpu_scene_get(renderer)};
        TvFlightDrawItem *items = NULL;
        size_t count = 0, capacity = 0;
        int added = surface_item_add(&items, &count, &capacity, &camera, .5, .5, 2, 0, 1, 5);
        size_t expected = camera.gpu ? 1 : 25;
        if (added && count == expected)
            added = surface_item_add(&items, &count, &capacity, &camera, 8, .5, 1, 0, 1, 5);
        int valid = added && count == expected;
        free(items);
        if (!valid) {
            fprintf(stderr, "Surface model window/slice selection failed\n"); goto done;
        }
    }
    *terrain = *source;
    terrain->smooth_heights = NULL;
    terrain->smooth_enabled = 0;
    terrain_initialized = 1;
    /* This exact-pixel visibility test isolates occlusion from atmospheric extinction. */
    terrain->atmosphere.enabled = 0;
    memset(terrain->tiles, 0, sizeof(terrain->tiles));
    surface = SDL_CreateSurface(TV_TILE_SIZE, TV_TILE_SIZE * TV_FOG_LEVELS, SDL_PIXELFORMAT_RGBA32);
    if (!surface || !SDL_FillSurfaceRect(surface, NULL, SDL_MapSurfaceRGBA(surface, marker[0], marker[1], marker[2], 255)))
        goto done;
    background = tv_gpu_texture_from_surface(renderer, surface);
    if (!background) goto done;
    bytes = (size_t)width * height * 4;
    reference = malloc(bytes); pixels = malloc(bytes); background_pixels = malloc(bytes);
    if (!reference || !pixels || !background_pixels) {
        fprintf(stderr, "Cannot allocate model occlusion check\n"); goto done;
    }
    for (int kind = 0; kind < 2; ++kind) for (int test = 0; test < 20; ++test) {
        if (!kind && test >= 18) continue;
        double radius = kind ? largest : tv_model_scene_player_radius(models);
        double angle = test * 6.283185307179586 / 8;
        double center = test < 8 ? .995 : 1.005;
        TvFlightCamera ship = {.x = center, .y = radius + .02, .z = center, .yaw = .7, .roll = .2};
        TvFlightCamera eye = {.x = center - 3 * radius * sin(angle), .y = ship.y + 1.5 * radius,
            .z = center - 3 * radius * cos(angle), .yaw = angle, .pitch = -atan(.5),
            .width = width, .height = height, .near_clip = .002};
        TvFighter pose;
        size_t visible = 0, expected = 0, changed = 0;
        if (test >= 8 && test < 16) {
            eye.x = center - 1.5 * radius * sin(angle);
            eye.z = center - 1.5 * radius * cos(angle);
            eye.y = ship.y + 3 * radius;
            eye.pitch = -atan(2);
        }
        memset(terrain->heights, 0, sizeof(terrain->heights));
        if (test >= 16) {
            ship.x = .5; ship.z = test < 18 ? 3.25 : test == 18 ? 8.25 : 12.25;
            eye.x = .5; eye.y = 1.5; eye.z = .25; eye.yaw = 0;
            eye.pitch = atan((ship.y - eye.y) / (ship.z - eye.z));
            if (test < 18) memset(terrain->heights + (test == 16 ? 2 : 5) * 256, 255, 256);
        }
        if (!refresh_check_terrain(terrain, source->smooth_enabled)) goto done;
        if (gpu_terrain && (test == 0 || test >= 16)
            && !upload_gpu_terrain(tv_gpu_scene_get(renderer), terrain, background)) goto done;
        pose = (TvFighter){.enabled = 1, .x = ship.x, .y = ship.y, .z = ship.z,
                           .yaw = ship.yaw};
        if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)) goto done;
        if (kind) {
            if (!tv_model_scene_draw_flight_object(models, renderer, terrain, &single, 0, &eye, &pose))
                goto done;
        } else if (!tv_model_scene_draw_player(models, renderer, terrain, &ship, &eye)) goto done;
        if (!tv_render_read_rgba(renderer, NULL, reference, width * 4)
            || !draw_flight_view(renderer, terrain, background, background, models, &empty,
                NULL, NULL, &pickups, &ship, NULL, NULL, &shots, 0, &eye, NULL, 0, TV_SPACE_SURFACE, -1, NULL, NULL, NULL, NULL, gpu_terrain)
            || !tv_render_read_rgba(renderer, NULL, background_pixels, width * 4)
            || !draw_flight_view(renderer, terrain, background, background, models, kind ? &single : &empty,
                NULL, NULL, &pickups, &ship, kind ? &pose : NULL, NULL, &shots, 0, &eye,
                NULL, !kind, TV_SPACE_SURFACE, -1, NULL, NULL, NULL, NULL, gpu_terrain)
            || !tv_render_read_rgba(renderer, NULL, pixels, width * 4)) goto done;
        if (gpu_terrain && tv_gpu_scene_terrain_was_drawn(tv_gpu_scene_get(renderer))) ++cached_checks;
        for (size_t p = 0; p < (size_t)width * height; ++p) {
            int differs = memcmp(pixels + p * 4, background_pixels + p * 4, 3) != 0;
            changed += differs;
            if (reference[p * 4] > 16 || reference[p * 4 + 1] > 16 || reference[p * 4 + 2] > 16) {
                ++expected; visible += differs;
            }
        }
        printf("Surface model %s, view %d: %zu/%zu visible, %zu changed pixels\n",
               kind ? objects->definitions[object.definition].model : "SHIP", test, visible, expected, changed);
        if (expected < (test >= 16 ? 5 : 100)
            || (test == 16 || test == 19 ? changed != 0 : expected - visible > expected / 100 + 1)) {
            fprintf(stderr, "Model visibility did not respect terrain tile boundaries\n"); goto done;
        }
    }
    if (gpu_terrain && !cached_checks) {
        fprintf(stderr, "Model occlusion check never used the GPU terrain buffer\n"); goto done;
    }
    ok = 1;
done:
    if (terrain_initialized) free(terrain->smooth_heights);
    free(terrain); free(reference); free(pixels); free(background_pixels);
    SDL_DestroyTexture(background); SDL_DestroySurface(surface);
    if (!ok) fprintf(stderr, "Surface model occlusion check failed: %s\n", SDL_GetError());
    return ok;
}

static int tunnel_scene_load(TunnelScene *scene, const char *path, const char *level, size_t index,
                             SDL_Renderer *renderer, const TvTerrain *terrain, const double radii[TV_PICKUP_TYPES],
                             TvDifficulty difficulty)
{
    const char *name;
    size_t n;
    if (!tv_tunnel_flight_load_level(&scene->flight, path, level, index, renderer, terrain)) return 0;
    if (!scene->flight.portals.count) return 1;
    name = scene->flight.portals.portals[index].level;
    if (!tv_pickups_load(path, name, &scene->pickups)
        || !tv_objects_load(path, name, &scene->objects)) goto fail;
    tv_game_apply_difficulty(&scene->objects, difficulty);
    for (n = 0; n < scene->pickups.count; ++n) {
        TvPickup *p = &scene->pickups.items[n];
        p->radius = radii[p->type];
    }
    scene->models = tv_model_scene_create(path, renderer, terrain, &scene->objects);
    if (!scene->models) goto fail;
    if (!scene->objects.object_count) return 1;
    scene->fighters = calloc(scene->objects.object_count, sizeof(*scene->fighters));
    scene->tanks = calloc(scene->objects.object_count, sizeof(*scene->tanks));
    scene->targets = calloc(scene->objects.object_count, sizeof(*scene->targets));
    if (!scene->fighters || !scene->tanks || !scene->targets) {
        fprintf(stderr, "Cannot allocate tunnel enemy state for %s\n", name); goto fail;
    }
    for (n = 0; n < scene->objects.object_count; ++n) {
        const TvObject *obj = &scene->objects.objects[n];
        const TvObjectDefinition *def = &scene->objects.definitions[obj->definition];
        const TvModel *model = tv_model_scene_model(scene->models, obj->definition);
        if (!model || model->scale <= 0) {
            fprintf(stderr, "Missing tunnel object model %zu in %s\n", n, name); goto fail;
        }
        tv_fighter_init_tunnel(&scene->fighters[n], obj, def);
        if (!tv_tank_init(&scene->tanks[n], obj, def, NULL, model)) goto fail;
        tv_weapon_target_bounds(&scene->targets[n], model, def->logic);
    }
    return 1;
fail:
    tunnel_scene_free(scene);
    return 0;
}

int tv_game_run(int argc, char **argv)
{
    const char *path = "TV/CDROM.POD", *output = NULL;
    const char *level_name = "ARTIC.LVL";
    TvCampaign campaign = {0};
    TvPilotProfile profile = {0};
    int reload_level = 0, load_reason = 0, check_level = 0, loading_level = 0;
    int menu_started = 0, menu_start = 0;
    int check_startup = 0;
    int check_portals = 0, check_models = 0, check_terrain_buffer = 0;
    int saved_sound = 100, saved_music = 100, saved_fullscreen = 1;
    char previous_briefing[64] = "";
    char *startup_path = NULL;
    int check = 0, check_audio = 0, check_tunnel = 0, tunnel_frames = 0, entry_frames = 0;
    int test_mode = 0, check_pickups = 0, check_afterburner = 0, afterburner_frames = 0;
    int pilot_enabled = 0;
#ifdef TV_FLIGHT_CHECK
    int explicit_level = 0, standalone_check = 0;
    const char *pilot_level = NULL;
    TvTestPilot pilot = {0};
    TvPilotInput pilot_input = {0};
    TvTestRecording *recording = NULL;
    const char *record_path = NULL;
    int pilot_complete = 0, pilot_finishing = 0;
    long pilot_frame_limit = 0, pilot_frames = 0;
#endif
    int afterburner_start_fuel = 0;
    int pickup_check_stage = 0;
    int check_performance = 0, performance_frames = 0;
    int output_width = WIDTH, output_height = HEIGHT, check_widescreen = 0, check_fullscreen = 0;
    int check_cinematics = 0, cinematic_frames = 0, cinematic_departed = 0, cinematic_captured = 0;
    int frontend_enabled = 1, check_frontend = 0, frontend_stage = 0, frontend_frames = 0;
    int frontend_new_game = 0, frontend_music = -1;
    int frontend_texture_mode = 0;
    int check_boss = 0, boss_check_stage = 0, boss_check_frames = 0;
    int32_t boss_check_part = -1;
    size_t boss_waypoint = SIZE_MAX;
    int boss_music_changed = 0;
    double status_notice_time = 0;
    const char *status_notice = NULL;
    unsigned tunnels_found = 0;
    TvFrontend front = {0};
    TvFlightCamera frontend_paused = {0};
    TvDebrief frontend_expected = {0};
    Uint64 performance_start = 0;
    Uint64 performance_scene = 0, performance_mouth = 0, performance_overlay = 0, performance_present = 0;
    unsigned fps = 0, fps_frames = 0;
    int fighter_ai = 1, tank_ai = 1, show_hud = 1;
    int third_person = 0, no_sound = 0, no_music = 0;
    int fog_enabled = 1, skylight_enabled = 1, sunlight_enabled = 1, i, running = 1, ok = 0;
    int smooth_terrain = 1;
    int gpu_terrain_enabled = 1;
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvMission mission = {0};
    TvObjects objects = {0};
    TvFlightCamera camera;
    TvChaseCamera chase = {0};
    TvFlightControls flight_controls = {0};
    TvCinematic cinema = {0};
    SDL_Keycode cinematic_skip_key = SDLK_UNKNOWN;
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    TvGpuScene *gpu_scene = NULL;
    int software_check = 0;
    const char *texture_cache = NULL;
    /* The FSR1 frame upscale: TV_FSR1 overrides the persisted render mode
       for the session (performance, quality or off). */
    const char *fsr1 = getenv("TV_FSR1");
    int fsr1_override = -1;
    if (fsr1) {
        if (!strcmp(fsr1, "performance") || !strcmp(fsr1, "4")) fsr1_override = 4;
        else if (!strcmp(fsr1, "quality") || !strcmp(fsr1, "2")) fsr1_override = 2;
        else if (!strcmp(fsr1, "off") || !strcmp(fsr1, "0")) fsr1_override = 0;
        else fprintf(stderr, "Unknown TV_FSR1 mode %s (performance, quality or off)\n", fsr1);
    }
    /* The persisted mode loads once the texture directory exists; without
       it (the standalone checks) only the override or the native path
       applies. */
    fsr1_factor = fsr1_override >= 0 ? fsr1_override : 0;
    SDL_Texture *textures = NULL, *sky = NULL;
    TvModelScene *models = NULL;
    TvModelScene *tunnel_models = NULL;
    TvModelScene *pickup_models = NULL;
    TvObjectDefinition pickup_defs[TV_PICKUP_TYPES] = {0};
    TvObject pickup_objects[TV_PICKUP_TYPES] = {0};
    TvObjects pickup_object_list = {.definitions = pickup_defs, .definition_count = TV_PICKUP_TYPES,
                                    .objects = pickup_objects, .object_count = TV_PICKUP_TYPES};
    TvPickups tunnel_pickups = {0}, surface_pickups = {0};
    double pickup_radii[TV_PICKUP_TYPES] = {0};
    TvObjects tunnel_objects = {0};
    TvFighter *tunnel_fighters = NULL;
    TvTank *tunnel_tanks = NULL;
    TvWeaponTarget *tunnel_targets = NULL;
    TvNotice *notice = NULL;
    TvHud *hud = NULL;
    TvAudio *audio = NULL;
    TvEffects *effects = NULL;
    TvFighter *fighters = NULL;
    TvTank *tanks = NULL;
    TvEnemyShots shots = {0};
    TvPlayerHealth health = {.shields = 65535};
    TvAfterburner afterburner = {0};
    TvRoute route = {0};
    TvTunnelFlight tunnel = {0};
    TvWorldSpace world_space = TV_SPACE_SURFACE;
    TunnelScene *other_tunnels = NULL;
    unsigned char *found_tunnels = NULL;
    size_t tunnel_count = 0, current_tunnel = 0;
    TvPlayerWeapon weapon = {0};
    double bomb_flash = 0;
    TvWeaponTarget *weapon_targets = NULL;
    TvModel sight = {0};
    unsigned char sight_palette[768];
    int sight_enabled = 1;
    double sight_time = 0;
    TvHudState hud_state = {.health = &health, .afterburner = &afterburner, .player = &camera, .mission = &mission,
                            .objects = &objects, .weapon = &weapon};
    size_t check_fighter = SIZE_MAX;
    size_t check_tank = SIZE_MAX;
    size_t check_bunker = SIZE_MAX;
    unsigned char *before = NULL, *after = NULL;
    double speed = TV_FLIGHT_START_SPEED, actual_speed = TV_FLIGHT_START_SPEED, accumulator = 0;
    double pickup_anim = 0, model_anim = 0;
    Uint64 last, fps_start;
    if (!terrain) { fprintf(stderr, "Cannot allocate terrain\n"); return 1; }
    for (i = 1; i < argc; ++i) {
#ifdef TV_FLIGHT_CHECK
        if (!strcmp(argv[i], "--test-mode") || !strcmp(argv[i], "--testmode")) {
            test_mode = health.invulnerable = 1;
            afterburner.fuel = 100;
            afterburner.unlimited = 1;
        }
        else if (!strcmp(argv[i], "--smooth-terrain")) smooth_terrain = 1;
        else if (!strcmp(argv[i], "--no-terrain-buffer")) gpu_terrain_enabled = 0;
        else if (!strcmp(argv[i], "--no-ao")) ambient_occlusion = 0;
        else if (!strcmp(argv[i], "--check-menu")) check_frontend = 1;
        else if (!strcmp(argv[i], "--check-startup")) check_startup = 1;
        else if (!strcmp(argv[i], "--pilot")) pilot_enabled = 1;
        else if (!strcmp(argv[i], "--record") && i + 1 < argc) record_path = argv[++i];
        else if (!strcmp(argv[i], "--pilot-level") && i + 1 < argc) pilot_level = argv[++i];
        else if (!strcmp(argv[i], "--pilot-frame-limit") && i + 1 < argc) {
            char *end;
            const char *value = argv[++i];
            errno = 0;
            pilot_frame_limit = strtol(value, &end, 10);
            if (errno || end == value || *end || pilot_frame_limit <= 0) {
                fprintf(stderr, "Invalid pilot frame limit\n"); goto done;
            }
        }
        else if (!strcmp(argv[i], "--check-boss")) { check_boss = 1; level_name = "canyon6.lvl"; }
        else if (!strcmp(argv[i], "--check-ending")) check_frontend = 2;
        else if (!strcmp(argv[i], "--check-level")) check_level = 1;
        else if (!strcmp(argv[i], "--check-portals")) check_portals = 1;
        else if (!strcmp(argv[i], "--check-models")) check_models = 1;
        else if (!strcmp(argv[i], "--check-terrain-buffer")) check_terrain_buffer = 1;
        else if (!strcmp(argv[i], "--texture-cache") && i + 1 < argc) texture_cache = argv[++i];
        else if (!strcmp(argv[i], "--level") && i + 1 < argc) {
            level_name = argv[++i];
            explicit_level = 1;
        }
        else if (!strcmp(argv[i], "--check-cinematics")) check_cinematics = 1;
        else if (!strcmp(argv[i], "--check")) {
            check = 1;
            fighter_ai = tank_ai = show_hud = 0;
        }
        else if (!strcmp(argv[i], "--check-defaults")) {
            check = check_audio = 1;
        }
        else if (!strcmp(argv[i], "--check-audio")) check_audio = 1;
        else if (!strcmp(argv[i], "--check-tunnel")) check_tunnel = 1;
        else if (!strcmp(argv[i], "--check-pickups")) check_tunnel = check_pickups = 1;
        else if (!strcmp(argv[i], "--check-afterburner")) check_afterburner = 1;
        else if (!strcmp(argv[i], "--check-performance")) check_performance = 1;
        else if (!strcmp(argv[i], "--check-fullscreen")) check_fullscreen = 1;
        else if (!strcmp(argv[i], "--check-widescreen")) {
            check_widescreen = 1;
            output_width = 1920;
            output_height = 1080;
        }
        else if (!strcmp(argv[i], "--window") && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &output_width, &output_height) != 2
                || output_width <= 0 || output_height <= 0) {
                fprintf(stderr, "Invalid --window size\n"); goto done;
            }
        }
        else if (!strcmp(argv[i], "--fighter-ai")) fighter_ai = 1;
        else if (!strcmp(argv[i], "--tank-ai")) tank_ai = 1;
        else if (!strcmp(argv[i], "--third-person")) third_person = 1;
        else if (!strcmp(argv[i], "--hud")) show_hud = 1;
        else if (!strcmp(argv[i], "--no-fog")) fog_enabled = 0;
        else if (!strcmp(argv[i], "--no-skylight")) skylight_enabled = 0;
        else if (!strcmp(argv[i], "--no-sunlight")) sunlight_enabled = 0;
        else if (!strcmp(argv[i], "--no-sound")) no_sound = 1;
        else if (!strcmp(argv[i], "--no-music")) no_music = 1;
        else if (!strcmp(argv[i], "--pod") && i + 1 < argc) path = argv[++i];
        else if (!strcmp(argv[i], "--output") && i + 1 < argc) output = argv[++i];
        else { fprintf(stderr, "Usage: %s [--test-mode]\n", argv[0]); goto done; }
#else
        fprintf(stderr, "Unknown option: %s\nUsage: %s\n", argv[i], argv[0]);
        goto done;
#endif
    }
    if (check_audio && (!check || no_sound || (!fighter_ai && !tank_ai))) {
        fprintf(stderr, "--check-audio requires --check, an AI option and sound enabled\n");
        goto done;
    }
    if (check_widescreen && (!output || check || check_tunnel || check_afterburner
                            || check_performance || check_fullscreen)) {
        fprintf(stderr, "--check-widescreen requires --output and cannot be combined with other checks\n");
        goto done;
    }
#ifdef TV_FLIGHT_CHECK
    if (record_path && no_sound) {
        fprintf(stderr, "--record requires enabled audio\n"); goto done;
    }
    if ((pilot_frame_limit || pilot_level) && !pilot_enabled) {
        fprintf(stderr, "--pilot-level and --pilot-frame-limit require --pilot\n"); goto done;
    }
    if (pilot_enabled && (output || check || check_audio || check_tunnel || check_afterburner
                          || check_performance || check_widescreen || check_fullscreen
                          || check_cinematics || check_frontend || check_boss || check_level
                          || check_portals || check_models || check_terrain_buffer)) {
        fprintf(stderr, "--pilot cannot be combined with standalone checks or --output\n"); goto done;
    }
#endif
    afterburner_start_fuel = afterburner.fuel;
#ifdef TV_FLIGHT_CHECK
    standalone_check = output || check || check_audio || check_tunnel || check_afterburner
        || check_performance || check_widescreen || check_fullscreen || check_cinematics
        || check_frontend || check_boss || check_level || check_portals || check_models || check_terrain_buffer;
    if (record_path && (standalone_check || check_startup)) {
        fprintf(stderr, "--record cannot be combined with standalone checks or --output\n"); goto done;
    }
    /* An explicit level starts the pilot straight in the flight, without the
       menu flow that would otherwise pick its own episode. */
    frontend_enabled = check_frontend || (pilot_enabled && !explicit_level)
        || !(explicit_level || standalone_check);
#endif
    if (test_mode) puts("Test mode enabled: player damage disabled, unlimited afterburner.");
    {
        const char *slash = last_separator(path);
        size_t directory = slash ? (size_t)(slash - path + 1) : 0;
        startup_path = malloc(directory + sizeof("STARTUP.POD"));
        if (!startup_path) { fprintf(stderr, "Cannot allocate startup archive path\n"); goto done; }
        memcpy(startup_path, path, directory);
        memcpy(startup_path + directory, "STARTUP.POD", sizeof("STARTUP.POD"));
    }
    if (frontend_enabled || check_level || pilot_enabled) {
        char *directory = SDL_strdup(startup_path);
        char *slash;
        if (!directory) { fprintf(stderr, "Cannot allocate campaign directory\n"); goto done; }
        slash = last_separator(directory);
        if (slash) slash[1] = 0;
        else directory[0] = 0;
        i = tv_campaign_load(directory, &campaign);
        SDL_free(directory);
        if (!i) goto done;
#ifdef TV_FLIGHT_CHECK
        if (pilot_level) {
            int found = 0;
            for (size_t episode = 0; episode < 3 && !found; ++episode)
                for (size_t stage = 0; stage < campaign.episodes[episode].entry_count; ++stage)
                    if (!SDL_strcasecmp(pilot_level, campaign.episodes[episode].entries[stage].level_name)) {
                        campaign.episode = episode;
                        campaign.level = stage;
                        found = 1;
                        break;
                    }
            if (!found) { fprintf(stderr, "Pilot level is not in the campaign: %s\n", pilot_level); goto done; }
            printf("Test pilot starts at %s; earlier levels are not tested.\n", pilot_level);
        } else if (explicit_level) {
            /* --level starts the pilot there as well. */
            int found = 0;
            for (size_t episode = 0; episode < 3 && !found; ++episode)
                for (size_t stage = 0; stage < campaign.episodes[episode].entry_count; ++stage)
                    if (!SDL_strcasecmp(level_name, campaign.episodes[episode].entries[stage].level_name)) {
                        campaign.episode = episode;
                        campaign.level = stage;
                        found = 1;
                        break;
                    }
            if (!found) { fprintf(stderr, "Pilot level is not in the campaign: %s\n", level_name); goto done; }
            printf("Test pilot starts at %s; earlier levels are not tested.\n", level_name);
        }
#endif
        if (frontend_enabled || pilot_enabled) level_name = tv_campaign_current(&campaign)->level_name;
    }
load_level:
    /* The menu needs no level: the first start loads only the ship-selection
       models; the level loads when a game starts. */
    menu_start = !menu_started && frontend_enabled && !pilot_enabled && !check_level;
#ifdef TV_FLIGHT_CHECK
    pilot = (TvTestPilot){0};
    pilot_input = (TvPilotInput){0};
#endif
    loading_level = 1;
    reload_level = 0;
    boss_waypoint = SIZE_MAX;
    boss_music_changed = 0;
    if (!menu_start) {
    printf("Loading level: %s\n", level_name);
    if (renderer) {
        /* The load blocks for a while; show it instead of a frozen frame. */
        int lw, lh;
        if (SDL_GetCurrentRenderOutputSize(renderer, &lw, &lh)) {
            float ls = (float)fmin(lw / 1280.0, lh / 720.0);
            float text_width = (float)strlen("LOADING LEVEL") * 21 * ls;
            if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer)
                && tv_hud_draw_text(renderer, lw / 2.0f - text_width / 2, lh / 2.0f - 10 * ls,
                                    3 * ls, "LOADING LEVEL", (SDL_Color){226, 137, 65, 255}))
                SDL_RenderPresent(renderer);
        }
    }
    if (!tv_terrain_load_level(path, level_name, terrain) || !tv_mission_load(path, level_name, &mission)
        || !tv_objects_load(path, level_name, &objects)
        || !tv_objects_validate_targets(&objects, &mission)) goto done;
    if (!tv_terrain_smooth(terrain)) goto done;
    terrain->smooth_enabled = smooth_terrain;
    tv_game_apply_difficulty(&objects, profile.difficulty);
    if (fog_enabled && !tv_terrain_load_fog(path, level_name, terrain)) goto done;
    camera = tv_flight_spawn(&mission, terrain);
    tv_frontend_init(&front, &objects);
    front.profile = profile;
    front.test_campaign = test_mode ? &campaign : NULL;
    front.sound_volume = saved_sound;
    front.music_volume = saved_music;
    front.fullscreen = saved_fullscreen;
    front.has_next = tv_campaign_has_next(&campaign);
    if (!tv_route_init(&route, &mission)) goto done;
    hud_state.waypoint = route.waypoint;
    if (!mission.waypoint_count || mission.waypoints[0].type != 6)
        fprintf(stderr, "No first-point spawn; using terrain origin\n");
    if (fighter_ai && objects.object_count) {
        size_t n;
        fighters = calloc(objects.object_count, sizeof(*fighters));
        if (!fighters) { fprintf(stderr, "Cannot allocate fighter simulation\n"); goto done; }
        for (n = 0; n < objects.object_count; ++n) {
            const TvObject *obj = &objects.objects[n];
            tv_fighter_init(&fighters[n], obj, &objects.definitions[obj->definition], terrain);
            if (check && fighters[n].enabled) {
                if (check_fighter == SIZE_MAX) check_fighter = n;
                else fighters[n].enabled = 0;
            }
        }
        if (check) {
            TvFighter *fighter;
            if (check_fighter == SIZE_MAX) {
                fprintf(stderr, "No active fighters available for rendering test\n"); goto done;
            }
            fighter = &fighters[check_fighter];
            fighter->x = camera.x + 3 * sin(camera.yaw);
            fighter->z = camera.z + 3 * cos(camera.yaw);
            fighter->x -= floor(fighter->x / 256.0) * 256.0;
            fighter->z -= floor(fighter->z / 256.0) * 256.0;
            fighter->y = camera.y;
            fighter->yaw = camera.yaw + 3.141592653589793;
            fighter->pitch = 0;
        }
        puts("Experimental fighter movement and shields enabled.");
    }
    } else {
        /* Menu-only start: the level data stays out of memory; the
           ship-selection preview models load after the renderer exists. */
        tv_frontend_init(&front, &objects);
        front.profile = profile;
        front.test_campaign = test_mode ? &campaign : NULL;
        front.sound_volume = saved_sound;
        front.music_volume = saved_music;
        front.fullscreen = saved_fullscreen;
        front.has_next = tv_campaign_has_next(&campaign);
        loading_level = 0;
    }
    menu_started = 1;
    if (!window) {
        if (!app_init_video()) goto done;
        if (!no_sound && ((!check && !output) || check_audio || check_frontend)) {
            audio = tv_audio_load(startup_path);
            if (!audio) goto done;
            if (!no_music && !frontend_enabled && !tv_audio_start_music(audio, path, level_name)) goto done;
        }
#ifdef TV_FLIGHT_CHECK
        software_check = strcmp(SDL_GetCurrentVideoDriver(), "dummy") == 0;
#endif
        if (!app_create_renderer(output_width, output_height,
                                 !check_fullscreen && (check || check_tunnel || check_afterburner
                                 || check_performance || check_widescreen || check_cinematics
                                 || check_startup || check_frontend || check_boss || check_level || check_portals || check_models || check_terrain_buffer || output),
                                 software_check, &window, &renderer)) goto done;
        {
            int prepare = 1;
#ifdef TV_FLIGHT_CHECK
            prepare = pilot_enabled || texture_cache != NULL || !standalone_check;
#endif
            if (prepare) {
                char *preferences = texture_cache ? SDL_strdup(texture_cache) : SDL_GetPrefPath("Velocitor", "Velocitor");
                int ready = preferences && tv_texture_init(preferences);
                /* The xBRZ texture enhancement is retired: the FSR1 frame
                   upscale replaces it, so the textures stay original and
                   the level-load enhancement cost is gone. */
                fsr1_factor = fsr1_override >= 0 ? fsr1_override : tv_render_mode_load();
                /* The pixel-exact rendering checks stay on the native path
                   unless TV_FSR1 explicitly selects the frame upscale. */
                if (check && fsr1_override < 0) fsr1_factor = 0;
                SDL_free(preferences);
                if (ready) ready = tv_texture_start();
                 if (!ready) {
                     SDL_PumpEvents();
                     if (texture_cache || SDL_HasEvent(SDL_EVENT_QUIT)) goto done;
                     fprintf(stderr, "Enhanced texture setup failed; using original textures\n");
                     if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Enhanced textures unavailable",
                         "Could not initialize enhanced textures. Original textures will be used.\n"
                         "Check the application log for details. Setup will be retried next time.", window)) goto done;
                     tv_texture_shutdown();
                 }
            }
        }
    }
    front.render_mode = fsr1_factor;
    front.ui_mode = tv_ui_mode_load();
    front.hud_mode = tv_hud_mode_load();
    front.texture_mode = tv_texture_mode_load();
    {
        /* Session overrides for the A/B captures, like TV_AI_SCALE. */
        const char *mode = SDL_getenv("TV_UI_MODE");
        if (mode && *mode) front.ui_mode = !strcmp(mode, "stretch");
        mode = SDL_getenv("TV_HUD_MODE");
        if (mode && *mode) front.hud_mode = !strcmp(mode, "wide");
    }
    if (!SDL_GetCurrentRenderOutputSize(renderer, &camera.width, &camera.height)) {
        fprintf(stderr, "Cannot read drawable size: %s\n", SDL_GetError()); goto done;
    }
    {
        const char *name = SDL_GetRendererName(renderer);
        if (!name) {
            fprintf(stderr, "Cannot inspect renderer: %s\n", SDL_GetError()); goto done;
        }
        SDL_GPUDevice *device = software_check ? NULL : SDL_GetGPURendererDevice(renderer);
        const char *driver = device ? SDL_GetGPUDeviceDriver(device) : NULL;
        /* Vulkan everywhere; macOS only exposes the Metal GPU backend. */
        int gpu_driver = driver && (!strcmp(driver, "vulkan")
#ifdef __APPLE__
            || !strcmp(driver, "metal")
#endif
        );
        if (!software_check && (strcmp(name, "gpu") != 0 || !gpu_driver)) {
            fprintf(stderr, "GPU renderer unavailable (selected %s)\n", name); goto done;
        }
        printf("Renderer: %s (%s)\n", name, software_check ? "software"
            : driver && !strcmp(driver, "metal") ? "Metal" : "Vulkan");
        if (!software_check && !gpu_scene) {
            /* The scene preset follows the render mode: quality carries 8x
               MSAA and 16x anisotropic filtering, performance 4x and 8x;
               the native path renders without either. */
            tv_gpu_scene_preset(fsr1_factor == 2 ? SDL_GPU_SAMPLECOUNT_8
                : fsr1_factor == 4 ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_1,
                fsr1_factor == 2 ? 16 : fsr1_factor == 4 ? 8 : 0);
            gpu_scene = tv_gpu_scene_create(renderer);
            if (!gpu_scene) goto done;
            puts("3D renderer: GPU perspective + D32 reverse-Z depth buffer");
        }
    }
    if (menu_start) {
        /* The ship-selection preview scene is created here; its model loads
           below, once the menu palette has arrived (the preview textures
           need a real palette to convert their indices). */
        models = tv_model_scene_create(path, renderer, terrain, &objects);
        if (!models) goto done;
    }
    if (!menu_start) {
    if (!sky_load(path, level_name, renderer, terrain, &sky)) goto done;
    PROFILE_STEP("level: sky loaded");
    terrain->light.enabled = skylight_enabled;
    if (!sunlight_enabled) terrain->light.sunlight = 0;
    if (!tv_pickups_load(path, level_name, &surface_pickups)) goto done;
    for (i = 0; i < TV_PICKUP_TYPES; ++i) {
        if (SDL_strlcpy(pickup_defs[i].model, tv_game_pickups[i].model,
                        sizeof(pickup_defs[i].model)) >= sizeof(pickup_defs[i].model)) {
            fprintf(stderr, "Pickup model name too long: %s\n", tv_game_pickups[i].model);
            goto done;
        }
        pickup_objects[i].definition = i;
        pickup_objects[i].strength = 1;
    }
    pickup_models = tv_model_scene_create(startup_path, renderer, terrain, &pickup_object_list);
    if (!pickup_models) goto done;
    PROFILE_STEP("level: pickup models loaded");
    {
        size_t n, v;
        for (n = 0; n < TV_PICKUP_TYPES; ++n) {
            const TvModel *model = tv_model_scene_model(pickup_models, n);
            if (!model || model->scale <= 0) goto done;
            for (v = 0; v < model->vertex_count; ++v) {
                const TvModelVertex *vertex = &model->vertices[v];
                double r = hypot(hypot(vertex->x, vertex->y), vertex->z) / model->scale / 16.0;
                pickup_radii[n] = fmax(pickup_radii[n], r);
            }
            if (pickup_radii[n] <= 0) {
                fprintf(stderr, "Pickup model has no bounding radius\n"); goto done;
            }
        }
        for (n = 0; n < surface_pickups.count; ++n)
            surface_pickups.items[n].radius = pickup_radii[surface_pickups.items[n].type];
    }
    {
        TunnelScene initial = {0};
        size_t n;
        if (!tunnel_scene_load(&initial, path, level_name, 0, renderer, terrain, pickup_radii, profile.difficulty)) goto done;
        tunnel_scene_swap(&initial, &tunnel, &tunnel_pickups, &tunnel_objects,
                          &tunnel_models, &tunnel_fighters, &tunnel_tanks, &tunnel_targets);
        tunnel_count = tunnel.portals.count;
        if (tunnel_count) {
            other_tunnels = calloc(tunnel_count, sizeof(*other_tunnels));
            found_tunnels = calloc(tunnel_count, 1);
            if (!other_tunnels || !found_tunnels) {
                fprintf(stderr, "Cannot allocate level tunnel state\n"); goto done;
            }
        }
        for (n = 1; n < tunnel_count; ++n)
            if (!tunnel_scene_load(&other_tunnels[n], path, level_name, n, renderer, terrain, pickup_radii, profile.difficulty))
                goto done;
    }
    if (check_pickups && (tunnel_pickups.count != 2 || tunnel_pickups.items[0].type != 6
                          || tunnel_pickups.items[1].type != 2)) {
        fprintf(stderr, "Unexpected Arctic tunnel pickup data\n"); goto done;
    }
    effects = tv_effects_load(startup_path, path, renderer, terrain);
    if (!effects) goto done;
    PROFILE_STEP("level: effects loaded");
    textures = terrain_atlas(renderer, terrain, fog_enabled, level_name, front.texture_mode);
    if (!textures) goto done;
    PROFILE_STEP("level: terrain atlas built");
    if (gpu_scene && gpu_terrain_enabled && !upload_gpu_terrain(gpu_scene, terrain, textures)) goto done;
    models = tv_model_scene_create(path, renderer, terrain, &objects);
    if (!models) goto done;
    PROFILE_STEP("level: object models loaded");
    if (!tv_model_scene_load_projectiles(models, startup_path, renderer, terrain,
                                         tv_game_projectile_models, TV_PROJECTILE_MODELS)) goto done;
    {
        TvPod pod = {0};
        const TvPodEntry *palette_entry;
        size_t n;
        if (!tv_pod_read(startup_path, &pod)) {
            fprintf(stderr, "Cannot open sight archive: %s\n", startup_path); goto done;
        }
        palette_entry = tv_pod_find(&pod, "ART\\VGA.ACT");
        if (!palette_entry || palette_entry->size != sizeof(sight_palette)
            || !tv_pod_read_entry(startup_path, palette_entry, sight_palette, sizeof(sight_palette))
            || !tv_model_load(startup_path, &pod, "TARGET.BIN", &sight)) {
            fprintf(stderr, "Cannot load original flight sight\n");
            tv_pod_free(&pod); goto done;
        }
        tv_pod_free(&pod);
        if (objects.object_count) {
            weapon_targets = calloc(objects.object_count, sizeof(*weapon_targets));
            if (!weapon_targets) { fprintf(stderr, "Cannot allocate weapon targets\n"); goto done; }
        }
        for (n = 0; n < objects.object_count; ++n) {
            const TvObject *obj = &objects.objects[n];
            const TvModel *model = tv_model_scene_model(models, obj->definition);
            if (!model || model->scale <= 0) {
                fprintf(stderr, "Missing model for weapon target %zu\n", n); goto done;
            }
            tv_weapon_target_bounds(&weapon_targets[n], model, objects.definitions[obj->definition].logic);
            if (fighters && fighters[n].enabled) {
                tv_fighter_set_radius(&fighters[n], terrain, tv_model_scene_object_radius(models, obj));
            }
        }
    }
    if ((fighter_ai || tank_ai) && objects.object_count) {
        size_t n;
        tanks = calloc(objects.object_count, sizeof(*tanks));
        if (!tanks) { fprintf(stderr, "Cannot allocate tank simulation\n"); goto done; }
        for (n = 0; n < objects.object_count; ++n) {
            const TvObject *obj = &objects.objects[n];
            const TvObjectDefinition *def = &objects.definitions[obj->definition];
            const TvModel *model;
            if (obj->strength <= 0) continue;
            model = tv_model_scene_model(models, obj->definition);
            if (!model || !tv_tank_init(&tanks[n], obj, def, terrain, model)) goto done;
            if (!tanks[n].pose.enabled) continue;
            if (check && def->logic != 10) { tanks[n].pose.enabled = 0; continue; }
            if (check && fighter_ai && !tank_ai) tanks[n].pose.enabled = 0;
            if (check && tank_ai) {
                if (check_tank == SIZE_MAX) check_tank = n;
                else tanks[n].pose.enabled = 0;
            }
        }
        if (check && tank_ai) {
            TvFighter *pose;
            if (check_tank == SIZE_MAX) {
                fprintf(stderr, "No active tanks available for rendering test\n"); goto done;
            }
            pose = &tanks[check_tank].pose;
            pose->x = camera.x + 2 * sin(camera.yaw);
            pose->z = camera.z + 2 * cos(camera.yaw);
            pose->x -= floor(pose->x / 256.0) * 256.0;
            pose->z -= floor(pose->z / 256.0) * 256.0;
            pose->y = camera.y;
            pose->yaw = camera.yaw + 3.141592653589793 - 0.4;
        }
        puts("Experimental stationary enemy weapons enabled.");
    }
    notice = tv_notice_load(startup_path, renderer);
    if (!notice) goto done;
    hud = tv_hud_load(startup_path, renderer);
    if (!hud) goto done;
    hud_state.fighters = fighters;
    hud_state.tanks = tanks;
    if (check_widescreen) {
        const double rolls[] = {0, 0.75, 1.5707963267948966, 3.141592653589793};
        size_t roll, corner;
        if (!models) goto done;
        for (roll = 0; roll < sizeof(rolls) / sizeof(rolls[0]); ++roll) {
            TvFlightCamera sky_view = camera;
            sky_view.y = 1000;
            sky_view.pitch = 0.2;
            sky_view.roll = rolls[roll];
            if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)
                || !draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models,
                             &pickup_object_list, &surface_pickups, &sky_view, fighters, tanks, &shots, 0))
                goto done;
            for (corner = 0; corner < 4; ++corner) {
                unsigned char pixel[4];
                SDL_Rect point = {corner & 1 ? camera.width - 1 : 0,
                                  corner & 2 ? camera.height - 1 : 0, 1, 1};
                if (!tv_render_read_rgba(renderer, &point, pixel, 4)
                    || !(pixel[0] || pixel[1] || pixel[2])) {
                    fprintf(stderr, "Full HD sky has an unrendered corner at roll %.3f: %s\n",
                            rolls[roll], SDL_GetError()); goto done;
                }
            }
        }
    }
    if (!models || !tv_model_scene_load_player(models, startup_path, renderer, terrain)
        || !tv_model_scene_load_departure(models, startup_path, renderer, terrain)
        || !draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera, fighters, tanks, &shots, third_person)
        || (!check && !tv_draw_player_weapon(renderer, models, terrain, &camera, third_person,
                                          &weapon, &sight, sight_palette, sight_enabled, sight_time))
        || (!check && (show_hud ? !tv_hud_draw(hud, renderer, &hud_state)
                           : (fighters || tanks) && !draw_shields(renderer, &health)))
        || (!check && test_mode && !tv_hud_draw_fps(renderer, 0))) goto done;
    }
    if ((frontend_enabled || check_level)
        && !tv_frontend_load(&front, startup_path, path, level_name, renderer)) goto done;
    if (menu_start) {
        /* The ship-selection preview converts its textures with the menu
           palette until a level load provides the level palette. */
        memcpy(terrain->palette, front.movie_palette, sizeof(front.movie_palette));
        if (!tv_model_scene_load_player(models, startup_path, renderer, terrain)) goto done;
    }
    if ((frontend_enabled || check_level)
        && front.briefing_model[0] && !tv_model_scene_load_briefing(models, startup_path, path, renderer, terrain,
                                         front.briefing_model, front.briefing_texture)) goto done;
    if (frontend_enabled && load_reason) {
        tv_frontend_begin_level(&front, load_reason != 2 || SDL_strcasecmp(previous_briefing, front.briefing_file));
        if (audio) {
            tv_audio_stop_effects(audio);
            if (!no_music && !tv_audio_start_music(audio, path, level_name)) goto done;
        }
        frontend_music = 0;
    }
    if (check_frontend == 2) {
        tv_frontend_free(&front);
        tv_frontend_init(&front, &objects);
        if (!tv_frontend_load(&front, startup_path, path, "MCORE.LVL", renderer)) goto done;
        tv_frontend_complete(&front, (TvDebrief){0});
    }
    if (check_level) {
        if (!tunnel_scene_draw_mouths(&tunnel, other_tunnels, tunnel_count, renderer, terrain, &camera)) goto done;
        SDL_RenderPresent(renderer);
        printf("Level loaded and rendered: %s (%zu objects, %zu tunnels)\n",
               level_name, objects.object_count, tunnel.portals.count);
        ok = 1; goto done;
    }
    loading_level = 0;
    if (check_portals) {
        if (!check_surface_portal(renderer, terrain, textures, sky, &tunnel, check_terrain_buffer)) goto done;
        ok = 1; goto done;
    }
    if (check_models) {
        if (!check_surface_models(renderer, terrain, models, &objects, check_terrain_buffer)) goto done;
        ok = 1; goto done;
    }
    if (check_terrain_buffer) {
        if (!check_gpu_terrain(renderer, terrain, textures, sky, &camera, output)) goto done;
        ok = 1; goto done;
    }
    if (output && !check_cinematics && !check_frontend && !check_tunnel) {
        SDL_Surface *surface = SDL_CreateSurface(camera.width, camera.height, SDL_PIXELFORMAT_RGBA32);
        if (!surface) { fprintf(stderr, "Cannot allocate screenshot: %s\n", SDL_GetError()); goto done; }
        if (!tv_render_read_rgba(renderer, NULL, surface->pixels, surface->pitch)
            || !SDL_SaveBMP(surface, output)) {
            fprintf(stderr, "Cannot save screenshot: %s\n", SDL_GetError()); SDL_DestroySurface(surface); goto done;
        }
        SDL_DestroySurface(surface);
    }
    if (check_widescreen) {
        if (camera.width != 1920 || camera.height != 1080) {
            fprintf(stderr, "Full HD output size mismatch: %dx%d\n", camera.width, camera.height); goto done;
        }
        puts("Full HD widescreen frame rendered.");
        ok = 1;
        goto done;
    }
    if (check_fullscreen) {
        if (!SDL_SetWindowFullscreen(window, false) || !SDL_SyncWindow(window)
            || (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)
            || !SDL_SetWindowFullscreen(window, true) || !SDL_SyncWindow(window)) {
            fprintf(stderr, "Fullscreen round trip failed: %s\n", SDL_GetError()); goto done;
        }
        SDL_DisplayID display = SDL_GetDisplayForWindow(window);
        const SDL_DisplayMode *desktop = SDL_GetDesktopDisplayMode(display);
        int width, height;
        SDL_GetWindowSize(window, &width, &height);
        if (!display || !desktop
            || (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != SDL_WINDOW_FULLSCREEN
            || width != desktop->w || height != desktop->h || camera.width <= 0 || camera.height <= 0) {
            fprintf(stderr, "Desktop fullscreen verification failed: %s\n", SDL_GetError()); goto done;
        }
        printf("Desktop fullscreen %dx%d; drawable %dx%d\n", width, height, camera.width, camera.height);
        ok = 1;
        goto done;
    }
    if (check) {
        size_t p, changed = 0;
        before = malloc(WIDTH * HEIGHT * 4); after = malloc(WIDTH * HEIGHT * 4);
        if (!before || !after) { fprintf(stderr, "Cannot allocate test buffers\n"); goto done; }
        if (!tv_render_read_rgba(renderer, NULL, before, WIDTH * 4)) {
            fprintf(stderr, "Cannot read first frame: %s\n", SDL_GetError()); goto done;
        }
        if (before[0] == 0 && before[1] == 0 && before[2] == 0) {
            fprintf(stderr, "Sky palette rendered black at the top of the frame\n"); goto done;
        }
        {
            size_t sight_pixels = 0, sight_color_pixels = 0;
            if (sight.face_count != 4
                || !tv_draw_player_weapon(renderer, models, terrain, &camera, third_person,
                                       &weapon, &sight, sight_palette, 1, 0)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot render original flight sight: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p) {
                if (memcmp(before + p * 4, after + p * 4, 4)) {
                    ++sight_pixels;
                    if (!memcmp(after + p * 4, sight_palette + 52 * 3, 3)) ++sight_color_pixels;
                }
            }
            if (sight_pixels < 20 || sight_pixels > 2000 || sight_color_pixels < 20) {
                fprintf(stderr, "Original flight sight has unexpected pixel coverage: %zu\n", sight_pixels); goto done;
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        {
            TvPlayerWeapon test_weapon = {0};
            size_t shot_pixels = 0, green_pixels = 0;
            test_weapon.shots[0] = (TvPlayerShot){
                .x = camera.x + sin(camera.yaw) * cos(camera.pitch) + 0.1 * cos(camera.yaw),
                .y = camera.y + sin(camera.pitch) - 0.1 * cos(camera.pitch),
                .z = camera.z + cos(camera.yaw) * cos(camera.pitch) - 0.1 * sin(camera.yaw),
                .vx = sin(camera.yaw) * cos(camera.pitch), .vy = sin(camera.pitch),
                .vz = cos(camera.yaw) * cos(camera.pitch),
                .active = 1, .yaw = camera.yaw, .pitch = camera.pitch, .roll = camera.roll
            };
            TvFlightCamera shot_view = third_person ? tv_flight_chase_camera(&camera) : camera;
            shot_view.gpu = NULL;
            tv_effects_projectiles(effects, &test_weapon, NULL, 0, terrain);
            if (!tv_effects_draw(effects, renderer, &shot_view, 0)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot render player projectile: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p) {
                if (memcmp(before + p * 4, after + p * 4, 4)) {
                    ++shot_pixels;
                    if (after[p * 4 + 1] > after[p * 4] && after[p * 4 + 1] > after[p * 4 + 2])
                        ++green_pixels;
                }
            }
            if (shot_pixels < 4 || green_pixels < 4) {
                fprintf(stderr, "Green player projectile is not visible (%zu green pixels)\n", green_pixels); goto done;
            }
            tv_effects_clear(effects);
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        {
            TvFlightCamera test_view = {.y = 10};
            size_t pixels = 0;
            if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255)
                || !SDL_RenderClear(renderer)
                || !tv_model_scene_draw_projectile(models, renderer, terrain, &test_view,
                                                   TV_PROJECTILE_MISSILE, 0, 10, 0.6, 0, 0, 0)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot render missile model: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (after[p * 4] || after[p * 4 + 1] || after[p * 4 + 2]) ++pixels;
            if (pixels < 4) {
                fprintf(stderr, "Missile model is not visible (%zu pixels)\n", pixels); goto done;
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models,
                             &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        {
            TvFlightCamera test_view = {.y = 10};
            TvWeaponImpact impact = {.x = 0, .y = 10, .z = 2, .size = 0.4,
                                     .destroyed = 1, .type = TV_IMPACT_GROUND};
            size_t pixels = 0;
            if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)) {
                fprintf(stderr, "Cannot clear explosion test frame: %s\n", SDL_GetError()); goto done;
            }
            tv_effects_add(effects, &impact);
            tv_effects_step(effects, 0.45);
            if (!tv_effects_draw(effects, renderer, &test_view, 0)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot render explosion test frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (after[p * 4] || after[p * 4 + 1] || after[p * 4 + 2]) ++pixels;
            if (pixels < 100) {
                fprintf(stderr, "Explosion not visible: %zu pixels\n", pixels); goto done;
            }
            tv_effects_step(effects, 2);
            if (!SDL_RenderClear(renderer) || !tv_effects_draw(effects, renderer, &test_view, 0)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot check explosion expiry: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (after[p * 4] || after[p * 4 + 1] || after[p * 4 + 2]) {
                    fprintf(stderr, "Explosion did not expire\n"); goto done;
                }
            if (gpu_scene) {
                TvFlightCamera eye = camera;
                eye.y = tv_terrain_height(terrain, eye.x, eye.z) + 2.5;
                eye.pitch = 0;
                impact = (TvWeaponImpact){.x = eye.x + 2 * sin(eye.yaw), .y = eye.y,
                    .z = eye.z + 2 * cos(eye.yaw), .size = .5, .type = TV_IMPACT_AIR};
                tv_effects_add(effects, &impact);
                tv_effects_step(effects, .2);
                for (int particles = 0; particles < 2; ++particles) {
                    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)
                        || !draw_flight_view(renderer, terrain, textures, sky, models, &objects,
                            pickup_models, &pickup_object_list, &surface_pickups, &eye, fighters, tanks,
                            &shots, 0, &eye, NULL, 0, TV_SPACE_SURFACE, -1, NULL, NULL, NULL,
                            particles ? effects : NULL, gpu_terrain_enabled)
                        || !tv_render_read_rgba(renderer, NULL, particles ? after : before, WIDTH * 4)) goto done;
                }
                pixels = 0;
                for (p = 0; p < WIDTH * HEIGHT; ++p)
                    if (memcmp(before + p * 4, after + p * 4, 3)) ++pixels;
                if (pixels < 100) {
                    fprintf(stderr, "GPU explosion not visible in scene: %zu pixels\n", pixels); goto done;
                }
                tv_effects_clear(effects);
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        {
            size_t object_index, difference = 0;
            TvFlightCamera test_view = {0};
            TvObject *obj;
            const TvObjectDefinition *def;
            for (object_index = 0; object_index < objects.object_count; ++object_index)
                if (objects.objects[object_index].strength > 0
                    && objects.definitions[objects.objects[object_index].definition].logic == 9) break;
            if (object_index == objects.object_count) {
                fprintf(stderr, "No Arctic building available for wreck test\n"); goto done;
            }
            obj = &objects.objects[object_index];
            def = &objects.definitions[obj->definition];
            test_view.x = tv_world_offset_to_map(obj->x, def->offset_x);
            test_view.z = tv_world_offset_to_map(obj->z, def->offset_z) - 3;
            test_view.y = tv_terrain_height(terrain, tv_world_to_map(obj->x), tv_world_to_map(obj->z))
                        + def->offset_y / 1048576.0 + 0.3;
            if (!SDL_RenderClear(renderer)
                || !tv_model_scene_draw_flight_object(models, renderer, terrain, &objects,
                                                      object_index, &test_view, NULL)
                || !tv_render_read_rgba(renderer, NULL, before, WIDTH * 4)
                || !SDL_RenderClear(renderer)) {
                fprintf(stderr, "Cannot render intact building test: %s\n", SDL_GetError()); goto done;
            }
            obj->destroyed = 1;
            if (!tv_model_scene_draw_flight_object(models, renderer, terrain, &objects,
                                                   object_index, &test_view, NULL)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot render wreck test: %s\n", SDL_GetError()); goto done;
            }
            obj->destroyed = 0;
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++difference;
            if (difference < 100) {
                fprintf(stderr, "Building wreck did not change model: %zu pixels\n", difference); goto done;
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)
                || !tv_render_read_rgba(renderer, NULL, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot restore building test frame: %s\n", SDL_GetError()); goto done;
            }
        }
        {
            TvFlightCamera rolled = camera;
            size_t sky_changed = 0;
            rolled.roll = 0.6;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &rolled,
                             fighters, tanks, &shots, third_person)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read banked flight frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * 100; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++sky_changed;
            if (sky_changed < 1000 || (after[0] == 0 && after[1] == 0 && after[2] == 0)) {
                fprintf(stderr, "Banked sky was not rendered correctly\n"); goto done;
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        {
            TvFlightCamera inverted = camera;
            inverted.pitch = 3.141592653589793;
            inverted.y += 3;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &inverted,
                             fighters, tanks, &shots, third_person)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read inverted flight frame: %s\n", SDL_GetError()); goto done;
            }
            if (after[(WIDTH * (HEIGHT - 1) + WIDTH - 1) * 4] == 0
                && after[(WIDTH * (HEIGHT - 1) + WIDTH - 1) * 4 + 1] == 0
                && after[(WIDTH * (HEIGHT - 1) + WIDTH - 1) * 4 + 2] == 0) {
                fprintf(stderr, "Inverted flight frame has an unrendered sky corner\n"); goto done;
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        if (show_hud) {
            size_t hud_pixels = 0, shield_pixels = 0;
            TvPlayerHealth empty = {0};
            TvHudState empty_state = hud_state;
            empty_state.health = &empty;
            if (!tv_hud_draw(hud, renderer, &hud_state)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read HUD test frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++hud_pixels;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)
                || !tv_hud_draw(hud, renderer, &empty_state)
                || !tv_render_read_rgba(renderer, NULL, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot read empty-shield test frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++shield_pixels;
            printf("HUD changed %zu pixels; shield gauge changed %zu pixels\n", hud_pixels, shield_pixels);
            if (hud_pixels < 1000 || shield_pixels < 100) {
                fprintf(stderr, "HUD or shield gauge was not visibly rendered\n"); goto done;
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)
                || !tv_render_read_rgba(renderer, NULL, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot restore HUD test frame: %s\n", SDL_GetError()); goto done;
            }
        }
        if (third_person) {
            size_t ship_pixels = 0;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, 2)) goto done;
            if (!tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read ship comparison frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++ship_pixels;
            printf("Player model changed %zu pixels\n", ship_pixels);
            if (ship_pixels < 20) {
                fprintf(stderr, "Player model was not visibly rendered\n"); goto done;
            }
        }
        if (fighters) {
            size_t step;
            TvFighter before_fighter = fighters[check_fighter];
            for (step = 0; step < 60; ++step)
                if (!tv_game_step_fighters(fighters, tanks, &objects, terrain, &camera, speed, &shots, &health, audio, 1.0 / 60.0, NULL, NULL, 0)) goto done;
            if (fighters[check_fighter].x == before_fighter.x
                && fighters[check_fighter].z == before_fighter.z) {
                fprintf(stderr, "Fighter simulation did not move the test aircraft\n"); goto done;
            }
        } else if (tank_ai) {
            size_t step, active = 0;
            double previous_yaw = tanks[check_tank].pose.yaw;
            for (step = 0; step < 90; ++step)
                if (!tv_game_step_fighters(NULL, tanks, &objects, terrain, &camera, 0, &shots, &health, audio, 1.0 / 60.0, NULL, NULL, 0)) goto done;
            for (step = 0; step < shots.count; ++step) active += shots.shots[step].active != 0;
            if (!active || tanks[check_tank].pose.yaw == previous_yaw) {
                fprintf(stderr, "Tank did not aim and fire in rendering test\n"); goto done;
            }
        } else tv_flight_advance(&camera, terrain, 1.0, 0.3, 0.0, TV_FLIGHT_START_SPEED);
        if (!draw_flight_view(renderer, terrain, textures, sky, models, &objects, pickup_models,
                              &pickup_object_list, &surface_pickups, &camera, fighters, tanks, &shots,
                              third_person, NULL, NULL, third_person == 1, TV_SPACE_SURFACE, -1,
                              NULL, NULL, NULL, effects, gpu_terrain_enabled)) goto done;
        if (!gpu_scene) {
            TvFlightCamera eye = third_person ? tv_flight_chase_camera(&camera) : camera;
            if (!tv_effects_draw(effects, renderer, &eye, 1)) goto done;
        }
        if (!tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
            fprintf(stderr, "Cannot read second frame: %s\n", SDL_GetError()); goto done;
        }
        for (p = 0; p < WIDTH * HEIGHT; ++p)
            if (memcmp(before + p * 4, after + p * 4, 4)) ++changed;
        printf("%s changed %zu pixels\n", fighters ? "Fighter movement" : tank_ai ? "Tank aiming" : "Flight movement", changed);
        if (changed < ((fighters || tank_ai) ? 20u : 10000u)) {
            fprintf(stderr, "Movement did not update the scene\n"); goto done;
        }
        if (fighters || tank_ai) {
            TvEnemyShots no_shots = {0};
            size_t active = 0, shot_pixels = 0;
            for (p = 0; p < shots.count; ++p) active += shots.shots[p].active != 0;
            if (!active) { fprintf(stderr, "Enemy did not fire an active projectile\n"); goto done; }
            if (!draw_flight_view(renderer, terrain, textures, sky, models, &objects, pickup_models,
                                  &pickup_object_list, &surface_pickups, &camera, fighters, tanks, &no_shots,
                                  third_person, NULL, NULL, third_person == 1, TV_SPACE_SURFACE, -1,
                                  NULL, NULL, NULL, effects, gpu_terrain_enabled)) goto done;
            if (!gpu_scene) {
                TvFlightCamera eye = third_person ? tv_flight_chase_camera(&camera) : camera;
                if (!tv_effects_draw(effects, renderer, &eye, 1)) goto done;
            }
            if (!tv_render_read_rgba(renderer, NULL, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot read projectile comparison frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++shot_pixels;
            printf("Enemy projectiles changed %zu pixels\n", shot_pixels);
            if (shot_pixels < 4) {
                fprintf(stderr, "Enemy projectiles were not visibly rendered\n"); goto done;
            }
        }
        ok = 1; goto done;
    }
    if (output && !check_cinematics && !check_frontend && !check_tunnel) { ok = 1; goto done; }
    if (check_tunnel) {
        camera.x = tv_world_to_map(tunnel.portals.portals[0].entrance[0]);
        camera.z = tv_world_to_map(tunnel.portals.portals[0].entrance[2]);
        camera.y = tv_terrain_height(terrain, camera.x, camera.z) + 0.6;
        camera.yaw = camera.roll = 0;
        camera.pitch = -1.5707963267948966;
        if (!SDL_strcasecmp(level_name, "desert.lvl")) {
            camera.y -= .35;
            camera.z += .8;
            camera.yaw = 3.141592653589793;
            camera.pitch = atan2(-.30, .8);
        }
        speed = 0.5;
    }
    if ((!check_tunnel && !check_afterburner && !check_performance) || check_cinematics)
        tv_cinematic_arrive(&cinema, &camera, terrain);
    if (check_boss) {
        while (route.waypoint < mission.waypoint_count && mission.waypoints[route.waypoint].type != 5)
            ++route.waypoint;
        if (route.waypoint >= mission.waypoint_count || mission.waypoints[route.waypoint].target_count) {
            fprintf(stderr, "Boss integration fixture has an unexpected route\n"); goto done;
        }
        TvWaypoint *boss = &mission.waypoints[route.waypoint];
        for (size_t n = 0; n < objects.object_count; ++n)
            if ((int32_t)n != boss->boss_id && objects.objects[n].strength > 0) {
                boss_check_part = (int32_t)n;
                break;
            }
        if (boss_check_part < 0 || !(boss->target_ids = malloc(sizeof(*boss->target_ids)))) {
            fprintf(stderr, "Cannot create boss integration fixture\n"); goto done;
        }
        boss->target_count = 1;
        boss->target_ids[0] = boss_check_part;
        cinema.phase = TV_CINEMATIC_FLIGHT;
        health.invulnerable = 1;
    }
run_loop:
#ifdef TV_FLIGHT_CHECK
    if (record_path && !recording) {
        recording = tv_test_recording_open(record_path, renderer, audio, !pilot_enabled);
        if (!recording) goto done;
    }
#endif
    chase = (TvChaseCamera){0};
    last = fps_start = SDL_GetPerformanceCounter();
    while (running) {
        front.render_mode = fsr1_factor;
        SDL_Event event;
        const bool *keys;
        Uint64 now = SDL_GetPerformanceCounter();
        double dt = (double)(now - last) / SDL_GetPerformanceFrequency();
        double fps_elapsed = (double)(now - fps_start) / SDL_GetPerformanceFrequency();
        last = now;
        if (fps_elapsed >= 1.0) {
            fps = (unsigned)(fps_frames / fps_elapsed + 0.5);
            fps_start = now;
            fps_frames = 0;
        }
        if (check_tunnel || check_afterburner || check_performance || check_cinematics || check_startup || check_frontend || check_boss || pilot_enabled)
            dt = 1.0 / 60.0;
#ifdef TV_FLIGHT_CHECK
        if (recording) dt = 1.0 / 60.0;
#endif
        if (check_boss && ++boss_check_frames > 120) {
            fprintf(stderr, "Boss integration check timed out at stage %d\n", boss_check_stage); goto done;
        }
        if (dt > 0.1) dt = 0.1;
        int entering_text = frontend_enabled && front.screen == TV_FRONT_PILOT && front.selection < 2;
        if (entering_text != SDL_TextInputActive(window)
            && !(entering_text ? SDL_StartTextInput(window) : SDL_StopTextInput(window))) {
            fprintf(stderr, "Cannot change pilot text input: %s\n", SDL_GetError()); goto done;
        }
        if (frontend_enabled && front.screen == TV_FRONT_FLIGHT
            && cinema.phase == TV_CINEMATIC_FLIGHT && health.shields <= 0) {
            tv_frontend_game_over(&front);
            flight_controls = (TvFlightControls){0};
            tv_weapon_clear_projectiles(&weapon);
            shots.count = 0;
            accumulator = 0;
            afterburner.active = 0;
            if (audio) tv_audio_stop_effects(audio);
        }
        if (frontend_enabled && front.screen == TV_FRONT_FLIGHT && cinema.phase == TV_CINEMATIC_COMPLETE) {
            TvDebrief stats = {.tunnels = tunnels_found};
            debrief_objects(&stats, &objects);
            debrief_objects(&stats, &tunnel_objects);
            for (size_t n = 0; n < tunnel_count; ++n) debrief_objects(&stats, &other_tunnels[n].objects);
            tv_frontend_complete(&front, stats);
#ifdef TV_FLIGHT_CHECK
            if (pilot_enabled) {
                printf("Test pilot completed level: %s\n", level_name);
                if (!tv_campaign_has_next(&campaign)) pilot_finishing = 1;
            }
#endif
        }
#ifdef TV_FLIGHT_CHECK
        if (pilot_enabled) {
            if (front.screen == TV_FRONT_GAME_OVER && front.time > 2) {
                fprintf(stderr, "Test pilot lost all shields in %s at waypoint %zu\n", level_name, route.waypoint);
                goto done;
            }
            if (pilot_finishing && front.screen == TV_FRONT_MAIN && front.time > 2) {
                pilot_complete = 1;
                puts(pilot_level ? "Test pilot completed the remaining campaign." : "Test pilot completed the campaign.");
                running = 0;
                break;
            }
            SDL_Keycode key = tv_test_pilot_frontend_key(&front, campaign.episode, pilot_finishing);
            if (key != SDLK_UNKNOWN) {
                if (front.screen == TV_FRONT_PILOT && front.selection < 2) {
                    const char *field = front.selection ? front.draft.callsign : front.draft.name;
                    if (!field[0] && !frontend_check_text(front.selection ? "Velocitor" : "TestPilot")) goto done;
                }
                if (!frontend_check_key(key)) goto done;
            }
        }
#endif
        if (check_startup) {
            if (!frontend_enabled || ++frontend_frames > 600) {
                fprintf(stderr, "Normal startup did not reach the main menu (frontend %d, screen %d)\n",
                        frontend_enabled, front.screen);
                goto done;
            }
            if ((front.screen == TV_FRONT_PUBLISHER || front.screen == TV_FRONT_LOGO
                 || front.screen == TV_FRONT_TITLE) && front.time > .1) {
                if (!frontend_check_key(SDLK_SPACE)) goto done;
            } else if (front.screen == TV_FRONT_MAIN) {
                if (front.has_game) { fprintf(stderr, "Normal startup created an active game\n"); goto done; }
                printf("Normal startup reached the main menu; test mode %s.\n", test_mode ? "enabled" : "disabled");
                running = 0;
                break;
            }
        }
        if (check_frontend == 2) {
            if (++frontend_frames > 600) {
                fprintf(stderr, "Ending flow timed out at stage %d, screen %d\n", frontend_stage, front.screen);
                goto done;
            }
            if (frontend_stage == 1 && front.screen == TV_FRONT_CLOSING && front.time > .2) {
                if (!frontend_check_key(SDLK_SPACE)) goto done;
                frontend_stage = 2;
            } else if (frontend_stage == 3 && front.screen == TV_FRONT_MAIN) {
                if (front.has_game) { fprintf(stderr, "Completed game remained resumable\n"); goto done; }
                puts("Final departure movie, closing story, Mission Complete, end movie and main menu completed.");
                running = 0;
                break;
            }
        }
        if (check_frontend == 1) {
            SDL_Keycode key = SDLK_UNKNOWN;
            if (++frontend_frames > 4800) {
                fprintf(stderr, "Menu flow timed out at stage %d, screen %d\n", frontend_stage, front.screen);
                goto done;
            }
            if (front.screen == TV_FRONT_EPISODES || front.screen == TV_FRONT_DIFFICULTY
                || front.screen == TV_FRONT_PILOT) {
                if (frontend_stage == 45 && (front.screen == TV_FRONT_EPISODES || front.screen == TV_FRONT_DIFFICULTY)) {
                    if (!frontend_check_key(SDLK_DOWN)) goto done;
                }
                if (frontend_stage == 45 && front.screen == TV_FRONT_PILOT && front.selection < 2) {
                    for (int n = 0; n < 9; ++n) if (!frontend_check_key(SDLK_BACKSPACE)) goto done;
                    if (!frontend_check_text(front.selection ? "Velocity" : "TestPilot")) goto done;
                }
                if (output && (front.screen != TV_FRONT_PILOT || front.selection == 2)
                    && !frontend_check_capture(renderer, output, front.screen == TV_FRONT_EPISODES ? ".episodes.bmp" :
                        front.screen == TV_FRONT_DIFFICULTY ? ".difficulty.bmp" : ".pilot.bmp")) goto done;
                key = SDLK_RETURN;
            } else if (frontend_stage == 0 && (front.screen == TV_FRONT_PUBLISHER
                         || front.screen == TV_FRONT_LOGO) && front.time > .1) {
                key = SDLK_SPACE;
                ++frontend_stage;
            } else if (frontend_stage == 1 && front.screen == TV_FRONT_TITLE && front.time > .1) {
                key = SDLK_SPACE; frontend_stage = 3;
            } else if (frontend_stage == 3 && front.screen == TV_FRONT_MAIN && front.time > .1) {
                if (output && !frontend_check_capture(renderer, output, "")) goto done;
                if (!frontend_check_key(SDLK_DOWN)) goto done;
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 4 && front.screen == TV_FRONT_OPTIONS) {
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 5 && front.screen == TV_FRONT_OPTIONS) {
                if (front.sound_volume != 0) { fprintf(stderr, "Sound option was not applied\n"); goto done; }
                if (!frontend_check_key(SDLK_DOWN)) goto done;
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 6 && front.screen == TV_FRONT_OPTIONS) {
                if (front.music_volume != 0) { fprintf(stderr, "Music option was not applied\n"); goto done; }
                frontend_texture_mode = front.render_mode;
                if (!frontend_check_key(SDLK_DOWN) || !frontend_check_key(SDLK_DOWN)) goto done;
                key = SDLK_RETURN; frontend_stage = 60;
            } else if (frontend_stage == 60 && front.screen == TV_FRONT_OPTIONS) {
                /* The render option cycles off -> performance -> quality -> off. */
                if (front.render_mode == frontend_texture_mode) {
                    key = SDLK_ESCAPE; frontend_stage = 61;
                } else key = SDLK_RETURN;
            } else if (frontend_stage == 61 && (front.screen == TV_FRONT_OPTIONS
                                                || front.screen == TV_FRONT_MAIN)) {
                /* The stage 60 escape may already have closed the options; a
                   second escape at the main menu would open the quit screen
                   instead. */
                if (front.screen == TV_FRONT_OPTIONS) key = SDLK_ESCAPE;
                frontend_stage = 7;
            } else if (frontend_stage == 7 && front.screen == TV_FRONT_MAIN) {
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 8 && front.screen == TV_FRONT_PLAY) {
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 9 && front.screen == TV_FRONT_STORY && front.time > .1) {
                key = SDLK_SPACE; ++frontend_stage;
            } else if (frontend_stage == 10 && front.screen == TV_FRONT_BRIEFING && front.time > 1) {
                if (output && !frontend_check_capture(renderer, output, ".briefing.bmp")) goto done;
                key = SDLK_SPACE; ++frontend_stage;
            } else if (frontend_stage == 11 && front.screen == TV_FRONT_TACTICAL && front.time > 1) {
                if (output) {
                    char suffix[64];
                    snprintf(suffix, sizeof(suffix), ".tactical-%zu.bmp", front.report_definition);
                    if (!frontend_check_capture(renderer, output, ".tactical.bmp")
                        || !frontend_check_capture(renderer, output, suffix)) goto done;
                }
                key = SDLK_SPACE;
            } else if (frontend_stage == 11 && front.screen == TV_FRONT_FLIGHT
                       && cinema.phase == TV_CINEMATIC_FLIGHT) {
                frontend_paused = camera;
                key = SDLK_F1; frontend_stage = 62;
            } else if (frontend_stage == 62 && front.screen == TV_FRONT_CONTROLS && front.time > .2) {
                if (memcmp(&camera, &frontend_paused, sizeof(camera))) {
                    fprintf(stderr, "Flight advanced while controls were open\n"); goto done;
                }
                key = SDLK_F1; frontend_stage = 63;
            } else if (frontend_stage == 63 && front.screen == TV_FRONT_FLIGHT) {
                if (!smooth_terrain || !terrain->smooth_enabled) {
                    fprintf(stderr, "Rounded terrain is not enabled by default\n"); goto done;
                }
                key = SDLK_F7; frontend_stage = 66;
            } else if (frontend_stage == 66 && front.screen == TV_FRONT_FLIGHT) {
                if (smooth_terrain || terrain->smooth_enabled || status_notice_time <= 0) {
                    fprintf(stderr, "Terrain shortcut did not disable rounding or display notice\n"); goto done;
                }
                key = SDLK_F7; frontend_stage = 67;
            } else if (frontend_stage == 67 && front.screen == TV_FRONT_FLIGHT) {
                if (!smooth_terrain || !terrain->smooth_enabled) {
                    fprintf(stderr, "Terrain shortcut did not restore rounding\n"); goto done;
                }
                /* The texture-factor shortcut retired with the xBRZ path. */
                frontend_paused = camera;
                key = SDLK_ESCAPE; frontend_stage = 12;
            } else if (frontend_stage == 12 && front.screen == TV_FRONT_RETURN && front.time > .2) {
                if (memcmp(&camera, &frontend_paused, sizeof(camera))) {
                    fprintf(stderr, "Flight advanced while paused\n"); goto done;
                }
                key = SDLK_N; ++frontend_stage;
            } else if (frontend_stage == 13 && front.screen == TV_FRONT_FLIGHT) {
                key = SDLK_ESCAPE; ++frontend_stage;
            } else if (frontend_stage == 14 && front.screen == TV_FRONT_RETURN) {
                key = SDLK_Y; ++frontend_stage;
            } else if (frontend_stage == 15 && front.screen == TV_FRONT_MAIN) {
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 16 && front.screen == TV_FRONT_PLAY) {
                if (!front.has_game || front.selection != 1) {
                    fprintf(stderr, "Resume Game was not preserved/preselected\n"); goto done;
                }
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 17 && front.screen == TV_FRONT_FLIGHT) {
                key = SDLK_F7; frontend_stage = 68;
            } else if (frontend_stage == 68 && front.screen == TV_FRONT_FLIGHT) {
                const TvWaypoint *goal = &mission.waypoints[mission.waypoint_count - 1];
                size_t n;
                if (smooth_terrain || terrain->smooth_enabled) {
                    fprintf(stderr, "Terrain shortcut did not disable rounding before level change\n"); goto done;
                }
                for (n = 0; n < objects.object_count; ++n) {
                    TvObject *obj = &objects.objects[n];
                    TvImpactType type = tv_weapon_impact_type(objects.definitions[obj->definition].logic);
                    unsigned *count = type == TV_IMPACT_GROUND ? &frontend_expected.ground :
                        type == TV_IMPACT_BILLOW ? &frontend_expected.organic : &frontend_expected.air;
                    if (*count || obj->initial_strength <= 0) continue;
                    obj->strength = 0;
                    obj->destroyed = 1;
                    if (fighters) fighters[n].enabled = 0;
                    if (tanks) tanks[n].pose.enabled = 0;
                    ++*count;
                }
                route.waypoint = mission.waypoint_count - 1;
                camera.x = tv_world_to_map(goal->x);
                camera.z = tv_world_to_map(goal->z);
                camera.y = tv_terrain_height(terrain, camera.x, camera.z) + .5;
                frontend_stage = 18;
            } else if (frontend_stage == 18 && front.screen == TV_FRONT_DEBRIEF && front.time > .1) {
                if (output && !frontend_check_capture(renderer, output, ".debrief.bmp")) goto done;
                if (!route.finished || cinema.phase != TV_CINEMATIC_COMPLETE || front.has_game
                    || !frontend_expected.air || !frontend_expected.ground
                    || front.debrief.air != frontend_expected.air
                    || front.debrief.ground != frontend_expected.ground
                    || front.debrief.organic != frontend_expected.organic) {
                    fprintf(stderr, "Departure did not reach a completed debriefing\n"); goto done;
                }
                if (!front.has_next) { fprintf(stderr, "Campaign did not offer the next level\n"); goto done; }
                weapon.ion_ammo = 5;
                weapon.shots[0].active = 1;
                weapon.impact_count = 1;
                afterburner.fuel = 7;
                health.shields = 7;
                key = SDLK_SPACE; ++frontend_stage;
            } else if (frontend_stage == 19 && front.screen == TV_FRONT_FLIGHT
                       && cinema.phase == TV_CINEMATIC_FLIGHT) {
                const TvWaypoint *goal = &mission.waypoints[mission.waypoint_count - 1];
                if (SDL_strcasecmp(level_name, "ARTIC3.LVL") || campaign.level != 1
                    || route.finished || weapon.ion_ammo != 5 || afterburner.fuel != 7
                    || afterburner.unlimited != test_mode
                    || health.shields != 65535 || front.sound_volume || front.music_volume
                    || smooth_terrain || terrain->smooth_enabled
                    || weapon.shots[0].active || weapon.impact_count || afterburner.active || afterburner.burn_clock
                    || SDL_strcasecmp(tunnel.portals.portals[0].level, "ARTIC-T4.LVL")) {
                    fprintf(stderr, "Next level did not load fresh resources and preserve inventory/settings\n"); goto done;
                }
                if (output && !frontend_check_capture(renderer, output, ".next-level.bmp")) goto done;
                route.waypoint = mission.waypoint_count - 1;
                camera.x = tv_world_to_map(goal->x);
                camera.z = tv_world_to_map(goal->z);
                camera.y = tv_terrain_height(terrain, camera.x, camera.z) + .5;
                key = SDLK_F7;
                ++frontend_stage;
            } else if (frontend_stage == 20 && front.screen == TV_FRONT_DEBRIEF) {
                key = SDLK_SPACE; ++frontend_stage;
            } else if (frontend_stage == 21 && front.screen == TV_FRONT_FLIGHT
                       && cinema.phase == TV_CINEMATIC_FLIGHT) {
                if (SDL_strcasecmp(level_name, "ARTIC6.LVL") || campaign.level != 2
                    || world_space != TV_SPACE_SURFACE || !smooth_terrain || !terrain->smooth_enabled) {
                    fprintf(stderr, "Cave mission did not start in surface mode\n"); goto done;
                }
                world_space = TV_SPACE_CAVE;
                key = SDLK_ESCAPE; ++frontend_stage;
            } else if (frontend_stage == 22 && front.screen == TV_FRONT_RETURN) {
                key = SDLK_Y; ++frontend_stage;
            } else if (frontend_stage == 23 && front.screen == TV_FRONT_MAIN) {
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 24 && front.screen == TV_FRONT_PLAY) {
                key = SDLK_UP; ++frontend_stage;
            } else if (frontend_stage == 25 && front.screen == TV_FRONT_PLAY) {
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 26 && front.screen == TV_FRONT_RESTART) {
                key = SDLK_Y; ++frontend_stage;
            } else if (frontend_stage == 27 && front.screen == TV_FRONT_STORY && front.time > .1) {
                if (route.finished || route.waypoint != 1 || afterburner.fuel != 100
                    || afterburner.unlimited != test_mode
                    || health.shields != 65535 || tunnel.active || weapon.ion_ammo
                    || world_space != TV_SPACE_SURFACE
                    || cinema.phase != TV_CINEMATIC_ARRIVAL || tunnel.phase[0] < 0 || tunnel.phase[0] >= 1
                    || campaign.level || campaign.episode || SDL_strcasecmp(level_name, "ARTIC.LVL")
                    || objects.objects[0].destroyed
                    || objects.objects[0].strength != objects.objects[0].initial_strength) {
                    fprintf(stderr, "New Game did not reset the Arctic session\n"); goto done;
                }
                key = SDLK_ESCAPE; ++frontend_stage;
            } else if (frontend_stage == 28 && front.screen == TV_FRONT_BRIEFING) {
                key = SDLK_ESCAPE; frontend_stage = 37;
            } else if (frontend_stage == 37 && front.screen == TV_FRONT_FLIGHT
                       && cinema.phase == TV_CINEMATIC_FLIGHT) {
                key = SDLK_ESCAPE; frontend_stage = 38;
            } else if (frontend_stage == 38 && front.screen == TV_FRONT_RETURN) {
                key = SDLK_Y; frontend_stage = 39;
            } else if (frontend_stage == 39 && front.screen == TV_FRONT_MAIN) {
                key = SDLK_RETURN; frontend_stage = 29;
            } else if (frontend_stage == 29 && front.screen == TV_FRONT_PLAY) {
                key = SDLK_DOWN; ++frontend_stage;
            } else if (frontend_stage == 30 && front.screen == TV_FRONT_PLAY) {
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 31 && front.screen == TV_FRONT_LEVELS) {
                key = SDLK_RIGHT; ++frontend_stage;
            } else if (frontend_stage == 32 && front.screen == TV_FRONT_LEVELS) {
                key = SDLK_DOWN; ++frontend_stage;
            } else if (frontend_stage == 33 && front.screen == TV_FRONT_LEVELS) {
                key = SDLK_RIGHT; ++frontend_stage;
            } else if (frontend_stage == 34 && front.screen == TV_FRONT_LEVELS) {
                if (output && !frontend_check_capture(renderer, output, ".level-selection.bmp")) goto done;
                key = SDLK_DOWN; ++frontend_stage;
            } else if (frontend_stage == 35 && front.screen == TV_FRONT_LEVELS) {
                health.shields = 7;
                weapon.ion_ammo = 5;
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 36
                       && (front.screen == TV_FRONT_STORY || front.screen == TV_FRONT_BRIEFING) && front.time > .1) {
                if (campaign.episode != 1 || campaign.level != 1
                    || SDL_strcasecmp(level_name, campaign.episodes[1].entries[1].level_name)
                    || health.shields != 65535 || weapon.ion_ammo || !afterburner.unlimited
                    || world_space != TV_SPACE_SURFACE || tunnel.active) {
                    fprintf(stderr, "Test level selection did not load/reset the selected level\n"); goto done;
                }
                front.screen = TV_FRONT_FLIGHT;
                front.has_game = 1;
                cinema.phase = TV_CINEMATIC_FLIGHT;
                camera = (TvFlightCamera){.x = 128.5, .z = 128.5, .pitch = -1.5707963267948966};
                camera.width = output_width; camera.height = output_height;
                camera.y = tv_terrain_height(terrain, camera.x, camera.z) + TV_PLAYER_COLLISION_RADIUS + .001;
                flight_controls = (TvFlightControls){0};
                health = (TvPlayerHealth){.shields = 1};
                weapon.ion_ammo = 5;
                weapon.bomb_pending = 1;
                TvPickup restore = {.x = camera.x, .y = camera.y, .z = camera.z,
                    .radius = .1, .type = 6, .active = 1};
                if (!photex_pickups_insert(&surface_pickups, &restore)) goto done;
                frontend_stage = 40;
            } else if (frontend_stage == 40 && front.screen == TV_FRONT_GAME_OVER && front.time > .1) {
                if (health.shields != 0 || front.has_game || afterburner.active || shots.count
                    || weapon.bomb_pending || !surface_pickups.items[surface_pickups.count - 1].active) {
                    fprintf(stderr, "Fatal ground collision did not stop the game\n"); goto done;
                }
                if (output && !frontend_check_capture(renderer, output, ".game-over.bmp")) goto done;
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 41
                       && (front.screen == TV_FRONT_STORY || front.screen == TV_FRONT_BRIEFING)) {
                if (campaign.episode != 1 || campaign.level != 1
                    || SDL_strcasecmp(level_name, campaign.episodes[1].entries[1].level_name)
                    || health.shields != 65535 || !health.invulnerable || weapon.ion_ammo
                    || !afterburner.unlimited || world_space != TV_SPACE_SURFACE || tunnel.active
                    || front.sound_volume != 0 || front.music_volume != 0) {
                    fprintf(stderr, "Retry did not reset the current level while preserving options\n"); goto done;
                }
                front.screen = TV_FRONT_FLIGHT;
                front.has_game = 1;
                cinema.phase = TV_CINEMATIC_FLIGHT;
                health.shields = 0;
                ++frontend_stage;
            } else if (frontend_stage == 42 && front.screen == TV_FRONT_GAME_OVER) {
                if (!frontend_check_key(SDLK_DOWN)) goto done;
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 43 && front.screen == TV_FRONT_MAIN) {
                if (front.has_game) { fprintf(stderr, "A lost game remained resumable\n"); goto done; }
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 44 && front.screen == TV_FRONT_PLAY) {
                key = SDLK_RETURN; ++frontend_stage;
            } else if (frontend_stage == 45
                       && (front.screen == TV_FRONT_STORY || front.screen == TV_FRONT_BRIEFING) && front.time > .1) {
                if (campaign.episode != 1 || campaign.level != 0 || profile.difficulty != TV_DIFFICULTY_HARD
                    || health.difficulty != TV_DIFFICULTY_HARD || strcmp(profile.name, "TestPilot")
                    || strcmp(profile.callsign, "Velocity")
                    || SDL_strcasecmp(level_name, campaign.episodes[1].entries[0].level_name)) {
                    fprintf(stderr, "New-game setup did not start the chosen episode and profile\n"); goto done;
                }
                TvObjects original = {0};
                if (!tv_objects_load(path, level_name, &original)) goto done;
                int valid = original.object_count == objects.object_count;
                for (size_t n = 0; valid && n < original.object_count; ++n) {
                    int64_t strength = original.objects[n].strength;
                    if (strength > 0) strength = strength * 3 / 2;
                    valid = objects.objects[n].initial_strength == (strength > INT32_MAX ? INT32_MAX : strength);
                }
                tv_objects_free(&original);
                if (!valid) { fprintf(stderr, "Hard difficulty did not scale fresh enemy strengths\n"); goto done; }
                puts("Menus, campaign transfer, crash, retry and episode/difficulty/pilot setup completed.");
                running = 0;
                break;
            }
            if (key != SDLK_UNKNOWN && !frontend_check_key(key)) {
                fprintf(stderr, "Cannot queue menu check input: %s\n", SDL_GetError()); goto done;
            }
        }
        while (SDL_PollEvent(&event)) {
            if (frontend_enabled && front.screen != TV_FRONT_FLIGHT) {
                int ww, wh;
                int was_fullscreen = front.fullscreen;
                int was_render = front.render_mode;
                int was_texture = front.texture_mode;
                int was_ui = front.ui_mode;
                int was_hud = front.hud_mode;
                TvFrontendAction action;
                SDL_GetWindowSize(window, &ww, &wh);
                action = tv_frontend_event(&front, &event, ww, wh);
                if (action == TV_FRONT_EXIT) running = 0;
                if (action == TV_FRONT_NEW_GAME) frontend_new_game = 1;
                if (action == TV_FRONT_NEXT_LEVEL) frontend_new_game = 2;
                if (action == TV_FRONT_SELECT_LEVEL && test_mode) frontend_new_game = 3;
                if (action == TV_FRONT_RETRY_LEVEL) frontend_new_game = 4;
                if (action == TV_FRONT_RESUME) {
                    cinematic_skip_key = front.held_key;
                    flight_controls = (TvFlightControls){0};
                    accumulator = 0;
                }
                if (action == TV_FRONT_SETTINGS) {
                    if (front.render_mode != was_render || front.ui_mode != was_ui
                        || front.hud_mode != was_hud || front.texture_mode != was_texture) {
                        if (!tv_render_mode_save(front.render_mode, front.ui_mode, front.hud_mode,
                                                 front.texture_mode)) {
                            front.render_mode = was_render;
                            front.texture_mode = was_texture;
                            front.ui_mode = was_ui;
                            front.hud_mode = was_hud;
                            if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Render setting unavailable",
                                "Could not change the default render mode. The previous setting is still active.\n"
                                "See the application log for details.", window)) goto done;
                        }
                        fsr1_factor = front.render_mode;
                    }
                    if (front.texture_mode != was_texture && textures) {
                        /* The texture option applies immediately: the atlas
                           rebuilds and the GPU terrain re-uploads with the
                           new cell size. */
                        SDL_Texture *rebuilt = terrain_atlas(renderer, terrain, fog_enabled,
                                                             level_name, front.texture_mode);
                        if (rebuilt) {
                            tv_texture_destroy(textures);
                            textures = rebuilt;
                            if (gpu_scene && gpu_terrain_enabled && !upload_gpu_terrain(gpu_scene, terrain, textures))
                                goto done;
                        } else {
                            front.texture_mode = was_texture;
                            if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Textures unavailable",
                                "Could not switch the level textures. The previous setting is still active.\n"
                                "See the application log for details.", window)) goto done;
                        }
                    }
                    if (audio && !tv_audio_set_volume(audio, front.sound_volume, front.music_volume)) goto done;
                    if (front.fullscreen != was_fullscreen
                        && !SDL_SetWindowFullscreen(window, front.fullscreen != 0)) {
                        fprintf(stderr, "Cannot change display mode: %s\n", SDL_GetError()); goto done;
                    }
                }
                continue;
            }
            if (event.type == SDL_EVENT_KEY_UP && event.key.key == cinematic_skip_key) {
                cinematic_skip_key = SDLK_UNKNOWN;
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == cinematic_skip_key) continue;
            if (frontend_enabled && cinema.phase == TV_CINEMATIC_FLIGHT
                && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F1) {
                tv_frontend_controls(&front);
                front.held_key = SDLK_F1;
                flight_controls = (TvFlightControls){0};
                accumulator = 0;
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
                && (event.key.key == SDLK_F5 || event.key.key == SDLK_F6)) {
                static char notice[32];
                /* FSR1 renders below the output resolution: F5 selects the
                   performance mode (quarter resolution), F6 the quality
                   mode (half). The next frame picks the new size up and no
                   texture re-enhancement is needed. */
                fsr1_factor = event.key.key == SDLK_F5 ? 4 : 2;
                status_notice = fsr1_factor == 4 ? "RENDER: PERFORMANCE"
                    : (snprintf(notice, sizeof(notice), "RENDER: QUALITY"), notice);
                status_notice_time = 2.5;
                continue;
            }
            /* F7, F8 and F9 are three independent diagnostic switches: the
               terrain heights, the slope UV correction and the GPU terrain
               buffer. The buffer holds heights and texture coordinates, so
               it is rebuilt whenever one of those two changes. */
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F7) {
                smooth_terrain = !smooth_terrain;
                terrain->smooth_enabled = smooth_terrain;
                status_notice = smooth_terrain ? "TERRAIN: ROUNDED" : "TERRAIN: ORIGINAL";
                status_notice_time = 2.5;
                if (gpu_scene && gpu_terrain_enabled && !upload_gpu_terrain(gpu_scene, terrain, textures)) goto done;
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F8) {
                terrain_uv_correction = !terrain_uv_correction;
                status_notice = terrain_uv_correction ? "SLOPE UV: ON" : "SLOPE UV: OFF";
                status_notice_time = 2.5;
                if (gpu_scene && gpu_terrain_enabled && !upload_gpu_terrain(gpu_scene, terrain, textures)) goto done;
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F9) {
                gpu_terrain_enabled = !gpu_terrain_enabled;
                status_notice = gpu_terrain_enabled ? "TERRAIN RENDER: GPU" : "TERRAIN RENDER: CPU";
                status_notice_time = 2.5;
                if (gpu_scene && gpu_terrain_enabled && !upload_gpu_terrain(gpu_scene, terrain, textures)) goto done;
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
                && (cinema.phase == TV_CINEMATIC_ARRIVAL || cinema.phase == TV_CINEMATIC_DEPARTURE)
                && (event.key.key == SDLK_ESCAPE || event.key.key == SDLK_F1
                    || (cinema.phase == TV_CINEMATIC_ARRIVAL && event.key.key == SDLK_SPACE))) {
                tv_cinematic_skip(&cinema);
                cinematic_skip_key = event.key.key;
                flight_controls = (TvFlightControls){0};
                continue;
            }
            if (frontend_enabled && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
                && event.key.key == SDLK_ESCAPE) {
                tv_frontend_return(&front);
                front.held_key = SDLK_ESCAPE;
                continue;
            }
            if (event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_KEY_DOWN
                && (event.key.key == SDLK_ESCAPE || event.key.key == SDLK_Q))) running = 0;
            if (cinema.phase != TV_CINEMATIC_FLIGHT) continue;
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_C) {
                if (!third_person && !tv_model_scene_load_player(models, startup_path, renderer, terrain)) goto done;
                third_person = !third_person;
                chase.initialized = 0;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_X)
                sight_enabled = !sight_enabled;
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
                && event.key.key >= SDLK_1 && event.key.key <= SDLK_7)
                tv_weapon_select(&weapon, (TvGun)(event.key.key - SDLK_1));
            if (show_hud && !tunnel.active && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
                && event.key.key == SDLK_N && mission.waypoint_count > 1) {
                tv_route_next(&route, &mission);
            }
        }
        if (!running) break;
        if (frontend_new_game) {
            load_reason = frontend_new_game;
            frontend_new_game = 0;
            if (load_reason == 1) {
                profile = front.profile;
#ifdef TV_FLIGHT_CHECK
                if (!pilot_enabled || !pilot_level)
#endif
                {
                    campaign.episode = profile.episode;
                    campaign.level = 0;
                }
            }
            else if (load_reason == 2 && !tv_campaign_next(&campaign)) {
                fprintf(stderr, "Cannot advance past the final campaign level\n"); goto done;
            }
            if (load_reason == 3) {
                if (!test_mode || front.selected_episode >= 3
                    || front.selected_level >= campaign.episodes[front.selected_episode].entry_count) {
                    fprintf(stderr, "Cannot load invalid test level selection\n"); goto done;
                }
                campaign.episode = front.selected_episode;
                campaign.level = front.selected_level;
            }
            SDL_strlcpy(previous_briefing, front.briefing_file, sizeof(previous_briefing));
            level_name = tv_campaign_current(&campaign)->level_name;
            flight_controls = (TvFlightControls){0};
            if (load_reason != 2) {
                weapon = (TvPlayerWeapon){0};
                afterburner = (TvAfterburner){.fuel = test_mode ? 100 : 0, .unlimited = test_mode};
            }
            tv_weapon_clear_projectiles(&weapon);
            afterburner.active = 0;
            afterburner.burn_clock = 0;
            health = (TvPlayerHealth){.shields = 65535, .invulnerable = test_mode, .difficulty = profile.difficulty};
            speed = actual_speed = TV_FLIGHT_START_SPEED;
            sight_time = accumulator = bomb_flash = 0;
            tunnels_found = 0;
            if (audio) tv_audio_stop_effects(audio);
            reload_level = 1;
            goto release_level;
        }
        if (frontend_enabled) {
            int menu_music = front.screen <= TV_FRONT_RESTART || front.screen == TV_FRONT_LEVEL_ERROR
                || front.screen == TV_FRONT_GAME_OVER || front.screen >= TV_FRONT_EPISODES;
            if (front.screen == TV_FRONT_CONTROLS && front.controls_parent == TV_FRONT_FLIGHT)
                menu_music = 0;
            if (audio) {
                tv_audio_pause_effects(audio, front.screen != TV_FRONT_FLIGHT);
                if (!no_music && front.screen >= TV_FRONT_MAIN && menu_music != frontend_music) {
                    if (!(menu_music ? tv_audio_start_menu_music(audio, startup_path)
                                     : tv_audio_start_music(audio, path, level_name))) goto done;
                    if (!menu_music && boss_waypoint != SIZE_MAX
                        && !tv_audio_start_boss_music(audio, path,
                            mission.waypoints[boss_waypoint].boss_music, &boss_music_changed)) goto done;
                    frontend_music = menu_music;
                }
            }
            if (front.screen != TV_FRONT_FLIGHT) {
                FrontendPreview preview = {terrain, textures, sky, models, &objects};
                TvFrontendAction action = tv_frontend_step(&front, dt);
                if (action == TV_FRONT_PLAY_MOVIE) {
                    if (audio
#ifdef TV_FLIGHT_CHECK
                        && !recording
#endif
                        && !tv_audio_pause(audio, 1)) goto done;
                    SDL_TimerID timer = 0;
                    if (check_frontend == 2) {
                        if (!((frontend_stage == 0 && front.screen == TV_FRONT_OUTRO)
                            || (frontend_stage == 2 && front.screen == TV_FRONT_END_MOVIE))) {
                            fprintf(stderr, "Incorrect ending movie sequence\n"); goto done;
                        }
                        ++frontend_stage;
                        timer = SDL_AddTimer(250, frontend_movie_check_skip, NULL);
                        if (!timer) { fprintf(stderr, "Cannot schedule movie skip: %s\n", SDL_GetError()); goto done; }
                    }
                    int result = play_frontend_movie(&front, path, renderer, !no_sound
#ifdef TV_FLIGHT_CHECK
                                                     , recording, &pilot_frames, pilot_frame_limit
#endif
                                                     );
                    if (timer) SDL_RemoveTimer(timer);
                    if (audio
#ifdef TV_FLIGHT_CHECK
                        && !recording
#endif
                        && !tv_audio_pause(audio, 0)) goto done;
                    if (!result) goto done;
                    if (result == 2) { running = 0; continue; }
                    if (result == 4) {
                        fprintf(stderr, "Test pilot stopped at its frame limit in a movie in %s\n", level_name);
                        goto done;
                    }
                    front.held_key = SDLK_UNKNOWN;
                    front.held_mouse = 0;
                    action = tv_frontend_movie_done(&front);
                    last = SDL_GetPerformanceCounter();
                }
                if (action == TV_FRONT_NEXT_LEVEL) {
                    frontend_new_game = 2;
                    continue;
                }
                if (action == TV_FRONT_RESUME) {
                    flight_controls = (TvFlightControls){0};
                    accumulator = 0;
                } else {
                    if (!tv_frontend_draw(&front, renderer, draw_frontend_preview, &preview)) goto done;
#ifdef TV_FLIGHT_CHECK
                    if (recording && !tv_test_recording_frame(recording)) goto done;
                    if (pilot_enabled && pilot_frame_limit && ++pilot_frames >= pilot_frame_limit) {
                        fprintf(stderr, "Test pilot stopped at its frame limit in %s, frontend screen %d\n",
                                level_name, front.screen);
                        goto done;
                    }
#endif
                    SDL_RenderPresent(renderer);
#ifdef TV_FLIGHT_CHECK
                    if (recording) tv_test_recording_wait(recording);
#endif
                    SDL_Delay(1);
                    continue;
                }
            }
        }
        if (!SDL_GetCurrentRenderOutputSize(renderer, &camera.width, &camera.height)) {
            fprintf(stderr, "Cannot update drawable size: %s\n", SDL_GetError()); goto done;
        }
        keys = SDL_GetKeyboardState(NULL);
        if (check_cinematics && cinema.phase == TV_CINEMATIC_FLIGHT && !cinematic_departed) {
            const TvWaypoint *goal = &mission.waypoints[mission.waypoint_count - 1];
            if (goal->type != 3 || cinematic_frames < 100) {
                fprintf(stderr, "Arrival did not complete through the top-down sequence\n"); goto done;
            }
            route.waypoint = mission.waypoint_count - 1;
            camera.x = tv_world_to_map(goal->x);
            camera.z = tv_world_to_map(goal->z);
            camera.y = tv_terrain_height(terrain, camera.x, camera.z) + .5;
            cinematic_departed = 1;
        }
        if (check_afterburner && afterburner_frames == 1) {
            if (surface_pickups.count != 1 || !surface_pickups.items[0].active
                || surface_pickups.items[0].type != 10) {
                fprintf(stderr, "Afterburner bunker did not drop fuel\n"); goto done;
            }
            camera.x = surface_pickups.items[0].x;
            camera.y = tv_terrain_height(terrain, camera.x, surface_pickups.items[0].z) + 0.5;
            camera.z = surface_pickups.items[0].z - 0.8;
            camera.yaw = camera.pitch = camera.roll = 0;
            flight_controls = (TvFlightControls){0};
            speed = TV_FLIGHT_START_SPEED;
        }
        if (check_pickups && tunnel.active) {
            if (pickup_check_stage == 0
                || (pickup_check_stage == 1 && !tunnel_pickups.items[0].active)) {
                const TvPickup *p = &tunnel_pickups.items[pickup_check_stage];
                if (pickup_check_stage == 1 && route.notice != TV_ROUTE_SHIELD_RESTORE) {
                    fprintf(stderr, "Shield pickup notice was not displayed\n"); goto done;
                }
                camera.z = p->z - 0.6;
                {
                    size_t index = (size_t)floor(camera.z);
                    const TvTunnelSegment *s = &tunnel.tunnel.segments[index];
                    double t = camera.z - index, dx, dy;
                    camera.x = (s->x0 * (1 - t) + s->x1 * t) / 4096.0;
                    camera.y = (s->y0 * (1 - t) + s->y1 * t) / 4096.0;
                    dx = p->x - camera.x;
                    dy = p->y - camera.y;
                    camera.yaw = atan2(dx, 0.6);
                    camera.pitch = atan2(dy, hypot(dx, 0.6));
                    camera.roll = 0;
                }
                flight_controls = (TvFlightControls){0};
                ++pickup_check_stage;
            } else if (pickup_check_stage == 2 && !tunnel_pickups.items[1].active) {
                if (health.shields != 65535 || tunnel_pickups.items[0].active
                    || tunnel_pickups.items[1].active || weapon.ion_ammo != 100
                    || route.notice != TV_ROUTE_ION) {
                    fprintf(stderr, "Tunnel pickup check: shields %d, active %d/%d, ION %d\n",
                            health.shields, tunnel_pickups.items[0].active,
                            tunnel_pickups.items[1].active, weapon.ion_ammo);
                    goto done;
                }
                weapon.selected = TV_GUN_ION;
                ++pickup_check_stage;
            }
        }
        if (cinema.phase == TV_CINEMATIC_FLIGHT) {
#ifdef TV_FLIGHT_CHECK
        if (pilot_enabled) {
            if (!update_weapon_targets(weapon_targets, &objects, fighters, tanks, terrain, models,
                                       cave_boss_id(&mission, &route, world_space))
                || !tv_test_pilot_step(&pilot, &mission, &route,
                                       tunnel.active ? &tunnel_objects : &objects,
                                       tunnel.active ? tunnel_targets : weapon_targets,
                                       tunnel.active ? tunnel_fighters : fighters,
                                       tunnel.active ? tunnel_tanks : tanks, terrain,
                                       &tunnel, world_space, &camera, &flight_controls, speed, dt, &pilot_input)) goto done;
        }
#endif
        speed = tv_flight_adjust_speed(speed,
                pilot_enabled
#ifdef TV_FLIGHT_CHECK
                ? pilot_input.throttle
#else
                ? 0
#endif
                : (int)keys[SDL_SCANCODE_W] - (int)keys[SDL_SCANCODE_S], dt);
        {
            int was_active = afterburner.active;
            actual_speed = tv_afterburner_step(&afterburner, speed,
                            (check_afterburner && surface_pickups.count == 1
                             && !surface_pickups.items[0].active)
#ifdef TV_FLIGHT_CHECK
                            || (pilot_enabled && pilot_input.afterburner)
#endif
                            || keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT], health.shields > 0, dt);
            if (audio && was_active != afterburner.active) tv_audio_afterburner(audio, afterburner.active);
            if (was_active && !afterburner.active && !afterburner.unlimited && !afterburner.fuel)
                weapon.selected = TV_GUN_PAC;
        }
        {
            TvFlightCamera previous = camera;
            int was_tunnel = tunnel.active;
            double turn = (int)keys[SDL_SCANCODE_RIGHT] - (int)keys[SDL_SCANCODE_LEFT];
            double pitch = (int)keys[SDL_SCANCODE_DOWN] - (int)keys[SDL_SCANCODE_UP];
#ifdef TV_FLIGHT_CHECK
            if (pilot_enabled) { turn = pilot_input.turn; pitch = pilot_input.pitch; }
#endif
            if (tunnel.active) {
                if (tv_tunnel_advance(&tunnel, &camera, &flight_controls, dt, turn, pitch, actual_speed)) {
                    world_space = tv_transition_exit(&tunnel, terrain, &camera);
                    tv_route_exit_tunnel(&route, &mission);
                    tv_weapon_clear_projectiles(&weapon);
                    shots.count = 0;
                    tv_effects_clear(effects);
                }
                if (tv_tunnel_player_damage(&tunnel, &health) && audio) tv_audio_play_scrape(audio);
            } else {
                size_t nearest = current_tunnel, n;
                double distance = HUGE_VAL;
                for (n = 0; n < tunnel_count; ++n) {
                    const TvTunnelPortal *p = &tunnel.portals.portals[n];
                    double dx = tv_world_to_map(p->entrance[0]) - camera.x;
                    double dz = tv_world_to_map(p->entrance[2]) - camera.z;
                    dx -= floor((dx + 128.0) / 256.0) * 256.0;
                    dz -= floor((dz + 128.0) / 256.0) * 256.0;
                    double d = dx * dx + dz * dz;
                    if (d < distance) { distance = d; nearest = n; }
                }
                if (nearest != current_tunnel) {
                    tunnel_scene_swap(&other_tunnels[current_tunnel], &tunnel, &tunnel_pickups, &tunnel_objects,
                                      &tunnel_models, &tunnel_fighters, &tunnel_tanks, &tunnel_targets);
                    current_tunnel = nearest;
                    tunnel_scene_swap(&other_tunnels[current_tunnel], &tunnel, &tunnel_pickups, &tunnel_objects,
                                      &tunnel_models, &tunnel_fighters, &tunnel_tanks, &tunnel_targets);
                }
                if (!update_weapon_targets(weapon_targets, &objects, fighters, tanks, terrain, models,
                                           cave_boss_id(&mission, &route, world_space))) goto done;
                tv_flight_controlled_advance_world(&camera, &flight_controls, dt, turn, pitch, actual_speed);
                int portal_blocked = route.waypoint < mission.waypoint_count
                    && mission.waypoints[route.waypoint].type == 5;
                if (!portal_blocked && tv_transition_enter(&tunnel, terrain, &previous, &camera)) {
                    if (!found_tunnels[current_tunnel]) {
                        found_tunnels[current_tunnel] = 1;
                        ++tunnels_found;
                    }
                    tv_route_enter_tunnel(&route, &mission, tunnel.portals.portals[current_tunnel].level);
                    tv_weapon_clear_projectiles(&weapon);
                    shots.count = 0;
                    tv_effects_clear(effects);
                    flight_controls = (TvFlightControls){0};
                } else {
                    TvPlayerOpening opening;
                    const TvPlayerOpening *passage = !portal_blocked && tv_transition_opening(&tunnel, terrain, &opening)
                        ? &opening : NULL;
                    double clearance = world_space == TV_SPACE_CAVE ? TV_CAVE_CLEARANCE : TV_PLAYER_COLLISION_RADIUS;
                    if (!portal_blocked) clearance = tv_transition_clearance(&tunnel, terrain, &camera, clearance);
                    if (tv_player_collide_world(terrain, world_space == TV_SPACE_CAVE, clearance, passage,
                                                 &objects, weapon_targets, &previous, &camera, &health, actual_speed)) {
#ifdef TV_FLIGHT_CHECK
                        if (check_tunnel) {
                            fprintf(stderr, "Tunnel approach collided at %.6f %.6f %.6f\n", previous.x, previous.y, previous.z);
                            goto done;
                        }
#endif
                        flight_controls = (TvFlightControls){0};
                        if (audio) tv_audio_play_scrape(audio);
                    }
                }
            }
            if (was_tunnel != tunnel.active) chase.initialized = 0;
            if (health.shields > 0 && was_tunnel == tunnel.active) {
                TvPickups *pickups = tunnel.active ? &tunnel_pickups : &surface_pickups;
                int collected;
                while ((collected = tv_pickups_collect_path(pickups, &previous, &camera, !tunnel.active,
                                                             &health, &weapon, &afterburner)) > 0) {
                    route.notice = tv_game_pickups[collected - 1].notice;
                    route.notice_time = 1;
                    if (audio) tv_audio_play_pickup(audio);
                }
                if (collected < 0) goto done;
            }
        }
        sight_time += dt;
        bomb_flash = fmax(0, bomb_flash - dt);
        pickup_anim += dt;
        tv_model_scene_set_time(pickup_models, pickup_anim);
        /* The object morph animations (the C-Nome walk cycle and friends)
           run on the same clock. */
        model_anim += dt;
        tv_model_scene_set_time(models, model_anim);
        accumulator += dt;
        while (health.shields > 0 && accumulator >= 1.0 / 60.0) {
            if (tunnel.active) {
                size_t n;
                tv_player_health_step(&health, 1.0 / 60.0);
                tv_game_fire_weapon(&weapon, &camera, actual_speed, !afterburner.active
                                    && (check_tunnel
#ifdef TV_FLIGHT_CHECK
                                        || (pilot_enabled && pilot_input.fire)
#endif
                                        || (cinematic_skip_key != SDLK_SPACE && keys[SDL_SCANCODE_SPACE])),
                                    health.shields > 0, 1.0 / 60.0, audio);
                for (n = 0; n < tunnel_objects.object_count; ++n) {
                    TvFighter *fighter = &tunnel_fighters[n];
                    const TvObject *obj = &tunnel_objects.objects[n];
                    const TvObjectDefinition *def = &tunnel_objects.definitions[obj->definition];
                    TvTank *tank = &tunnel_tanks[n];
                    if (obj->strength <= 0) continue;
                    if (fighter->enabled && tv_fighter_step_tunnel(fighter, def, &camera, 1.0 / 60.0)
                        && !tv_game_add_enemy_shot(&shots, fighter, NULL, def)) goto done;
                    if (fighter->enabled) {
                        TvFlightCamera pose = {.x = fighter->x, .y = fighter->y, .z = fighter->z};
                        tv_tunnel_constrain_position(&tunnel, &pose);
                        fighter->x = pose.x; fighter->y = pose.y; fighter->z = pose.z;
                    }
                    if (tv_tank_step(tank, def, &camera, actual_speed, 1.0 / 60.0)
                        && !tv_game_add_enemy_shot(&shots, NULL, tank, def)) goto done;
                    const TvFighter *pose = tank->pose.enabled ? &tank->pose : fighter;
                    tunnel_targets[n].x = pose->x;
                    tunnel_targets[n].y = pose->y;
                    tunnel_targets[n].z = pose->z;
                    tunnel_targets[n].yaw = pose->yaw;
                    tunnel_targets[n].pitch = pose->pitch;
                }
                for (n = 0; n < shots.count; ++n) {
                    TvFighterShot *shot = &shots.shots[n];
                    if (tv_fighter_shot_step_collide(shot, NULL, &camera, &health, 1.0 / 60.0,
                                                     tunnel_shot_collision, &tunnel) && audio)
                        tv_audio_play_hit(audio);
                    if (shot->active && !tv_tunnel_contains(&tunnel, shot->x, shot->y, shot->z))
                        shot->active = 0;
                    if (shot->proximity_pending) {
                        if (audio) tv_audio_play_projectile(audio, shot->type, shot->x, shot->z, &camera);
                        shot->proximity_pending = 0;
                    }
                }
                if (health.shields <= 0) break;
                if (tv_weapon_step_collide(&weapon, &tunnel_objects, tunnel_fighters, tunnel_tanks, tunnel_targets,
                                           NULL, 1.0 / 60.0, tunnel_shot_collision, &tunnel) && audio)
                    tv_audio_play_hit(audio);
                for (n = 0; n < TV_PLAYER_SHOT_LIMIT; ++n)
                    if (weapon.shots[n].active
                        && !tv_tunnel_contains(&tunnel, weapon.shots[n].x, weapon.shots[n].y, weapon.shots[n].z))
                        weapon.shots[n].active = 0;
                if (!tv_game_process_impacts(&weapon, &health, &tunnel_pickups, &tunnel_objects,
                                             tunnel_fighters, tunnel_tanks, tunnel_targets, pickup_radii,
                                             NULL, &camera, effects, 1.0 / 60.0, &bomb_flash)) goto done;
                tv_route_step(&route, &mission, &objects, &camera, 1.0 / 60.0);
                accumulator -= 1.0 / 60.0;
                continue;
            }
            tv_game_fire_weapon(&weapon, &camera, actual_speed, !afterburner.active
                                && ((cinematic_skip_key != SDLK_SPACE && keys[SDL_SCANCODE_SPACE])
#ifdef TV_FLIGHT_CHECK
                                    || (pilot_enabled && pilot_input.fire)
#endif
                                   ),
                                health.shields > 0, 1.0 / 60.0, audio);
            if (check_boss && boss_check_stage == 1) {
                const TvWaypoint *point = &mission.waypoints[route.waypoint];
                if (audio && !no_music && !boss_music_changed) {
                    fprintf(stderr, "Boss music did not start\n"); goto done;
                }
                objects.objects[boss_check_part].strength = 0;
                objects.objects[point->boss_id].strength = 4096;
            }
            if (!update_weapon_targets(weapon_targets, &objects, fighters, tanks, terrain, models,
                                       cave_boss_id(&mission, &route, world_space))) goto done;
            if (route.waypoint < mission.waypoint_count) {
                const TvWaypoint *point = &mission.waypoints[route.waypoint];
                if (point->type == 5 && tv_route_boss_protected(point, &objects)) {
                    TvObject *boss = &objects.objects[point->boss_id];
                    boss->strength = boss->initial_strength;
                    boss->destroyed = 0;
                    weapon_targets[point->boss_id].invulnerable = 1;
                }
            }
            if (check_afterburner && afterburner_frames == 0) {
                size_t n;
                for (n = 0; n < objects.object_count; ++n) {
                    TvObject *obj = &objects.objects[n];
                    TvObjectDefinition *def = &objects.definitions[obj->definition];
                    if (obj->strength > 0 && def->attributes[2] == 100 && def->attributes[3] == 10) {
                        check_bunker = n;
                        break;
                    }
                }
                if (check_bunker == SIZE_MAX) {
                    fprintf(stderr, "No Arctic afterburner bunker found\n"); goto done;
                }
                objects.objects[check_bunker].strength = 4096;
                weapon.shots[0] = (TvPlayerShot){.x = weapon_targets[check_bunker].x,
                    .y = weapon_targets[check_bunker].y + 0.1,
                    .z = weapon_targets[check_bunker].z, .active = 1};
            }
            if (check_boss && boss_check_stage < 2) {
                TvWaypoint *point = &mission.waypoints[route.waypoint];
                const TvWeaponTarget *target = &weapon_targets[point->boss_id];
                weapon.shots[0] = (TvPlayerShot){.x = target->x, .y = target->y,
                    .z = target->z, .active = 1};
            }
            if (tv_weapon_step_collide(&weapon, &objects, fighters, tanks, weapon_targets, terrain, 1.0 / 60.0,
                                       world_space == TV_SPACE_CAVE ? tv_cave_projectile_hit : NULL,
                                       terrain) && audio)
                tv_audio_play_hit(audio);
            if (check_boss && boss_check_stage == 0) {
                const TvObject *boss = &objects.objects[mission.waypoints[route.waypoint].boss_id];
                if (weapon.impact_count != 1 || boss->strength != boss->initial_strength
                    || weapon.impacts[0].destroyed) {
                    fprintf(stderr, "Boss shield did not protect against a real weapon hit\n"); goto done;
                }
                boss_check_stage = 1;
            } else if (check_boss && boss_check_stage == 1) {
                if (weapon.impact_count != 1 || !weapon.impacts[0].destroyed) {
                    fprintf(stderr, "Unprotected boss did not take a fatal weapon hit\n"); goto done;
                }
                boss_check_stage = 2;
            }
            if (!tv_game_process_impacts(&weapon, &health, &surface_pickups, &objects, fighters, tanks,
                                         weapon_targets, pickup_radii, terrain, &camera,
                                         effects, 1.0 / 60.0, &bomb_flash)) goto done;
            tv_player_health_step(&health, 1.0 / 60.0);
            if ((fighters || tanks)
                && !tv_game_step_fighters(fighters, tanks, &objects, terrain, &camera, actual_speed,
                                  &shots, &health, audio, 1.0 / 60.0,
                                  world_space == TV_SPACE_CAVE ? tv_cave_projectile_hit : NULL, terrain,
                                  route.waypoint < mission.waypoint_count
                                  && mission.waypoints[route.waypoint].type == 5)) goto done;
            if (health.shields <= 0) break;
            {
                size_t old = route.waypoint;
                tv_route_step(&route, &mission, &objects, &camera, 1.0 / 60.0);
                if (old < mission.waypoint_count && mission.waypoints[old].type == 5
                    && old != route.waypoint && route.notice == TV_ROUTE_BOSS_DESTROYED) {
                    int32_t id = mission.waypoints[old].boss_id;
                    const TvObjectDefinition *def = &objects.definitions[objects.objects[id].definition];
                    const TvWeaponTarget *target = &weapon_targets[id];
                    double radius = fmax(0.06, def->radius / 1048576.0);
                    for (int n = 0; n < 11; ++n) {
                        double angle = n * (6.283185307179586 / 10.0);
                        TvWeaponImpact blast = {.x = target->x + (n == 10 ? 0 : cos(angle) * radius),
                            .y = target->y + (n == 10 ? 0 : sin(angle * 3) * radius),
                            .z = target->z + (n == 10 ? 0 : sin(angle) * radius),
                            .size = radius * (n == 10 ? 4 : 2), .type = TV_IMPACT_AIR};
                        tv_effects_add(effects, &blast);
                    }
                    if (audio) tv_audio_play_hit(audio);
                }
            }
            accumulator -= 1.0 / 60.0;
        }
        {
            size_t current = !tunnel.active && route.waypoint < mission.waypoint_count
                && mission.waypoints[route.waypoint].type == 5 ? route.waypoint : SIZE_MAX;
            if (current != boss_waypoint) {
                if (boss_music_changed && audio && !no_music
                    && !tv_audio_start_music(audio, path, level_name)) goto done;
                boss_music_changed = 0;
                boss_waypoint = current;
                if (current != SIZE_MAX) {
                    if (audio) tv_audio_play_warning(audio);
                    if (audio && !no_music && !tv_audio_start_boss_music(audio, path,
                            mission.waypoints[current].boss_music, &boss_music_changed)) goto done;
                    if (!route.notice_time) {
                        route.notice = TV_ROUTE_BOSS_AHEAD;
                        route.notice_time = 1;
                    }
                }
            }
            if (check_boss && boss_check_stage == 2) {
                if (current != SIZE_MAX || route.notice != TV_ROUTE_BOSS_DESTROYED
                    || boss_music_changed || route.finished) {
                    fprintf(stderr, "Boss completion did not advance to the next route point\n"); goto done;
                }
                puts("Boss shield, weapon damage, defeat, music restoration and route progression passed.");
                ok = 1;
                goto done;
            }
        }
        } else {
            unsigned events = tv_cinematic_step(&cinema, &camera, terrain, dt);
            if (cinema.phase == TV_CINEMATIC_DEPARTURE || cinema.phase == TV_CINEMATIC_COMPLETE)
                health.shields = 65535;
            if ((events & TV_CINEMATIC_BLAST) && audio) tv_audio_play_departure(audio);
            if ((events & TV_CINEMATIC_JUMP) && audio) tv_audio_play_hit(audio);
            if (cinema.phase != TV_CINEMATIC_COMPLETE) {
                TvPlayerHealth protected_health = health;
                protected_health.invulnerable = 1;
                if ((fighters || tanks) && !tv_game_step_fighters(fighters, tanks, &objects, terrain,
                        &camera, 0, &shots, &protected_health, audio, dt, NULL, NULL, 0)) goto done;
                tv_effects_step(effects, dt);
            }
        }
        if (cinema.phase == TV_CINEMATIC_FLIGHT && route.finished && !tunnel.active && health.shields > 0) {
            tv_cinematic_depart(&cinema, &camera, actual_speed, terrain);
            flight_controls = (TvFlightControls){0};
            tv_weapon_clear_projectiles(&weapon);
            shots.count = 0;
            tv_effects_clear(effects);
            if (afterburner.active && audio) tv_audio_afterburner(audio, 0);
            afterburner.active = 0;
            health.shields = 65535;
            accumulator = 0;
        }
        hud_state.waypoint = route.waypoint;
        hud_state.speed = actual_speed;
        {
            size_t n;
            for (n = 0; n < tunnel.impact_count; ++n) {
                tv_effects_add(effects, &tunnel.impacts[n]);
                if (audio) tv_audio_play_hit(audio);
            }
            tunnel.impact_count = 0;
            if (tunnel.electric_sounds && audio) tv_audio_play_electric(audio);
            tunnel.electric_sounds = 0;
        }
        hud_state.tunnel_active = tunnel.active;
        if (tunnel.active) {
            const TvTunnelSegment *last_segment = &tunnel.tunnel.segments[tunnel.tunnel.count - 1];
            hud_state.tunnel_exit_x = last_segment->x1 / 4096.0;
            hud_state.tunnel_exit_y = last_segment->y1 / 4096.0;
            hud_state.tunnel_exit_z = (double)tunnel.tunnel.count;
        }
        {
        int cinematic = cinema.phase != TV_CINEMATIC_FLIGHT;
        if (cinematic || !third_person) chase.initialized = 0;
        TvFlightCamera effect_camera = cinematic ? cinema.eye
                                      : third_person ? tv_flight_chase_step(&chase, &camera, dt) : camera;
        effect_camera.width = camera.width;
        effect_camera.height = camera.height;
        if (cinema.flash > 0) {
            effect_camera.pitch += sin(cinema.time * 173) * .035 * cinema.flash / .25;
            effect_camera.roll += cos(cinema.time * 127) * .035 * cinema.flash / .25;
        }
        if (bomb_flash > 0) {
            if (!SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND)
                || !SDL_SetRenderDrawColor(renderer, terrain->palette[31 * 3],
                                           terrain->palette[31 * 3 + 1], terrain->palette[31 * 3 + 2],
                                           (Uint8)(192 * bomb_flash / (0.125 * TV_GAME_SECOND)))
                || !SDL_RenderFillRect(renderer, NULL)
                || !SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE)) {
                fprintf(stderr, "Cannot draw smart bomb flash: %s\n", SDL_GetError()); goto done;
            }
        }
        Uint64 phase = check_performance ? SDL_GetPerformanceCounter() : 0;
        TunnelDrawContext tunnel_scene = {
            .terrain = terrain, .models = models, .pickup_models = pickup_models, .enemy_models = tunnel_models,
            .pickup_objects = &pickup_object_list, .enemies = &tunnel_objects, .pickups = &tunnel_pickups,
            .fighters = tunnel_fighters, .tanks = tunnel_tanks, .weapon = &weapon, .effects = effects,
            .player = &camera, .third_person = third_person
        };
        if (tunnel.active && third_person) tv_tunnel_constrain_camera(&tunnel, &effect_camera);
#ifdef TV_FLIGHT_CHECK
        if (check_tunnel && tunnel.active
            && (!tv_tunnel_contains(&tunnel, camera.x, camera.y, camera.z)
                || !tv_tunnel_contains(&tunnel, effect_camera.x, effect_camera.y, effect_camera.z))) {
            fprintf(stderr, "Tunnel check: ship or camera escaped the tunnel bounds\n");
            goto done;
        }
#endif
        TunnelMouths mouths = {&tunnel, other_tunnels, tunnel_count,
            route.waypoint < mission.waypoint_count && mission.waypoints[route.waypoint].type == 5};
        if (tunnel.active) tv_effects_projectiles(effects, &weapon, shots.shots, shots.count, terrain);
        if (tunnel.active ? !tv_tunnel_draw_contents(&tunnel, renderer, &effect_camera,
                                                    draw_tunnel_contents, &tunnel_scene)
                          : !draw_flight_view(renderer, terrain, textures, sky, models, &objects,
                                pickup_models, &pickup_object_list, &surface_pickups, &camera,
                                fighters, tanks, &shots, third_person, &effect_camera, &mission,
                                cinematic ? cinema.ship_visible : third_person == 1, world_space,
                                cave_boss_id(&mission, &route, world_space),
                                draw_surface_tunnel_mouths, &mouths,
                                cinematic ? NULL : &weapon, effects, gpu_terrain_enabled)) goto done;
        if (check_performance && performance_frames >= 10)
            performance_scene += SDL_GetPerformanceCounter() - phase;
        if (check_performance) phase = SDL_GetPerformanceCounter();
        if (check_performance && performance_frames >= 10)
            performance_mouth += SDL_GetPerformanceCounter() - phase;
        if (check_performance) phase = SDL_GetPerformanceCounter();
        if (cinema.flash > 0) {
            if (!SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND)
                || !SDL_SetRenderDrawColor(renderer, 255, 220, 180, (Uint8)(192 * cinema.flash / .25))
                || !SDL_RenderFillRect(renderer, NULL)
                || !SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE)) {
                fprintf(stderr, "Cannot draw departure flash: %s\n", SDL_GetError()); goto done;
            }
        }
        tv_hud_set_wide(hud, front.hud_mode);
        tv_notice_set_ui_stretch(notice, front.ui_mode);
        if ((!tunnel.active && !gpu_scene && !tv_effects_draw(effects, renderer, &effect_camera, 1))
            || (!cinematic && (tunnel.active || gpu_scene
                ? !tv_draw_player_sight(renderer, &camera, &effect_camera, &sight, sight_palette,
                                     sight_enabled && health.shields > 0, sight_time)
                : !tv_draw_player_weapon(renderer, models, terrain, &camera, third_person,
                                      &weapon, &sight, sight_palette, sight_enabled && health.shields > 0, sight_time)))
            || (!cinematic && (show_hud ? !tv_hud_draw(hud, renderer, &hud_state)
                    : (fighters || tanks) && !draw_shields(renderer, &health)))
            || !tv_notice_draw(notice, renderer, cinema.phase == TV_CINEMATIC_COMPLETE
                                ? TV_ROUTE_MISSION_COMPLETE : cinematic ? TV_ROUTE_NO_NOTICE : route.notice)
            || (test_mode && !tv_hud_draw_fps(renderer, fps))) goto done;
        if (status_notice_time > 0) {
            /* The original presentation scales the notice with the centred
               4:3 region; the stretch presentation with the full window. */
            float region = front.ui_mode ? (float)camera.width
                : (float)fmin(camera.width, camera.height * 4.0 / 3.0);
            float scale = region / 1280.0f;
            float x0 = front.ui_mode ? 0 : (camera.width - region) / 2;
            if (!tv_hud_draw_text(renderer, x0 + 40 * scale, camera.height * .25f,
                                 3 * scale, status_notice, (SDL_Color){226, 137, 65, 255})) goto done;
            status_notice_time = fmax(0, status_notice_time - dt);
        }
        if (check_performance && performance_frames >= 10)
            performance_overlay += SDL_GetPerformanceCounter() - phase;
        }
        if (check_tunnel && output && tunnel.active && (tunnel_frames == 0 || tunnel_frames == 119)
            && !frontend_check_capture(renderer, output, tunnel_frames ? "" : ".entry.bmp")) goto done;
        if (check_cinematics) {
            if (++cinematic_frames > 1000) {
                fprintf(stderr, "Mission cinematic sequence did not finish\n"); goto done;
            }
            if (output && !cinematic_captured && cinema.phase == TV_CINEMATIC_DEPARTURE && cinema.time >= 3) {
                SDL_Surface *surface = SDL_CreateSurface(camera.width, camera.height, SDL_PIXELFORMAT_RGBA32);
                if (!surface) { fprintf(stderr, "Cannot allocate cinematic screenshot\n"); goto done; }
                if (!tv_render_read_rgba(renderer, NULL, surface->pixels, surface->pitch)
                    || !SDL_SaveBMP(surface, output)) {
                    fprintf(stderr, "Cannot save cinematic screenshot: %s\n", SDL_GetError());
                    SDL_DestroySurface(surface); goto done;
                }
                SDL_DestroySurface(surface);
                cinematic_captured = 1;
            }
            if (cinema.phase == TV_CINEMATIC_COMPLETE) {
                if (!cinematic_departed || !route.finished || cinema.ship_visible || health.shields != 65535
                    || (output && !cinematic_captured)) {
                    fprintf(stderr, "Mission cinematic completion state is invalid\n"); goto done;
                }
                puts("Original arrival, DUN trigger and departure completed.");
                running = 0;
            }
        }
        {
        Uint64 phase = check_performance ? SDL_GetPerformanceCounter() : 0;
#ifdef TV_FLIGHT_CHECK
        if (recording && !tv_test_recording_frame(recording)) goto done;
#endif
        SDL_RenderPresent(renderer);
#ifdef TV_FLIGHT_CHECK
        if (recording) tv_test_recording_wait(recording);
#endif
        if (check_performance && performance_frames >= 10)
            performance_present += SDL_GetPerformanceCounter() - phase;
        }
        ++fps_frames;
#ifdef TV_FLIGHT_CHECK
        if (pilot_enabled && pilot_frame_limit && ++pilot_frames >= pilot_frame_limit) {
            fprintf(stderr, "Test pilot stopped at its frame limit in %s, waypoint %zu\n", level_name, route.waypoint);
            goto done;
        }
#endif
        if (check_afterburner && afterburner.active) {
            if (afterburner.fuel != afterburner_start_fuel + (test_mode ? 120 : 119) || actual_speed < 3.0
                || surface_pickups.items[0].active || route.notice != TV_ROUTE_AFTERBURNER) {
                fprintf(stderr, "Afterburner pickup or activation failed\n"); goto done;
            }
            puts("Afterburner drop, pickup and activation completed.");
            running = 0;
        }
        if (check_afterburner && ++afterburner_frames > 150) {
            fprintf(stderr, "Afterburner pickup was not collected during flight (delta y %.3f, z %.3f, radius %.3f)\n",
                    camera.y - surface_pickups.items[0].y, camera.z - surface_pickups.items[0].z,
                    surface_pickups.items[0].radius);
            goto done;
        }
        if (check_performance && ++performance_frames == 10)
            performance_start = SDL_GetPerformanceCounter();
        if (check_performance && performance_frames == 130) {
            double elapsed = (double)(SDL_GetPerformanceCounter() - performance_start)
                             / SDL_GetPerformanceFrequency();
            printf("Surface benchmark: %.2f ms/frame (%d frames)\n", elapsed * 1000 / 120, 120);
            printf("  scene %.2f ms, mouth %.2f ms, overlay %.2f ms, present %.2f ms\n",
                   performance_scene * 1000.0 / SDL_GetPerformanceFrequency() / 120,
                   performance_mouth * 1000.0 / SDL_GetPerformanceFrequency() / 120,
                   performance_overlay * 1000.0 / SDL_GetPerformanceFrequency() / 120,
                   performance_present * 1000.0 / SDL_GetPerformanceFrequency() / 120);
            running = 0;
        }
        if (check_tunnel && tunnel.active && ++tunnel_frames == (check_pickups ? 240 : 120)) {
            if (check_pickups && (pickup_check_stage != 3 || weapon.ion_ammo <= 0
                                  || weapon.ion_ammo >= 100)) {
                fprintf(stderr, "Tunnel pickups were not collected or ION did not fire (stage %d, ammo %d)\n",
                        pickup_check_stage, weapon.ion_ammo);
                goto done;
            }
            puts("Tunnel entry and firing completed.");
            running = 0;
        }
        if (check_tunnel && !tunnel.active && ++entry_frames > 300) {
            fprintf(stderr, "Tunnel entry check timed out\n");
            goto done;
        }
    }
    ok = !pilot_enabled;
#ifdef TV_FLIGHT_CHECK
    if (pilot_complete) ok = 1;
#endif
done:
#ifdef TV_FLIGHT_CHECK
    if (recording) {
        if (pilot_enabled && !pilot_complete)
            fprintf(stderr, "Saving partial video; the pilot did not complete the campaign.\n");
        if (!tv_test_recording_close(recording)) ok = 0;
        recording = NULL;
    }
#endif
    if (!ok && !pilot_enabled && load_reason && loading_level && !reload_level && renderer) {
        fprintf(stderr, "Cannot load level %s. No levels have been skipped.\n", level_name);
        reload_level = -1;
    }
release_level:
    if (gpu_scene) tv_gpu_scene_terrain_clear(gpu_scene);
    saved_sound = front.sound_volume;
    saved_music = front.music_volume;
    saved_fullscreen = front.fullscreen;
    free(before); free(after); free(fighters); free(tanks); free(shots.shots);
    free(weapon_targets);
    free(tunnel_targets);
    free(tunnel_fighters);
    free(tunnel_tanks);
    tv_route_free(&route);
    tv_model_free(&sight);
    tv_notice_free(notice);
    tv_hud_free(hud);
    tv_effects_free(effects);
    tv_frontend_free(&front);
    tv_model_scene_free(models);
    tv_model_scene_free(tunnel_models);
    tv_model_scene_free(pickup_models);
    PROFILE_STEP("shutdown: model scenes freed");
    tv_pickups_free(&tunnel_pickups);
    tv_pickups_free(&surface_pickups);
    tv_tunnel_flight_free(&tunnel);
    if (sky) tv_texture_destroy(sky);
    if (textures) tv_texture_destroy(textures);
    tv_objects_free(&objects);
    tv_objects_free(&tunnel_objects);
    tv_mission_free(&mission);
    tv_terrain_free(terrain);
    if (other_tunnels) {
        for (size_t n = 0; n < tunnel_count; ++n) tunnel_scene_free(&other_tunnels[n]);
    }
    free(other_tunnels);
    free(found_tunnels);
    other_tunnels = NULL; found_tunnels = NULL;
    tunnel_count = current_tunnel = 0;
    world_space = TV_SPACE_SURFACE;
    PROFILE_STEP("shutdown: world state freed");
    if (reload_level) {
        before = after = NULL;
        fighters = NULL; tanks = NULL;
        weapon_targets = tunnel_targets = NULL;
        tunnel_fighters = NULL;
        tunnel_tanks = NULL;
        shots = (TvEnemyShots){0};
        models = tunnel_models = pickup_models = NULL;
        sky = textures = NULL;
        effects = NULL; notice = NULL;
        cinema = (TvCinematic){0};
        status_notice_time = 0;
        status_notice = NULL;
        cinematic_skip_key = SDLK_UNKNOWN;
        memset(pickup_radii, 0, sizeof(pickup_radii));
        if (reload_level < 0) {
            reload_level = 0;
            loading_level = 0;
            tv_frontend_init(&front, &objects);
            front.profile = profile;
            front.test_campaign = test_mode ? &campaign : NULL;
            front.sound_volume = saved_sound;
            front.music_volume = saved_music;
            front.fullscreen = saved_fullscreen;
            front.render_mode = fsr1_factor;
            if (!tv_frontend_load(&front, startup_path, path, "ARTIC.LVL", renderer)) goto done;
            front.screen = TV_FRONT_LEVEL_ERROR;
            SDL_strlcpy(front.load_error, level_name, sizeof(front.load_error));
            if (audio) tv_audio_stop_effects(audio);
            goto run_loop;
        }
        goto load_level;
    }
    tv_campaign_free(&campaign);
    tv_audio_free(audio);
    free(startup_path);
    tv_ai_shutdown();
    tv_texture_shutdown();
    PROFILE_STEP("shutdown: texture pairs freed");
    tv_gpu_scene_destroy(gpu_scene);
    PROFILE_STEP("shutdown: gpu scene destroyed");
    app_shutdown(window, renderer);
    PROFILE_STEP("shutdown: renderer destroyed");
    free(terrain);
    return ok ? 0 : 1;
}

