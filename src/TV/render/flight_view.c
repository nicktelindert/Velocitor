/* The 3D flight view, split from game.c per the clean-code pass: the sky,
   terrain, models, pickups and projectiles of one frame, plus the session
   render settings (the FSR1 frame upscale, the ambient occlusion, the slope
   UV correction and the native-path filter levels) it renders with. */
#include "flight_view.h"
#include "camera.h"
#include "cave.h"
#include "texture.h"
#include "terrain_atlas.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { RANGE = TV_FLIGHT_TERRAIN_RADIUS };

static int ambient_occlusion = 1;
/* The FSR1 frame upscale: 0 = off, 2 = quality (half resolution render),
   4 = performance (quarter resolution render). */
static int fsr1_factor;
/* The native-resolution anti-aliasing and anisotropic filtering levels
   (0 = off), applied while the FSR1 frame upscale is off; the quality
   preset keeps 8x/16x and the performance preset 4x/8x. */
static int filter_msaa, filter_anisotropy;
/* F8 turns the slope UV correction on or off. It is separate from the
   terrain smoothing (F7) and from the GPU terrain buffer (F9). */
static int terrain_uv_correction = 1;

void tv_flight_view_set_mode(int mode) { fsr1_factor = mode; }
int tv_flight_view_mode(void) { return fsr1_factor; }
void tv_flight_view_toggle_uv_correction(void) { terrain_uv_correction = !terrain_uv_correction; }
int tv_flight_view_uv_correction(void) { return terrain_uv_correction; }
void tv_flight_view_set_ambient_occlusion(int enable) { ambient_occlusion = enable; }
void tv_flight_view_set_filter(int msaa_samples, int anisotropy)
{
    filter_msaa = msaa_samples;
    filter_anisotropy = anisotropy;
}
int tv_flight_view_filter_msaa(void) { return filter_msaa; }
int tv_flight_view_filter_anisotropy(void) { return filter_anisotropy; }

/* The scene preset for the next tv_gpu_scene_create: the FSR1 presets carry
   their fixed MSAA/anisotropy pairs; the native path carries the persisted
   filter settings, with the sample counts mapped onto the SDL enum values. */
void tv_flight_view_scene_preset(SDL_Renderer *renderer)
{
    int msaa, anisotropy;
    if (fsr1_factor == 2) { msaa = SDL_GPU_SAMPLECOUNT_8; anisotropy = 16; }
    else if (fsr1_factor == 4) { msaa = SDL_GPU_SAMPLECOUNT_4; anisotropy = 8; }
    else {
        msaa = filter_msaa == 2 ? SDL_GPU_SAMPLECOUNT_2
            : filter_msaa == 4 ? SDL_GPU_SAMPLECOUNT_4
            : filter_msaa == 8 ? SDL_GPU_SAMPLECOUNT_8 : SDL_GPU_SAMPLECOUNT_1;
        anisotropy = filter_anisotropy;
    }
    (void)renderer;
    tv_gpu_scene_preset(msaa, anisotropy);
}

const TvFighter *tv_world_object_pose(const TvTerrain *terrain, const TvObjects *objects,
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

int32_t tv_cave_boss_id(const TvMission *mission, const TvRoute *route, TvWorldSpace space)
{
    if (space == TV_SPACE_CAVE && route->waypoint < mission->waypoint_count
        && mission->waypoints[route->waypoint].type == 5)
        return mission->waypoints[route->waypoint].boss_id;
    return -1;
}

int tv_flight_surface_item_add(TvFlightDrawItem **items, size_t *count, size_t *capacity,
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

int tv_upload_gpu_terrain(TvGpuScene *scene, const TvTerrain *terrain, SDL_Texture *textures)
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
    unsigned columns = (unsigned)width / (unsigned)tv_terrain_atlas_cell();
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
                                      tv_terrain_atlas_cell(), width),
                    tv_flight_atlas_v(slope_tile_coordinate(v, dx, natural), tex, 0, columns,
                                      tv_terrain_atlas_cell(), height)};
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

int tv_flight_draw_view(SDL_Renderer *renderer, const TvTerrain *terrain,
                        SDL_Texture *textures, SDL_Texture *sky,
                        TvModelScene *models, const TvObjects *objects,
                        TvModelScene *pickup_models, const TvObjects *pickup_objects,
                        const TvPickups *pickups, const TvFlightCamera *player,
                        const TvFighter *fighters, const TvTank *tanks,
                        const TvEnemyShots *shots, int third_person, const TvFlightCamera *eye,
                        const TvMission *mission, int ship_visible,
                        TvWorldSpace space, int32_t cave_boss,
                        TvSurfaceTileOverlay overlay, void *overlay_context,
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
    batch.texture_cell = tv_terrain_atlas_cell();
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
            if (!tv_flight_surface_item_add(&items, &count, &capacity, camera, x + .5, z + .5, 0, 0, 0, range)) goto done;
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
        if (!tv_flight_surface_item_add(&items, &count, &capacity, camera,
                              camera->x + dx, camera->z + dz, radius, i, 1, range)) goto done;
    }
    if (!view.gpu && effects) for (i = 0; i < shots->count; ++i) {
        const TvFighterShot *shot = &shots->shots[i];
        if (!shot->active) continue;
        double x = camera->x + remainder(shot->x - camera->x, 256);
        double z = camera->z + remainder(shot->z - camera->z, 256);
        if (!tv_flight_surface_item_add(&items, &count, &capacity, camera, x, z, .055, i, 2, range)) goto done;
    }
    for (i = 0; i < pickups->count; ++i) {
        const TvPickup *p = &pickups->items[i];
        double dx, dz;
        if (!p->active) continue;
        dx = p->x - camera->x; dz = p->z - camera->z;
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        if (!tv_flight_surface_item_add(&items, &count, &capacity, camera,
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
            if (!tv_flight_surface_item_add(&items, &count, &capacity, camera, camera->x + dx, camera->z + dz,
                                  tv_model_scene_departure_radius(models), i, 5, range)) goto done;
        }
    }
    if (ship_visible) {
        double dx = remainder(player->x - camera->x, 256), dz = remainder(player->z - camera->z, 256);
        if (!tv_flight_surface_item_add(&items, &count, &capacity, camera, camera->x + dx, camera->z + dz,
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
            const TvFighter *pose = tv_world_object_pose(terrain, objects, fighters, tanks,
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
            const TvFighter *pose = tv_world_object_pose(terrain, objects, fighters, tanks,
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

int tv_flight_draw(SDL_Renderer *renderer, const TvTerrain *terrain,
                   SDL_Texture *textures, SDL_Texture *sky,
                   TvModelScene *models, const TvObjects *objects,
                   TvModelScene *pickup_models, const TvObjects *pickup_objects,
                   const TvPickups *pickups, const TvFlightCamera *player,
                   const TvFighter *fighters, const TvTank *tanks,
                   const TvEnemyShots *shots, int third_person)
{
    return tv_flight_draw_view(renderer, terrain, textures, sky, models, objects, pickup_models,
        pickup_objects, pickups, player, fighters, tanks, shots, third_person, NULL, NULL, third_person == 1,
        TV_SPACE_SURFACE, -1, NULL, NULL, NULL, NULL, tv_gpu_scene_has_terrain(tv_gpu_scene_get(renderer)));
}