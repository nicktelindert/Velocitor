#include "flight.h"
#include "audio.h"
#include "hud.h"
#include "mission.h"
#include "notice.h"
#include "model_render.h"
#include "objects.h"
#include "terrain.h"
#include "tank.h"
#include "text_resource.h"
#include "weapon.h"
#include "effects.h"
#include "tunnel_flight.h"
#include "pickup.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 1024, HEIGHT = 768, RANGE = TV_FLIGHT_TERRAIN_RADIUS };

typedef struct {
    TvFighterShot *shots;
    size_t count;
} ShotList;

static int add_shot(ShotList *list, const TvFighter *fighter, TvTank *tank,
                    const TvObjectDefinition *def)
{
    size_t i;
    TvFighterShot *next;
    for (i = 0; i < list->count; ++i) {
        if (!list->shots[i].active) {
            if (tank) tv_tank_shot_init(&list->shots[i], tank, def);
            else tv_fighter_shot_init(&list->shots[i], fighter, def);
            return 1;
        }
    }
    if (list->count == SIZE_MAX / sizeof(*next)) {
        fprintf(stderr, "Too many fighter projectiles\n");
        return 0;
    }
    next = realloc(list->shots, (list->count + 1) * sizeof(*next));
    if (!next) {
        fprintf(stderr, "Cannot allocate fighter projectile\n");
        return 0;
    }
    list->shots = next;
    if (tank) tv_tank_shot_init(&list->shots[list->count], tank, def);
    else tv_fighter_shot_init(&list->shots[list->count], fighter, def);
    ++list->count;
    return 1;
}

static int step_fighters(TvFighter *fighters, TvTank *tanks, const TvObjects *objects,
                         const TvTerrain *terrain, const TvFlightCamera *camera,
                         double player_speed, ShotList *shots, TvPlayerHealth *health,
                         TvAudio *audio, double dt)
{
    size_t i;
    tv_player_health_step(health, dt);
    for (i = 0; i < shots->count; ++i) {
        TvFighterShot *shot = &shots->shots[i];
        int hit = tv_fighter_shot_step_player(shot, terrain, camera, health, dt);
        if (shot->proximity_pending) {
            if (audio) tv_audio_play_projectile(audio, shot->type, shot->x, shot->z, camera);
            shot->proximity_pending = 0;
        }
        if (hit) {
            printf("Hit! Shields: %.1f%%\n", health->shields * 100.0 / 65535.0);
            if (audio) tv_audio_play_hit(audio);
        }
    }
    for (i = 0; i < objects->object_count; ++i) {
        const TvObjectDefinition *def = &objects->definitions[objects->objects[i].definition];
        if (fighters && tv_fighter_step(&fighters[i], def, i, terrain, camera, dt)
            && !add_shot(shots, &fighters[i], NULL, def)) return 0;
        if (tanks && tv_tank_step(&tanks[i], def, camera, player_speed, dt)
            && !add_shot(shots, NULL, &tanks[i], def)) return 0;
    }
    return 1;
}

static int draw_shot(SDL_Renderer *renderer, const TvTerrain *terrain,
                     const TvFlightCamera *camera, const TvFighterShot *shot)
{
    double dx = shot->x - camera->x, dz = shot->z - camera->z;
    double x, z, right_x = cos(camera->yaw) * 0.035, right_z = -sin(camera->yaw) * 0.035;
    int color_index = shot->type == 0 ? 223 : 148;
    SDL_Color color = {terrain->palette[color_index * 3], terrain->palette[color_index * 3 + 1],
                       terrain->palette[color_index * 3 + 2], 255};
    TvFlightVertex points[4];
    dx -= floor((dx + 128.0) / 256.0) * 256.0;
    dz -= floor((dz + 128.0) / 256.0) * 256.0;
    x = camera->x + dx; z = camera->z + dz;
    points[0] = (TvFlightVertex){x - right_x, shot->y - 0.035, z - right_z, 0, 0};
    points[1] = (TvFlightVertex){x + right_x, shot->y - 0.035, z + right_z, 0, 0};
    points[2] = (TvFlightVertex){x + right_x, shot->y + 0.035, z + right_z, 0, 0};
    points[3] = (TvFlightVertex){x - right_x, shot->y + 0.035, z - right_z, 0, 0};
    return tv_flight_polygon(renderer, NULL, camera, points, 4, color);
}

static int spawn_drops(TvPickups *pickups, const TvPlayerWeapon *weapon,
                       const TvObjects *objects, const TvWeaponTarget *targets,
                       const double radii[3], const TvTerrain *terrain)
{
    size_t i;
    for (i = 0; i < weapon->impact_count; ++i) {
        const TvWeaponImpact *impact = &weapon->impacts[i];
        const TvObjectDefinition *def;
        const TvWeaponTarget *target;
        int type;
        if (!impact->destroyed || impact->destroyed_wreck) continue;
        def = &objects->definitions[objects->objects[impact->object_index].definition];
        target = &targets[impact->object_index];
        type = def->attributes[3];
        if (!tv_pickups_drop(pickups, def, target->x, target->y, target->z,
                             radii[type == 2 ? 0 : type == 6 ? 1 : 2],
                             terrain != NULL, terrain, (unsigned)rand() % 32768)) return 0;
    }
    return 1;
}

