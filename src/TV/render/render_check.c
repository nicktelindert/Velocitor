/* The neighbouring-level tunnel cache, the weapon-target bounds and the
   standalone rendering checks, split from game.c per the clean-code pass.
   The checks compare the cached GPU paths against the sliced CPU paths
   pixel by pixel; the tunnel scenes load once per level and swap in when
   the player flies near their portals. */
#include "render_check.h"
#include "camera.h"
#include "cave.h"
#include "enemy_shots.h"
#include "game_combat.h"
#include "player_collision.h"
#include "render_readback.h"
#include "tank.h"
#include "terrain_atlas.h"
#include "texture.h"
#include "tunnel_flight.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void tv_tunnel_scene_free(TvTunnelScene *scene)
{
    tv_tunnel_flight_free(&scene->flight);
    tv_pickups_free(&scene->pickups);
    tv_objects_free(&scene->objects);
    tv_model_scene_free(scene->models);
    free(scene->fighters);
    free(scene->tanks);
    free(scene->targets);
    *scene = (TvTunnelScene){0};
}

void tv_tunnel_scene_swap(TvTunnelScene *scene, TvTunnelFlight *flight, TvPickups *pickups,
                          TvObjects *objects, TvModelScene **models, TvFighter **fighters,
                          TvTank **tanks, TvWeaponTarget **targets)
{
    TvTunnelScene previous = {*flight, *pickups, *objects, *models, *fighters, *tanks, *targets};
    *flight = scene->flight; *pickups = scene->pickups; *objects = scene->objects;
    *models = scene->models; *fighters = scene->fighters; *targets = scene->targets;
    *tanks = scene->tanks;
    *scene = previous;
}

int tv_tunnel_scene_load(TvTunnelScene *scene, const char *path, const char *level, size_t index,
                         SDL_Renderer *renderer, const TvTerrain *terrain,
                         const double radii[TV_PICKUP_TYPES], TvDifficulty difficulty)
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
        tv_fighter_init_tunnel(&scene->fighters[n], obj, def, &scene->flight.tunnel);
        if (!tv_tank_init(&scene->tanks[n], obj, def, NULL, model)) goto fail;
        tv_weapon_target_bounds(&scene->targets[n], model, def->logic);
    }
    return 1;
fail:
    tv_tunnel_scene_free(scene);
    return 0;
}

int tv_tunnel_scene_draw_mouths(const TvTunnelFlight *active, const TvTunnelScene *others,
                               size_t count, SDL_Renderer *renderer, const TvTerrain *terrain,
                               const TvFlightCamera *camera)
{
    size_t i;
    if (!tv_tunnel_draw_mouth(active, renderer, terrain, camera)) return 0;
    for (i = 0; i < count; ++i)
        if (!tv_tunnel_draw_mouth(&others[i].flight, renderer, terrain, camera)) return 0;
    return 1;
}

int tv_draw_surface_tunnel_mouths(void *context, SDL_Renderer *renderer,
                                  const TvTerrain *terrain, const TvFlightCamera *camera)
{
    const TvTunnelMouths *mouths = context;
    if (mouths->hidden) return 1;
    return tv_tunnel_scene_draw_mouths(mouths->active, mouths->others, mouths->count,
                                       renderer, terrain, camera);
}