static SDL_Texture *indexed_texture(SDL_Renderer *renderer, const unsigned char *data,
                                    int size, const unsigned char *palette,
                                    const unsigned char *remap)
{
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture;
    int x, y;
    if (!surface) { fprintf(stderr, "Cannot create texture surface: %s\n", SDL_GetError()); return NULL; }
    for (y = 0; y < size; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (x = 0; x < size; ++x) {
            unsigned index = data[y * size + x];
            if (remap) index = remap[index];
            memcpy(row + 4 * x, palette + index * 3, 3);
            row[4 * x + 3] = 255;
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    if (!texture) { fprintf(stderr, "Cannot create texture: %s\n", SDL_GetError()); return NULL; }
    if (SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest)) {
        fprintf(stderr, "Cannot set texture filtering: %s\n", SDL_GetError());
        SDL_DestroyTexture(texture);
        return NULL;
    }
    return texture;
}

static SDL_Texture *terrain_atlas(SDL_Renderer *renderer, const TvTerrain *terrain, int fog_enabled)
{
    int width = 16 * TV_TILE_SIZE;
    int height = (int)((terrain->texture_count + 15) / 16) * TV_FOG_LEVELS * TV_TILE_SIZE;
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *texture;
    size_t i;
    int level, x, y;
    if (!surface) {
        fprintf(stderr, "Cannot create terrain atlas surface: %s\n", SDL_GetError());
        return NULL;
    }
    for (i = 0; i < terrain->texture_count; ++i) {
        for (level = 0; level < TV_FOG_LEVELS; ++level) {
            for (y = 0; y < TV_TILE_SIZE; ++y) {
                unsigned char *row = (unsigned char *)surface->pixels
                    + ((i / 16 * TV_FOG_LEVELS + level) * TV_TILE_SIZE + y) * surface->pitch
                    + (i % 16) * TV_TILE_SIZE * 4;
                for (x = 0; x < TV_TILE_SIZE; ++x) {
                    unsigned index = terrain->textures[i * TV_TILE_SIZE * TV_TILE_SIZE + y * TV_TILE_SIZE + x];
                    if (fog_enabled) index = terrain->fog[level * TV_PALETTE_SIZE + index];
                    memcpy(row + 4 * x, terrain->palette + index * 3, 3);
                    row[4 * x + 3] = 255;
                }
            }
        }
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    if (!texture) {
        fprintf(stderr, "Cannot create terrain atlas texture: %s\n", SDL_GetError());
        return NULL;
    }
    if (SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest)) {
        fprintf(stderr, "Cannot configure terrain atlas: %s\n", SDL_GetError());
        SDL_DestroyTexture(texture);
        return NULL;
    }
    return texture;
}

static int sky_load(const char *path, SDL_Renderer *renderer, TvTerrain *terrain, SDL_Texture **sky)
{
    TvPod pod = {0};
    TextFile level = {0};
    char name[33], line[128], sky_name[33] = {0}, palette_name[33] = {0};
    unsigned char pixels[4096], palette[768];
    const TvPodEntry *entry;
    int i, ok = 0;
    if (!tv_pod_read(path, &pod)) { fprintf(stderr, "Cannot open sky archive: %s\n", path); goto done; }
    if (!tv_read_text(path, &pod, "LEVELS\\ARTIC.LVL", &level)) goto done;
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
    *sky = indexed_texture(renderer, pixels, 64, palette, NULL);
    ok = *sky != NULL;
done:
    free(level.data);
    tv_pod_free(&pod);
    return ok;
}

static int draw_flight(SDL_Renderer *renderer, const TvTerrain *terrain,
                       SDL_Texture *textures, SDL_Texture *sky,
                       TvModelScene *models, const TvObjects *objects,
                       TvModelScene *pickup_models, const TvObjects *pickup_objects,
                       const TvPickups *pickups, const TvFlightCamera *player,
                       const TvFighter *fighters, const TvTank *tanks,
                       const ShotList *shots, int third_person)
{
    const size_t tile_count = (2 * RANGE + 1) * (2 * RANGE + 1);
    TvFlightCamera view = third_person ? tv_flight_chase_camera(player) : *player;
    const TvFlightCamera *camera = &view;
    TvFlightDrawItem *items;
    TvFlightBatch batch;
    size_t count = 0, i;
    int x, z, ok = 0;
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
    if (!tv_flight_batch_init(&batch, renderer, textures)) return 0;
    for (sy = sky_top; sy <= sky_bottom; ++sy) {
        for (sx = sky_left; sx <= sky_right; ++sx) {
            SDL_Rect sky_rect = {sx * sky_width - sky_offset,
                                 sy * height + sky_vertical_offset, sky_width, height};
            SDL_Point center = {width / 2 - sky_rect.x, height / 2 - sky_rect.y};
            if (SDL_RenderCopyEx(renderer, sky, NULL, &sky_rect,
                                 camera->roll * 180.0 / 3.141592653589793,
                                 &center, SDL_FLIP_NONE) != 0) {
                fprintf(stderr, "Cannot draw sky: %s\n", SDL_GetError()); return 0;
            }
        }
    }
    if (objects->object_count > SIZE_MAX / sizeof(*items) - tile_count - 1
        || shots->count > SIZE_MAX / sizeof(*items) - tile_count - 1 - objects->object_count
        || pickups->count > SIZE_MAX / sizeof(*items) - tile_count - 1 - objects->object_count - shots->count) {
        fprintf(stderr, "Too many objects to render\n");
        return 0;
    }
    items = malloc((tile_count + objects->object_count + shots->count + pickups->count + 1) * sizeof(*items));
    if (!items) {
        fprintf(stderr, "Cannot allocate flight draw order\n");
        return 0;
    }
    for (z = (int)floor(camera->z) - RANGE; z <= (int)floor(camera->z) + RANGE; ++z) {
        for (x = (int)floor(camera->x) - RANGE; x <= (int)floor(camera->x) + RANGE; ++x) {
            double dx = x + 0.5 - camera->x, dz = z + 0.5 - camera->z;
            items[count++] = (TvFlightDrawItem){dx * dx + dz * dz, x, z, 0, 0};
        }
    }
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        const TvObjectDefinition *def = &objects->definitions[obj->definition];
        double dx = tv_world_offset_to_map(obj->x, def->offset_x) - camera->x;
        double dz = tv_world_offset_to_map(obj->z, def->offset_z) - camera->z;
        int tile_x, tile_z;
        if (fighters && fighters[i].enabled) {
            dx = fighters[i].x - camera->x;
            dz = fighters[i].z - camera->z;
        } else if (tanks && tanks[i].pose.enabled) {
            dx = tanks[i].pose.x - camera->x;
            dz = tanks[i].pose.z - camera->z;
        }
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        tile_x = (int)floor(camera->x + dx);
        tile_z = (int)floor(camera->z + dz);
        if (!obj->strength || !tv_flight_tile_in_window(camera, tile_x, tile_z)) continue;
        dx = tile_x + 0.5 - camera->x;
        dz = tile_z + 0.5 - camera->z;
        items[count++] = (TvFlightDrawItem){dx * dx + dz * dz, 0, 0, i, 1};
    }
    for (i = 0; i < shots->count; ++i) {
        const TvFighterShot *shot = &shots->shots[i];
        double dx, dz;
        int tile_x, tile_z;
        if (!shot->active) continue;
        dx = shot->x - camera->x; dz = shot->z - camera->z;
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        tile_x = (int)floor(camera->x + dx); tile_z = (int)floor(camera->z + dz);
        if (!tv_flight_tile_in_window(camera, tile_x, tile_z)) continue;
        dx = tile_x + 0.5 - camera->x; dz = tile_z + 0.5 - camera->z;
        items[count++] = (TvFlightDrawItem){dx * dx + dz * dz, 0, 0, i, 2};
    }
    for (i = 0; i < pickups->count; ++i) {
        const TvPickup *p = &pickups->items[i];
        double dx, dz;
        int tile_x, tile_z;
        if (!p->active) continue;
        dx = p->x - camera->x; dz = p->z - camera->z;
        dx -= floor((dx + 128.0) / 256.0) * 256.0;
        dz -= floor((dz + 128.0) / 256.0) * 256.0;
        tile_x = (int)floor(camera->x + dx); tile_z = (int)floor(camera->z + dz);
        if (!tv_flight_tile_in_window(camera, tile_x, tile_z)) continue;
        dx = tile_x + 0.5 - camera->x; dz = tile_z + 0.5 - camera->z;
        items[count++] = (TvFlightDrawItem){dx * dx + dz * dz, 0, 0, i, 4};
    }
    if (third_person == 1) {
        double dx = player->x - camera->x, dz = player->z - camera->z;
        items[count++] = (TvFlightDrawItem){dx * dx + dz * dz, 0, 0, 0, 3};
    }
    tv_flight_sort_items(items, count);
    for (i = 0; i < count; ++i) {
        int x0 = items[i].x, z0 = items[i].z;
        if (items[i].is_object == 1) {
            const TvFighter *pose = fighters && fighters[items[i].object_index].enabled
                                  ? &fighters[items[i].object_index]
                                  : tanks ? &tanks[items[i].object_index].pose : NULL;
            if (!tv_model_scene_flight_object_visible(models, terrain, objects,
                                                       items[i].object_index, camera, pose)) continue;
        }
        if (items[i].is_object && !tv_flight_batch_flush(&batch)) goto done;
        if (items[i].is_object == 4) {
            const TvPickup *p = &pickups->items[items[i].object_index];
            TvFighter pose = {.enabled = 1, .x = p->x, .y = p->y, .z = p->z,
                              .yaw = camera->yaw, .pitch = camera->pitch};
            size_t index = p->type == 2 ? 0 : p->type == 6 ? 1 : 2;
            if (!tv_model_scene_draw_flight_object(pickup_models, renderer, terrain,
                                                    pickup_objects, index, camera, &pose)) goto done;
            continue;
        }
        if (items[i].is_object == 3) {
            if (!tv_model_scene_draw_player(models, renderer, terrain, player, camera)) goto done;
            continue;
        }
        if (items[i].is_object == 2) {
            if (!draw_shot(renderer, terrain, camera, &shots->shots[items[i].object_index])) goto done;
            continue;
        }
        if (items[i].is_object == 1) {
            const TvFighter *pose = fighters && fighters[items[i].object_index].enabled
                                  ? &fighters[items[i].object_index]
                                  : tanks ? &tanks[items[i].object_index].pose : NULL;
            if (!tv_model_scene_draw_flight_object(models, renderer, terrain, objects,
                                                   items[i].object_index, camera, pose)) goto done;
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
        if (!tv_flight_fog_atlas_polygon(&batch, tex, camera, t1)
            || !tv_flight_fog_atlas_polygon(&batch, tex, camera, t2)) goto done;
    }
    if (!tv_flight_batch_flush(&batch)) goto done;
    ok = 1;
done:
    free(items);
    return ok;
}

static int draw_shields(SDL_Renderer *renderer, const TvPlayerHealth *health)
{
    SDL_Rect background = {20, 20, 204, 16}, fill = {22, 22, 200 * health->shields / 65535, 12};
    if (SDL_SetRenderDrawColor(renderer, 25, 25, 25, 255)
        || SDL_RenderFillRect(renderer, &background)
        || SDL_SetRenderDrawColor(renderer, 30, 200, 80, 255)
        || SDL_RenderFillRect(renderer, &fill)) {
        fprintf(stderr, "Cannot draw shields: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}

static int draw_player_projectiles(SDL_Renderer *renderer, TvModelScene *models,
                                   const TvTerrain *terrain, const TvFlightCamera *view,
                                   const TvPlayerWeapon *weapon)
{
    size_t i;
    for (i = 0; i < TV_PLAYER_SHOT_LIMIT; ++i) {
        const TvPlayerShot *p = &weapon->shots[i];
        if (!p->active) continue;
        if (p->ion) {
            if (!tv_model_scene_draw_ion(models, renderer, terrain, view, p->x, p->y, p->z))
                return 0;
        } else if (!tv_model_scene_draw_plasma(models, renderer, terrain, view,
                                               p->x, p->y, p->z, p->yaw, p->pitch, p->roll))
            return 0;
    }
    return 1;
}

static int draw_player_sight(SDL_Renderer *renderer, const TvFlightCamera *player,
                             int third_person, const TvModel *sight,
                             const unsigned char palette[768], int sight_enabled, double time)
{
    TvFlightCamera view = third_person ? tv_flight_chase_camera(player) : *player;
    double cy = cos(player->yaw), sy = sin(player->yaw);
    double cp = cos(player->pitch), sp = sin(player->pitch);
    double cr = cos(player->roll), sr = sin(player->roll);
    size_t i, k;
    if (!sight_enabled) return 1;
    {
        unsigned phase = ((unsigned)(time * 20.0) + 20) % 62;
        unsigned index = 32 + (phase <= 31 ? phase : 62 - phase);
        SDL_Color color = {palette[index * 3], palette[index * 3 + 1], palette[index * 3 + 2], 255};
        for (i = 0; i < sight->face_count; ++i) {
            const TvModelFace *face = &sight->faces[i];
            TvFlightVertex points[8];
            for (k = 0; k < face->corner_count; ++k) {
                const TvModelVertex *v = &sight->vertices[face->corners[k].vertex];
                double x = (double)v->x / sight->scale / 16.0;
                double y = (double)v->y / sight->scale / 16.0;
                double z = (double)v->z / sight->scale / 16.0;
                double rx = x * cr - y * sr, ry = x * sr + y * cr;
                double py = ry * cp + z * sp, pz = z * cp - ry * sp;
                points[k] = (TvFlightVertex){player->x + rx * cy + pz * sy,
                    player->y + py, player->z - rx * sy + pz * cy, 0, 0};
            }
            if (!tv_flight_polygon(renderer, NULL, &view, points, face->corner_count, color))
                return 0;
        }
    }
    return 1;
}

static int draw_player_weapon(SDL_Renderer *renderer, TvModelScene *models, const TvTerrain *terrain,
                              const TvFlightCamera *player, int third_person,
                              const TvPlayerWeapon *weapon, const TvModel *sight,
                              const unsigned char palette[768], int sight_enabled, double time)
{
    TvFlightCamera view = third_person ? tv_flight_chase_camera(player) : *player;
    return draw_player_projectiles(renderer, models, terrain, &view, weapon)
        && draw_player_sight(renderer, player, third_person, sight, palette, sight_enabled, time);
}

typedef struct {
    const TvTerrain *terrain;
    TvModelScene *models, *pickup_models, *enemy_models;
    const TvObjects *pickup_objects, *enemies;
    const TvPickups *pickups;
    const TvFighter *fighters;
    const ShotList *shots;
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
                scene->pickup_objects, p->type == 2 ? 0 : p->type == 6 ? 1 : 2, slice, &pose)) return 0;
    }
    for (n = 0; n < scene->enemies->object_count; ++n)
        if (scene->fighters[n].enabled && fabs(scene->fighters[n].z - scene->player->z) < 5
            && !tv_model_scene_draw_flight_object(scene->enemy_models, renderer, scene->terrain,
                scene->enemies, n, slice, &scene->fighters[n])) return 0;
    for (n = 0; n < scene->shots->count; ++n)
        if (scene->shots->shots[n].active
            && !draw_shot(renderer, scene->terrain, slice, &scene->shots->shots[n])) return 0;
    return tv_effects_draw(scene->effects, renderer, slice)
        && (!scene->third_person || tv_model_scene_draw_player(scene->models, renderer, scene->terrain,
                                                               scene->player, slice))
        && draw_player_projectiles(renderer, scene->models, scene->terrain, slice, scene->weapon);
}

static int update_weapon_targets(TvWeaponTarget *targets, const TvObjects *objects,
                                 const TvFighter *fighters, const TvTank *tanks,
                                 const TvTerrain *terrain, const TvModelScene *models)
{
    size_t i;
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        const TvObjectDefinition *def = &objects->definitions[obj->definition];
        const TvFighter *pose = fighters && fighters[i].enabled ? &fighters[i]
                              : tanks && tanks[i].pose.enabled ? &tanks[i].pose : NULL;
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

int main(int argc, char **argv)
{
    const char *path = "TV/CDROM.POD", *output = NULL;
    char *startup_path = NULL;
    int check = 0, check_audio = 0, check_tunnel = 0, tunnel_frames = 0, entry_frames = 0;
    int test_mode = 0, check_pickups = 0, check_afterburner = 0, afterburner_frames = 0;
    int pickup_check_stage = 0;
    int check_performance = 0, performance_frames = 0;
    int output_width = WIDTH, output_height = HEIGHT, check_widescreen = 0, check_fullscreen = 0;
    Uint64 performance_start = 0;
    Uint64 performance_scene = 0, performance_mouth = 0, performance_overlay = 0, performance_present = 0;
    unsigned fps = 0, fps_frames = 0;
    int fighter_ai = 1, tank_ai = 1, show_hud = 1;
    int third_person = 0, no_sound = 0, no_music = 0;
    int fog_enabled = 1, i, running = 1, ok = 0;
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvMission mission = {0};
    TvObjects objects = {0};
    TvFlightCamera camera;
    TvFlightControls flight_controls = {0};
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    int software_check = 0;
    SDL_Texture *textures = NULL, *sky = NULL;
    TvModelScene *models = NULL;
    TvModelScene *tunnel_models = NULL;
    TvModelScene *pickup_models = NULL;
    TvObjectDefinition pickup_defs[3] = {{.model = "POWERANT.BIN"}, {.model = "POWERSHE.BIN"},
                                         {.model = "POWERZAP.BIN"}};
    TvObject pickup_objects[3] = {{.definition = 0, .strength = 1}, {.definition = 1, .strength = 1},
                                  {.definition = 2, .strength = 1}};
    TvObjects pickup_object_list = {.definitions = pickup_defs, .definition_count = 3,
                                    .objects = pickup_objects, .object_count = 3};
    TvPickups tunnel_pickups = {0}, surface_pickups = {0};
    double pickup_radii[3] = {0};
    TvObjects tunnel_objects = {0};
    TvFighter *tunnel_fighters = NULL;
    TvWeaponTarget *tunnel_targets = NULL;
    TvNotice *notice = NULL;
    TvAudio *audio = NULL;
    TvEffects *effects = NULL;
    TvFighter *fighters = NULL;
    TvTank *tanks = NULL;
    ShotList shots = {0};
    TvPlayerHealth health = {.shields = 65535};
    TvAfterburner afterburner = {0};
    TvRoute route = {0};
    TvTunnelFlight tunnel = {0};
    TvPlayerWeapon weapon = {0};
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
    Uint64 last, fps_start;
    if (!terrain) { fprintf(stderr, "Cannot allocate terrain\n"); return 1; }
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--test-mode")) test_mode = health.invulnerable = 1;
#ifdef TV_FLIGHT_CHECK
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
        else if (!strcmp(argv[i], "--fighter-ai")) fighter_ai = 1;
        else if (!strcmp(argv[i], "--tank-ai")) tank_ai = 1;
        else if (!strcmp(argv[i], "--third-person")) third_person = 1;
        else if (!strcmp(argv[i], "--hud")) show_hud = 1;
        else if (!strcmp(argv[i], "--no-fog")) fog_enabled = 0;
        else if (!strcmp(argv[i], "--no-sound")) no_sound = 1;
        else if (!strcmp(argv[i], "--no-music")) no_music = 1;
        else if (!strcmp(argv[i], "--pod") && i + 1 < argc) path = argv[++i];
        else if (!strcmp(argv[i], "--output") && i + 1 < argc) output = argv[++i];
#endif
        else { fprintf(stderr, "Usage: %s [--test-mode]\n", argv[0]); goto done; }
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
    if (health.invulnerable) puts("Test mode enabled: player damage disabled.");
    {
        const char *slash = strrchr(path, '/');
        size_t directory = slash ? (size_t)(slash - path + 1) : 0;
        startup_path = malloc(directory + sizeof("STARTUP.POD"));
        if (!startup_path) { fprintf(stderr, "Cannot allocate startup archive path\n"); goto done; }
        memcpy(startup_path, path, directory);
        memcpy(startup_path + directory, "STARTUP.POD", sizeof("STARTUP.POD"));
    }
    if (!tv_terrain_load(path, terrain) || !tv_mission_load(path, "ARTIC.LVL", &mission)
        || !tv_objects_load(path, "ARTIC.LVL", &objects)
        || !tv_objects_validate_targets(&objects, &mission)) goto done;
    if (fog_enabled && !tv_terrain_load_fog(path, "ARTIC.LVL", terrain)) goto done;
    camera = tv_flight_spawn(&mission, terrain);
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
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SDL init: %s\n", SDL_GetError()); goto done; }
    if (!no_sound && ((!check && !output) || check_audio)) {
        audio = tv_audio_load(startup_path);
        if (!audio) goto done;
        if (!no_music && !tv_audio_start_music(audio, path, "ARTIC.LVL")) goto done;
    }
    window = SDL_CreateWindow("Velocitor - Arctic flight experiment", SDL_WINDOWPOS_CENTERED,
                              SDL_WINDOWPOS_CENTERED, output_width, output_height,
                              !check_fullscreen && (check || check_tunnel || check_afterburner || check_performance || check_widescreen || output)
                              ? SDL_WINDOW_HIDDEN : SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window) { fprintf(stderr, "Cannot create window: %s\n", SDL_GetError()); goto done; }
    {
#ifdef TV_FLIGHT_CHECK
        software_check = strcmp(SDL_GetCurrentVideoDriver(), "dummy") == 0;
#endif
        if (!SDL_SetHintWithPriority("SDL_GPU_DRIVER", "vulkan", SDL_HINT_OVERRIDE)
            || !SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, software_check ? "software" : "gpu",
                                        SDL_HINT_OVERRIDE)) {
            fprintf(stderr, "Cannot select Vulkan renderer: %s\n", SDL_GetError()); goto done;
        }
        renderer = SDL_CreateRenderer(window, -1, software_check ? SDL_RENDERER_SOFTWARE : SDL_RENDERER_ACCELERATED);
        if (!renderer) {
            fprintf(stderr, "Cannot create %s renderer: %s\n",
                    software_check ? "test software" : "Vulkan GPU", SDL_GetError()); goto done;
        }
    }
    if (SDL_GetRendererOutputSize(renderer, &camera.width, &camera.height)) {
        fprintf(stderr, "Cannot read drawable size: %s\n", SDL_GetError()); goto done;
    }
    {
        SDL_RendererInfo info;
        if (SDL_GetRendererInfo(renderer, &info) != 0) {
            fprintf(stderr, "Cannot inspect renderer: %s\n", SDL_GetError()); goto done;
        }
        if (!software_check && (!(info.flags & SDL_RENDERER_ACCELERATED) || strcmp(info.name, "gpu") != 0)) {
            fprintf(stderr, "Vulkan GPU renderer unavailable (selected %s)\n", info.name); goto done;
        }
        printf("Renderer: %s (%s)\n", info.name,
               info.flags & SDL_RENDERER_ACCELERATED ? "Vulkan" : "software");
    }
    if (!sky_load(path, renderer, terrain, &sky)) goto done;
    if (!tv_tunnel_flight_load(&tunnel, path, renderer, terrain)) goto done;
    if (!tv_pickups_load(path, tunnel.portals.portals[0].level, &tunnel_pickups)) goto done;
    if (!tv_pickups_load(path, "ARTIC.LVL", &surface_pickups)) goto done;
    if (check_pickups && (tunnel_pickups.count != 2 || tunnel_pickups.items[0].type != 6
                          || tunnel_pickups.items[1].type != 2)) {
        fprintf(stderr, "Unexpected Arctic tunnel pickup data\n");
        goto done;
    }
    pickup_models = tv_model_scene_create(startup_path, renderer, terrain, &pickup_object_list);
    if (!pickup_models) goto done;
    {
        size_t n, v;
        for (n = 0; n < 3; ++n) {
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
        for (n = 0; n < tunnel_pickups.count; ++n)
            tunnel_pickups.items[n].radius = pickup_radii[tunnel_pickups.items[n].type == 2 ? 0 : tunnel_pickups.items[n].type == 6 ? 1 : 2];
        for (n = 0; n < surface_pickups.count; ++n)
            surface_pickups.items[n].radius = pickup_radii[surface_pickups.items[n].type == 2 ? 0 : surface_pickups.items[n].type == 6 ? 1 : 2];
    }
    if (!tv_objects_load(path, tunnel.portals.portals[0].level, &tunnel_objects)) goto done;
    tunnel_models = tv_model_scene_create(path, renderer, terrain, &tunnel_objects);
    if (!tunnel_models) goto done;
    if (tunnel_objects.object_count) {
        size_t n;
        tunnel_fighters = calloc(tunnel_objects.object_count, sizeof(*tunnel_fighters));
        tunnel_targets = calloc(tunnel_objects.object_count, sizeof(*tunnel_targets));
        if (!tunnel_fighters || !tunnel_targets) {
            fprintf(stderr, "Cannot allocate tunnel enemy state\n");
            goto done;
        }
        for (n = 0; n < tunnel_objects.object_count; ++n) {
            const TvObject *obj = &tunnel_objects.objects[n];
            const TvObjectDefinition *def = &tunnel_objects.definitions[obj->definition];
            const TvModel *model = tv_model_scene_model(tunnel_models, obj->definition);
            if (!model || model->scale <= 0) {
                fprintf(stderr, "Missing tunnel object model %zu\n", n);
                goto done;
            }
            tv_fighter_init_tunnel(&tunnel_fighters[n], obj, def);
            tv_weapon_target_bounds(&tunnel_targets[n], model, def->logic);
        }
    }
    effects = tv_effects_load(startup_path, renderer, terrain);
    if (!effects) goto done;
    textures = terrain_atlas(renderer, terrain, fog_enabled);
    if (!textures) goto done;
    models = tv_model_scene_create(path, renderer, terrain, &objects);
    if (!models) goto done;
    if (!tv_model_scene_load_plasma(models, startup_path, renderer, terrain)
        || !tv_model_scene_load_ion(models, startup_path, renderer, terrain)) goto done;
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
            if (def->logic != 10 || obj->strength <= 0) continue;
            model = tv_model_scene_model(models, obj->definition);
            if (!model || !tv_tank_init(&tanks[n], obj, def, terrain, model)) goto done;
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
        puts("Experimental tank firing enabled.");
    }
    notice = tv_notice_load(startup_path, renderer);
    if (!notice) goto done;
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
            if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || SDL_RenderClear(renderer)
                || !draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models,
                             &pickup_object_list, &surface_pickups, &sky_view, fighters, tanks, &shots, 0))
                goto done;
            for (corner = 0; corner < 4; ++corner) {
                unsigned char pixel[4];
                SDL_Rect point = {corner & 1 ? camera.width - 1 : 0,
                                  corner & 2 ? camera.height - 1 : 0, 1, 1};
                if (SDL_RenderReadPixels(renderer, &point, SDL_PIXELFORMAT_RGBA32, pixel, 4)
                    || !(pixel[0] || pixel[1] || pixel[2])) {
                    fprintf(stderr, "Full HD sky has an unrendered corner at roll %.3f: %s\n",
                            rolls[roll], SDL_GetError()); goto done;
                }
            }
        }
    }
    if (!models || (third_person && !tv_model_scene_load_player(models, startup_path, renderer, terrain))
        || !draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera, fighters, tanks, &shots, third_person)
        || (!check && !draw_player_weapon(renderer, models, terrain, &camera, third_person,
                                          &weapon, &sight, sight_palette, sight_enabled, sight_time))
        || (!check && (show_hud ? !tv_hud_draw(renderer, &hud_state)
                           : (fighters || tanks) && !draw_shields(renderer, &health)))
        || (!check && test_mode && !tv_hud_draw_fps(renderer, 0))) goto done;
    if (output) {
        SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, camera.width, camera.height, 32, SDL_PIXELFORMAT_RGBA32);
        if (!surface) { fprintf(stderr, "Cannot allocate screenshot: %s\n", SDL_GetError()); goto done; }
        if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, surface->pixels, surface->pitch)
            || SDL_SaveBMP(surface, output)) {
            fprintf(stderr, "Cannot save screenshot: %s\n", SDL_GetError()); SDL_FreeSurface(surface); goto done;
        }
        SDL_FreeSurface(surface);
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
        SDL_DisplayMode desktop;
        int width, height, display = SDL_GetWindowDisplayIndex(window);
        SDL_GetWindowSize(window, &width, &height);
        if (display < 0 || SDL_GetDesktopDisplayMode(display, &desktop)
            || (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP) != SDL_WINDOW_FULLSCREEN_DESKTOP
            || width != desktop.w || height != desktop.h || camera.width <= 0 || camera.height <= 0) {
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
        if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, before, WIDTH * 4)) {
            fprintf(stderr, "Cannot read first frame: %s\n", SDL_GetError()); goto done;
        }
        if (before[0] == 0 && before[1] == 0 && before[2] == 0) {
            fprintf(stderr, "Sky palette rendered black at the top of the frame\n"); goto done;
        }
        {
            size_t sight_pixels = 0, sight_color_pixels = 0;
            if (sight.face_count != 4
                || !draw_player_weapon(renderer, models, terrain, &camera, third_person,
                                       &weapon, &sight, sight_palette, 1, 0)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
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
                .active = 1, .yaw = camera.yaw, .pitch = camera.pitch, .roll = camera.roll
            };
            if (!draw_player_weapon(renderer, models, terrain, &camera, third_person,
                                    &test_weapon, &sight, sight_palette, 0, 0)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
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
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        {
            TvFlightCamera test_view = {.y = 10};
            int side;
            for (side = -1; side <= 1; side += 2) {
                double sx = 0, sy = 0, sxy = 0;
                size_t count = 0;
                if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255)
                    || SDL_RenderClear(renderer)
                    || !tv_model_scene_draw_plasma(models, renderer, terrain, &test_view,
                                                   side * 0.3, 9.83, 0.55, 0, 0, 0)
                    || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
                    fprintf(stderr, "Cannot test plasma orientation: %s\n", SDL_GetError()); goto done;
                }
                for (p = 0; p < WIDTH * HEIGHT; ++p) {
                    if (after[p * 4] || after[p * 4 + 1] || after[p * 4 + 2]) {
                        double px = (double)(p % WIDTH), py = (double)(p / WIDTH);
                        sx += px; sy += py; sxy += px * py; ++count;
                    }
                }
                if (count < 4 || side * (sxy / count - sx * sy / ((double)count * count)) <= 0.1) {
                    fprintf(stderr, "Plasma is not aligned with its forward path (side %d)\n", side); goto done;
                }
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        {
            TvFlightCamera test_view = {.y = 10};
            TvWeaponImpact impact = {.x = 0, .y = 10, .z = 2, .size = 0.4,
                                     .destroyed = 1, .type = TV_IMPACT_GROUND};
            size_t pixels = 0;
            if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || SDL_RenderClear(renderer)) {
                fprintf(stderr, "Cannot clear explosion test frame: %s\n", SDL_GetError()); goto done;
            }
            tv_effects_add(effects, &impact);
            tv_effects_step(effects, 0.45);
            if (!tv_effects_draw(effects, renderer, &test_view)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot render explosion test frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (after[p * 4] || after[p * 4 + 1] || after[p * 4 + 2]) ++pixels;
            if (pixels < 100) {
                fprintf(stderr, "Explosion not visible: %zu pixels\n", pixels); goto done;
            }
            tv_effects_step(effects, 2);
            if (SDL_RenderClear(renderer) || !tv_effects_draw(effects, renderer, &test_view)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot check explosion expiry: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (after[p * 4] || after[p * 4 + 1] || after[p * 4 + 2]) {
                    fprintf(stderr, "Explosion did not expire\n"); goto done;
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
            if (SDL_RenderClear(renderer)
                || !tv_model_scene_draw_flight_object(models, renderer, terrain, &objects,
                                                      object_index, &test_view, NULL)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, before, WIDTH * 4)
                || SDL_RenderClear(renderer)) {
                fprintf(stderr, "Cannot render intact building test: %s\n", SDL_GetError()); goto done;
            }
            obj->destroyed = 1;
            if (!tv_model_scene_draw_flight_object(models, renderer, terrain, &objects,
                                                   object_index, &test_view, NULL)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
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
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot restore building test frame: %s\n", SDL_GetError()); goto done;
            }
        }
        {
            TvFlightCamera rolled = camera;
            size_t sky_changed = 0;
            rolled.roll = 0.6;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &rolled,
                             fighters, tanks, &shots, third_person)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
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
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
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
            if (!tv_hud_draw(renderer, &hud_state)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read HUD test frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++hud_pixels;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)
                || !tv_hud_draw(renderer, &empty_state)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, before, WIDTH * 4)) {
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
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot restore HUD test frame: %s\n", SDL_GetError()); goto done;
            }
        }
        if (third_person) {
            size_t ship_pixels = 0;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, 2)) goto done;
            if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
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
                if (!step_fighters(fighters, tanks, &objects, terrain, &camera, speed, &shots, &health, audio, 1.0 / 60.0)) goto done;
            if (fighters[check_fighter].x == before_fighter.x
                && fighters[check_fighter].z == before_fighter.z) {
                fprintf(stderr, "Fighter simulation did not move the test aircraft\n"); goto done;
            }
        } else if (tank_ai) {
            size_t step, active = 0;
            double previous_yaw = tanks[check_tank].pose.yaw;
            for (step = 0; step < 90; ++step)
                if (!step_fighters(NULL, tanks, &objects, terrain, &camera, 0, &shots, &health, audio, 1.0 / 60.0)) goto done;
            for (step = 0; step < shots.count; ++step) active += shots.shots[step].active != 0;
            if (!active || tanks[check_tank].pose.yaw == previous_yaw) {
                fprintf(stderr, "Tank did not aim and fire in rendering test\n"); goto done;
            }
        } else tv_flight_advance(&camera, terrain, 1.0, 0.3, 0.0, TV_FLIGHT_START_SPEED);
        if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera, fighters, tanks, &shots, third_person)) goto done;
        if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
            fprintf(stderr, "Cannot read second frame: %s\n", SDL_GetError()); goto done;
        }
        for (p = 0; p < WIDTH * HEIGHT; ++p)
            if (memcmp(before + p * 4, after + p * 4, 4)) ++changed;
        printf("%s changed %zu pixels\n", fighters ? "Fighter movement" : tank_ai ? "Tank aiming" : "Flight movement", changed);
        if (changed < ((fighters || tank_ai) ? 20u : 10000u)) {
            fprintf(stderr, "Movement did not update the scene\n"); goto done;
        }
        if (fighters || tank_ai) {
            ShotList no_shots = {0};
            size_t active = 0, shot_pixels = 0;
            for (p = 0; p < shots.count; ++p) active += shots.shots[p].active != 0;
            if (!active) { fprintf(stderr, "Enemy did not fire an active projectile\n"); goto done; }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &no_shots, third_person)) goto done;
            if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, before, WIDTH * 4)) {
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
    if (output) { ok = 1; goto done; }
    if (check_tunnel) {
        camera.x = tv_world_to_map(tunnel.portals.portals[0].entrance[0]);
        camera.z = tv_world_to_map(tunnel.portals.portals[0].entrance[2]);
        camera.y = tv_terrain_height(terrain, camera.x, camera.z) + 0.6;
        camera.yaw = camera.roll = 0;
        camera.pitch = -1.5707963267948966;
        speed = 0.5;
    }
    last = fps_start = SDL_GetPerformanceCounter();
    while (running) {
        SDL_Event event;
        const Uint8 *keys;
        Uint64 now = SDL_GetPerformanceCounter();
        double dt = (double)(now - last) / SDL_GetPerformanceFrequency();
        double fps_elapsed = (double)(now - fps_start) / SDL_GetPerformanceFrequency();
        last = now;
        if (fps_elapsed >= 1.0) {
            fps = (unsigned)(fps_frames / fps_elapsed + 0.5);
            fps_start = now;
            fps_frames = 0;
        }
        if (check_tunnel || check_afterburner || check_performance) dt = 1.0 / 60.0;
        if (dt > 0.1) dt = 0.1;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT || (event.type == SDL_KEYDOWN
                && (event.key.keysym.sym == SDLK_ESCAPE || event.key.keysym.sym == SDLK_q))) running = 0;
            if (event.type == SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym == SDLK_c) {
                if (!third_person && !tv_model_scene_load_player(models, startup_path, renderer, terrain)) goto done;
                third_person = !third_person;
            }
            if (event.type == SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym == SDLK_x)
                sight_enabled = !sight_enabled;
            if (event.type == SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym == SDLK_1)
                weapon.selected_ion = 0;
            if (event.type == SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym == SDLK_2
                && weapon.ion_ammo > 0) weapon.selected_ion = 1;
            if (show_hud && !tunnel.active && event.type == SDL_KEYDOWN && !event.key.repeat
                && event.key.keysym.sym == SDLK_n && mission.waypoint_count > 1) {
                tv_route_next(&route, &mission);
            }
        }
        if (!running) break;
        if (SDL_GetRendererOutputSize(renderer, &camera.width, &camera.height)) {
            fprintf(stderr, "Cannot update drawable size: %s\n", SDL_GetError()); goto done;
        }
        keys = SDL_GetKeyboardState(NULL);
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
                weapon.selected_ion = 1;
                ++pickup_check_stage;
            }
        }
        speed = tv_flight_adjust_speed(speed,
                (int)keys[SDL_SCANCODE_W] - (int)keys[SDL_SCANCODE_S], dt);
        {
            int was_active = afterburner.active;
            actual_speed = tv_afterburner_step(&afterburner, speed,
                            (check_afterburner && afterburner.fuel > 0)
                            || keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT], health.shields > 0, dt);
            if (audio && was_active != afterburner.active) tv_audio_afterburner(audio, afterburner.active);
            if (was_active && !afterburner.active && !afterburner.fuel) weapon.selected_ion = 0;
        }
        {
            TvFlightCamera previous = camera;
            int was_tunnel = tunnel.active;
            double turn = (int)keys[SDL_SCANCODE_RIGHT] - (int)keys[SDL_SCANCODE_LEFT];
            double pitch = (int)keys[SDL_SCANCODE_DOWN] - (int)keys[SDL_SCANCODE_UP];
            if (tunnel.active) {
                if (tv_tunnel_advance(&tunnel, terrain, &camera, &flight_controls, dt, turn, pitch, actual_speed)) {
                    tv_route_exit_tunnel(&route, &mission);
                    tv_weapon_clear_projectiles(&weapon);
                    shots.count = 0;
                    tv_effects_clear(effects);
                }
                if (tv_tunnel_player_damage(&tunnel, &health) && audio) tv_audio_play_scrape(audio);
            } else {
                double clearance = tv_tunnel_surface_clearance(&tunnel, terrain, &camera);
                tv_flight_controlled_advance_surface(&camera, &flight_controls, terrain, clearance,
                                                     dt, turn, pitch, actual_speed);
                if (tv_tunnel_try_enter(&tunnel, terrain, &previous, &camera)) {
                    if (!tv_route_enter_tunnel(&route, &mission, tunnel.portals.portals[0].level)) goto done;
                    tv_weapon_clear_projectiles(&weapon);
                    shots.count = 0;
                    tv_effects_clear(effects);
                    flight_controls = (TvFlightControls){0};
                }
            }
            if (was_tunnel == tunnel.active) {
                TvPickups *pickups = tunnel.active ? &tunnel_pickups : &surface_pickups;
                int collected;
                while ((collected = tv_pickups_collect_path(pickups, &previous, &camera, !tunnel.active,
                                                             &health, &weapon, &afterburner)) > 0) {
                    route.notice = collected == 7 ? TV_ROUTE_SHIELD_RESTORE
                                 : collected == 3 ? TV_ROUTE_ION : TV_ROUTE_AFTERBURNER;
                    route.notice_time = 1;
                    if (audio) tv_audio_play_pickup(audio);
                }
                if (collected < 0) goto done;
            }
        }
        sight_time += dt;
        accumulator += dt;
        while (accumulator >= 1.0 / 60.0) {
            size_t impact;
            if (tunnel.active) {
                size_t n;
                tv_player_health_step(&health, 1.0 / 60.0);
                {
                    int ion = weapon.selected_ion;
                    if (tv_weapon_fire(&weapon, &camera, actual_speed, !afterburner.active && (check_tunnel || keys[SDL_SCANCODE_SPACE]),
                                       health.shields > 0, 1.0 / 60.0) && audio) {
                        if (ion) tv_audio_play_ion_shot(audio);
                        else tv_audio_play_player_shot(audio);
                    }
                }
                for (n = 0; n < tunnel_objects.object_count; ++n) {
                    TvFighter *fighter = &tunnel_fighters[n];
                    const TvObject *obj = &tunnel_objects.objects[n];
                    const TvObjectDefinition *def = &tunnel_objects.definitions[obj->definition];
                    if (fighter->enabled && tv_fighter_step_tunnel(fighter, def, &camera, 1.0 / 60.0)
                        && !add_shot(&shots, fighter, NULL, def)) goto done;
                    if (fighter->enabled) {
                        TvFlightCamera pose = {.x = fighter->x, .y = fighter->y, .z = fighter->z};
                        tv_tunnel_constrain_position(&tunnel, &pose);
                        fighter->x = pose.x; fighter->y = pose.y; fighter->z = pose.z;
                    }
                    tunnel_targets[n].x = fighter->x;
                    tunnel_targets[n].y = fighter->y;
                    tunnel_targets[n].z = fighter->z;
                    tunnel_targets[n].yaw = fighter->yaw;
                    tunnel_targets[n].pitch = fighter->pitch;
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
                if (tv_weapon_step_collide(&weapon, &tunnel_objects, tunnel_fighters, NULL, tunnel_targets,
                                           NULL, 1.0 / 60.0, tunnel_shot_collision, &tunnel) && audio)
                    tv_audio_play_hit(audio);
                if (!spawn_drops(&tunnel_pickups, &weapon, &tunnel_objects, tunnel_targets, pickup_radii, NULL)) goto done;
                for (n = 0; n < TV_PLAYER_SHOT_LIMIT; ++n)
                    if (weapon.shots[n].active
                        && !tv_tunnel_contains(&tunnel, weapon.shots[n].x, weapon.shots[n].y, weapon.shots[n].z))
                        weapon.shots[n].active = 0;
                tv_effects_step(effects, 1.0 / 60.0);
                for (n = 0; n < weapon.impact_count; ++n)
                    tv_effects_add(effects, &weapon.impacts[n]);
                tv_route_step(&route, &mission, &objects, &camera, 1.0 / 60.0);
                accumulator -= 1.0 / 60.0;
                continue;
            }
            {
                int ion = weapon.selected_ion;
                if (tv_weapon_fire(&weapon, &camera, actual_speed, !afterburner.active && keys[SDL_SCANCODE_SPACE],
                                   health.shields > 0, 1.0 / 60.0) && audio) {
                    if (ion) tv_audio_play_ion_shot(audio);
                    else tv_audio_play_player_shot(audio);
                }
            }
            if (!update_weapon_targets(weapon_targets, &objects, fighters, tanks, terrain, models)) goto done;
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
            if (tv_weapon_step(&weapon, &objects, fighters, tanks, weapon_targets, terrain, 1.0 / 60.0) && audio)
                tv_audio_play_hit(audio);
            if (!spawn_drops(&surface_pickups, &weapon, &objects, weapon_targets, pickup_radii, terrain)) goto done;
            tv_effects_step(effects, 1.0 / 60.0);
            for (impact = 0; impact < weapon.impact_count; ++impact)
                tv_effects_add(effects, &weapon.impacts[impact]);
            if ((fighters || tanks)
                && !step_fighters(fighters, tanks, &objects, terrain, &camera, actual_speed,
                                  &shots, &health, audio, 1.0 / 60.0)) goto done;
            tv_route_step(&route, &mission, &objects, &camera, 1.0 / 60.0);
            accumulator -= 1.0 / 60.0;
        }
        hud_state.waypoint = route.waypoint;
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
        TvFlightCamera effect_camera = third_person ? tv_flight_chase_camera(&camera) : camera;
        Uint64 phase = check_performance ? SDL_GetPerformanceCounter() : 0;
        TunnelDrawContext tunnel_scene = {
            .terrain = terrain, .models = models, .pickup_models = pickup_models, .enemy_models = tunnel_models,
            .pickup_objects = &pickup_object_list, .enemies = &tunnel_objects, .pickups = &tunnel_pickups,
            .fighters = tunnel_fighters, .shots = &shots, .weapon = &weapon, .effects = effects,
            .player = &camera, .third_person = third_person
        };
        if (tunnel.active && third_person) tv_tunnel_constrain_position(&tunnel, &effect_camera);
        if (tunnel.active ? !tv_tunnel_draw_contents(&tunnel, renderer, &effect_camera,
                                                    draw_tunnel_contents, &tunnel_scene)
                          : !draw_flight(renderer, terrain, textures, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera, fighters, tanks, &shots, third_person)) goto done;
        if (check_performance && performance_frames >= 10)
            performance_scene += SDL_GetPerformanceCounter() - phase;
        if (check_performance) phase = SDL_GetPerformanceCounter();
        if (!tunnel.active && !tv_tunnel_draw_mouth(&tunnel, renderer, terrain, &effect_camera)) goto done;
        if (check_performance && performance_frames >= 10)
            performance_mouth += SDL_GetPerformanceCounter() - phase;
        if (check_performance) phase = SDL_GetPerformanceCounter();
        if ((!tunnel.active && !tv_effects_draw(effects, renderer, &effect_camera))
            || (tunnel.active
                ? !draw_player_sight(renderer, &camera, third_person, &sight, sight_palette,
                                     sight_enabled && health.shields > 0, sight_time)
                : !draw_player_weapon(renderer, models, terrain, &camera, third_person,
                                      &weapon, &sight, sight_palette, sight_enabled && health.shields > 0, sight_time))
            || (show_hud ? !tv_hud_draw(renderer, &hud_state)
                    : (fighters || tanks) && !draw_shields(renderer, &health))
            || !tv_notice_draw(notice, renderer, route.notice)
            || (test_mode && !tv_hud_draw_fps(renderer, fps))) goto done;
        if (check_performance && performance_frames >= 10)
            performance_overlay += SDL_GetPerformanceCounter() - phase;
        }
        {
        Uint64 phase = check_performance ? SDL_GetPerformanceCounter() : 0;
        SDL_RenderPresent(renderer);
        if (check_performance && performance_frames >= 10)
            performance_present += SDL_GetPerformanceCounter() - phase;
        }
        ++fps_frames;
        if (check_afterburner && afterburner.active) {
            if (afterburner.fuel != 119 || !afterburner.active || actual_speed < 3.0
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
        SDL_Delay(1);
    }
    ok = 1;
done:
    free(before); free(after); free(fighters); free(tanks); free(shots.shots); free(startup_path);
    free(weapon_targets);
    free(tunnel_targets);
    free(tunnel_fighters);
    tv_route_free(&route);
    tv_model_free(&sight);
    tv_notice_free(notice);
    tv_effects_free(effects);
    tv_audio_free(audio);
    tv_model_scene_free(models);
    tv_model_scene_free(tunnel_models);
    tv_model_scene_free(pickup_models);
    tv_pickups_free(&tunnel_pickups);
    tv_pickups_free(&surface_pickups);
    tv_tunnel_flight_free(&tunnel);
    if (sky) SDL_DestroyTexture(sky);
    if (textures) SDL_DestroyTexture(textures);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    tv_objects_free(&objects);
    tv_objects_free(&tunnel_objects);
    tv_mission_free(&mission);
    tv_terrain_free(terrain);
    free(terrain);
    return ok ? 0 : 1;
}