int tv_update_weapon_targets(TvWeaponTarget *targets, const TvObjects *objects,
                             const TvFighter *fighters, const TvTank *tanks,
                             const TvTerrain *terrain, const TvModelScene *models,
                             int32_t cave_boss)
{
    size_t i;
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        const TvObjectDefinition *def = &objects->definitions[obj->definition];
        TvFighter scratch;
        const TvFighter *pose = tv_world_object_pose(terrain, objects, fighters, tanks, i, cave_boss, &scratch);
        targets[i].invulnerable = 0;
        if (obj->destroyed && obj->strength > 0) {
            const TvModel *wreck = tv_model_scene_wreck(models, obj->definition);
            if (!wreck) return 0;
            tv_weapon_target_bounds(&targets[i], wreck, def->logic);
        } else if (models && obj->strength > 0) {
            const TvModel *base = tv_model_scene_model(models, obj->definition);
            const TvModel *current = tv_model_scene_current(models, obj->definition);
            if (current && (current != targets[i].body_model || current != base))
                tv_weapon_target_bounds(&targets[i], current, def->logic);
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

int tv_check_gpu_terrain(SDL_Renderer *renderer, const TvTerrain *terrain,
                         const TvTerrainAtlas *atlas, SDL_Texture *sky,
                         const TvFlightCamera *spawn, const char *output)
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
                || !tv_flight_draw_view(renderer, terrain, atlas, sky, NULL, &objects, NULL, NULL,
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

/* Refreshes the smoothed heights after a check overwrote the raw ones. */
static int refresh_check_terrain(TvTerrain *terrain, int smooth)
{
    if (!smooth) return 1;
    free(terrain->smooth_heights);
    terrain->smooth_heights = NULL;
    terrain->smooth_enabled = 0;
    return tv_terrain_smooth(terrain);
}

int tv_check_surface_portal(SDL_Renderer *renderer, TvTerrain *terrain, const TvTerrainAtlas *atlas,
                            SDL_Texture *sky, TvTunnelFlight *tunnel, int gpu_terrain)
{
    TvObjects objects = {0};
    TvPickups pickups = {0};
    TvEnemyShots shots = {0};
    TvTunnelMouths mouths = {tunnel, NULL, 0, 0};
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
        if (gpu_terrain && !tv_upload_gpu_terrain(tv_gpu_scene_get(renderer), terrain, atlas)) goto done;
        if (!tv_flight_draw_view(renderer, terrain, atlas, sky, NULL, &objects, NULL, NULL, &pickups,
                               &eye, NULL, NULL, &shots, 0, &eye, NULL, 0, TV_SPACE_SURFACE, -1,
                               tv_draw_surface_tunnel_mouths, &mouths, NULL, NULL, gpu_terrain)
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
        if (!tv_flight_draw_view(renderer, terrain, atlas, sky, NULL, &objects, NULL, NULL, &pickups,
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
        pose = tv_world_object_pose(terrain, &boss, NULL, NULL, 0, 0, &scratch);
        if (!pose || !tv_update_weapon_targets(&target, &boss, NULL, NULL, terrain, NULL, 0)
            || fabs(pose->y - tv_cave_ceiling(terrain, 0, 0)) > 1e-9
            || fabs(target.y - pose->y) > 1e-9
            || !tv_update_weapon_targets(&target, &boss, NULL, NULL, terrain, NULL, -1)
            || fabs(target.y - tv_terrain_height(terrain, 0, 0)) > 1e-9) {
            fprintf(stderr, "Cave boss render and target heights disagree\n"); goto done;
        }
        def.logic = 34;
        pose = tv_world_object_pose(terrain, &boss, NULL, NULL, 0, 0, &scratch);
        if (!pose || fabs(pose->y - tv_cave_ceiling(terrain, 0, 0)) > 1e-9
            || fabs(pose->pitch + 3.141592653589793) > 1e-9) {
            fprintf(stderr, "Cave logic 34 ceiling hitzone orientation mismatch\n"); goto done;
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

int tv_check_surface_models(SDL_Renderer *renderer, const TvTerrain *source,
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
    TvTerrainAtlas atlas;
    memset(&atlas, 0, sizeof(atlas));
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
        int added = tv_flight_surface_item_add(&items, &count, &capacity, &camera, .5, .5, 2, 0, 1, 5);
        size_t expected = camera.gpu ? 1 : 25;
        if (added && count == expected)
            added = tv_flight_surface_item_add(&items, &count, &capacity, &camera, 8, .5, 1, 0, 1, 5);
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
    /* The background as a single-split atlas: one marker texture of one
       column x one fog row of plain 64-texel cells, exactly what the view
       and the GPU upload expect of an atlas. */
    tv_flight_atlas_from_texture(&atlas, background, 1, 1, TV_TILE_SIZE);
    if (!atlas.splits) goto done;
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
            && !tv_upload_gpu_terrain(tv_gpu_scene_get(renderer), terrain, &atlas)) goto done;
        pose = (TvFighter){.enabled = 1, .x = ship.x, .y = ship.y, .z = ship.z,
                           .yaw = ship.yaw};
        if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)) goto done;
        if (kind) {
            if (!tv_model_scene_draw_flight_object(models, renderer, terrain, &single, 0, &eye, &pose))
                goto done;
        } else if (!tv_model_scene_draw_player(models, renderer, terrain, &ship, &eye)) goto done;
        if (!tv_render_read_rgba(renderer, NULL, reference, width * 4)
            || !tv_flight_draw_view(renderer, terrain, &atlas, background, models, &empty,
                NULL, NULL, &pickups, &ship, NULL, NULL, &shots, 0, &eye, NULL, 0, TV_SPACE_SURFACE, -1, NULL, NULL, NULL, NULL, gpu_terrain)
            || !tv_render_read_rgba(renderer, NULL, background_pixels, width * 4)
            || !tv_flight_draw_view(renderer, terrain, &atlas, background, models, kind ? &single : &empty,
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