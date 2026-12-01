#include "model_render.h"
#include "model.h"
#include "text_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 1024, HEIGHT = 768 };
typedef struct {
    char name[33];
    SDL_Texture *texture;
    int masked;
} ModelTexture;
struct TvModelScene {
    TvModel *models;
    TvModel *wrecks;
    double *radii;
    double *wreck_radii;
    size_t model_count;
    ModelTexture *textures;
    size_t texture_count;
    TvModel player;
    TvModel plasma;
    TvModel ion;
    TvModel departure;
    TvModel briefing;
    int player_loaded;
    int plasma_loaded;
    int ion_loaded;
    int departure_loaded;
};

static double model_radius(const TvModel *model)
{
    double radius = 0;
    size_t i;
    if (model->scale <= 0) return INFINITY;
    for (i = 0; i < model->vertex_count; ++i) {
        const TvModelVertex *v = &model->vertices[i];
        radius = fmax(radius, hypot(hypot(v->x, v->y), v->z) / model->scale / 16.0);
    }
    return radius;
}

const TvModel *tv_model_scene_model(const TvModelScene *scene, size_t index)
{
    if (index >= scene->model_count) {
        fprintf(stderr, "Invalid model index %zu\n", index);
        return NULL;
    }
    return &scene->models[index];
}

const TvModel *tv_model_scene_wreck(const TvModelScene *scene, size_t index)
{
    if (index >= scene->model_count || !scene->wrecks[index].vertex_count) {
        fprintf(stderr, "Invalid wreck model index %zu\n", index);
        return NULL;
    }
    return &scene->wrecks[index];
}

static SDL_Texture *get_texture(TvModelScene *scene, const char *path, const TvPod *pod,
                                SDL_Renderer *renderer, const TvTerrain *terrain,
                                const char *name, int masked)
{
    char resource[33];
    const TvPodEntry *entry;
    unsigned char *pixels;
    SDL_Surface *surface;
    SDL_Texture *texture;
    ModelTexture *new_textures;
    size_t i;
    int side, x, y;
    if (!tv_resource_name(resource, "ART\\", name)) return NULL;
    for (i = 0; i < scene->texture_count; ++i)
        if (strcmp(scene->textures[i].name, resource) == 0 && scene->textures[i].masked == masked)
            return scene->textures[i].texture;
    entry = tv_pod_find(pod, resource);
    if (!entry || (entry->size != 4096 && entry->size != 65536)) {
        fprintf(stderr, "Missing or unsupported model texture: %s\n", resource);
        return NULL;
    }
    pixels = malloc(entry->size);
    if (!pixels) { fprintf(stderr, "Cannot allocate model texture\n"); return NULL; }
    if (!tv_pod_read_entry(path, entry, pixels, entry->size)) {
        fprintf(stderr, "Cannot read model texture: %s\n", resource);
        free(pixels);
        return NULL;
    }
    side = entry->size == 4096 ? 64 : 256;
    surface = SDL_CreateRGBSurfaceWithFormat(0, side, side, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        fprintf(stderr, "Cannot create model texture surface: %s\n", SDL_GetError());
        free(pixels);
        return NULL;
    }
    for (y = 0; y < side; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (x = 0; x < side; ++x) {
            unsigned char index = pixels[y * side + x];
            memcpy(row + x * 4, terrain->palette + index * 3, 3);
            row[x * 4 + 3] = masked && index == 0 ? 0 : 255;
        }
    }
    free(pixels);
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    if (!texture) {
        fprintf(stderr, "Cannot create model texture: %s\n", SDL_GetError());
        return NULL;
    }
    if (SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest) != 0
        || (masked && SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND))) {
        fprintf(stderr, "Cannot configure model texture: %s\n", SDL_GetError());
        SDL_DestroyTexture(texture);
        return NULL;
    }
    new_textures = realloc(scene->textures, (scene->texture_count + 1) * sizeof(*new_textures));
    if (!new_textures) {
        fprintf(stderr, "Cannot allocate model texture list\n");
        SDL_DestroyTexture(texture);
        return NULL;
    }
    scene->textures = new_textures;
    strcpy(scene->textures[scene->texture_count].name, resource);
    scene->textures[scene->texture_count].masked = masked;
    scene->textures[scene->texture_count++].texture = texture;
    return texture;
}

TvModelScene *tv_model_scene_create(const char *path, SDL_Renderer *renderer,
                                    const TvTerrain *terrain, const TvObjects *objects)
{
    TvPod pod = {0};
    TvModelScene *scene = calloc(1, sizeof(*scene));
    size_t i, j;
    if (!scene) { fprintf(stderr, "Cannot allocate model scene\n"); return NULL; }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open model archive: %s\n", path);
        goto fail;
    }
    scene->model_count = objects->definition_count;
    scene->models = calloc(scene->model_count, sizeof(*scene->models));
    scene->wrecks = calloc(scene->model_count, sizeof(*scene->wrecks));
    scene->radii = calloc(scene->model_count, sizeof(*scene->radii));
    scene->wreck_radii = calloc(scene->model_count, sizeof(*scene->wreck_radii));
    if (scene->model_count && (!scene->models || !scene->wrecks || !scene->radii || !scene->wreck_radii)) {
        fprintf(stderr, "Cannot allocate model list\n");
        goto fail;
    }
    for (i = 0; i < scene->model_count; ++i) {
        TvModel *model = &scene->models[i];
        size_t used;
        for (used = 0; used < objects->object_count; ++used)
            if ((size_t)objects->objects[used].definition == i) break;
        if (used == objects->object_count) continue;
        if (!tv_model_load(path, &pod, objects->definitions[i].model, model)) goto fail;
        scene->radii[i] = model_radius(model);
        model->object_logic = objects->definitions[i].logic;
        for (j = 0; j < model->face_count; ++j) {
            if (model->faces[j].textured
                && !get_texture(scene, path, &pod, renderer, terrain, model->faces[j].texture, model->faces[j].masked))
                goto fail;
        }
        if (objects->definitions[i].logic == 9) {
            TvModel *wreck = &scene->wrecks[i];
            if (!tv_model_load(path, &pod, objects->definitions[i].destroyed_model, wreck)) goto fail;
            scene->wreck_radii[i] = model_radius(wreck);
            for (j = 0; j < wreck->face_count; ++j)
                if (wreck->faces[j].textured
                    && !get_texture(scene, path, &pod, renderer, terrain,
                                    wreck->faces[j].texture, wreck->faces[j].masked)) goto fail;
        }
    }
    printf("Loaded %zu object models and %zu model textures\n", scene->model_count,
           scene->texture_count);
    tv_pod_free(&pod);
    return scene;
fail:
    tv_pod_free(&pod);
    tv_model_scene_free(scene);
    return NULL;
}

typedef struct {
    size_t index;
    double depth;
} ObjectOrder;

static int compare_depth(const void *a, const void *b)
{
    const ObjectOrder *left = a, *right = b;
    return (left->depth > right->depth) - (left->depth < right->depth);
}

static SDL_Texture *lookup_texture(TvModelScene *scene, const char *name, int masked)
{
    char resource[33];
    size_t i;
    if (!tv_resource_name(resource, "ART\\", name)) return NULL;
    for (i = 0; i < scene->texture_count; ++i)
        if (strcmp(scene->textures[i].name, resource) == 0 && scene->textures[i].masked == masked)
            return scene->textures[i].texture;
    fprintf(stderr, "Model texture was not loaded: %s\n", resource);
    return NULL;
}

static double nearest_delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

static int load_flight_model(TvModelScene *scene, const char *path, SDL_Renderer *renderer,
                             const TvTerrain *terrain, const char *name, TvModel *model, int *loaded)
{
    TvPod pod = {0};
    size_t i;
    int ok = 0;
    if (*loaded) return 1;
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open flight model archive: %s\n", path);
        return 0;
    }
    if (!tv_model_load(path, &pod, name, model)) goto done;
    for (i = 0; i < model->face_count; ++i) {
        const TvModelFace *face = &model->faces[i];
        if (face->textured && !get_texture(scene, path, &pod, renderer, terrain, face->texture, face->masked))
            goto done;
    }
    *loaded = 1;
    ok = 1;
done:
    if (!ok) tv_model_free(model);
    tv_pod_free(&pod);
    return ok;
}

int tv_model_scene_load_player(TvModelScene *scene, const char *path, SDL_Renderer *renderer,
                               const TvTerrain *terrain)
{
    return load_flight_model(scene, path, renderer, terrain, "SHIP.BIN",
                              &scene->player, &scene->player_loaded);
}

static int draw_flight_model(TvModelScene *scene, SDL_Renderer *renderer,
                             const TvTerrain *terrain, const TvModel *model,
                             const TvFlightCamera *camera, double x, double h, double z,
                             double angle, double pitch, double roll)
{
    size_t j, k;
    TvFlightBatch batch = {.renderer = renderer};
    double cy = cos(angle), sy = sin(angle), cp = cos(pitch), sp = sin(pitch);
    double cr = cos(roll), sr = sin(roll);
    for (j = 0; j < model->face_count; ++j) {
        const TvModelFace *face = &model->faces[j];
        TvFlightVertex points[8];
        SDL_Texture *texture = NULL;
        SDL_Color color = {255, 255, 255, 255};
        if (face->textured) {
            texture = lookup_texture(scene, face->texture, face->masked);
            if (!texture) return 0;
        } else {
            int index = face->color < 0 ? (int)(-(int64_t)face->color & 255) : 16;
            color.r = terrain->palette[index * 3];
            color.g = terrain->palette[index * 3 + 1];
            color.b = terrain->palette[index * 3 + 2];
        }
        for (k = 0; k < face->corner_count; ++k) {
            const TvModelVertex *v = &model->vertices[face->corners[k].vertex];
            double vx = (double)v->x / model->scale / 16.0;
            double vy = (double)v->y / model->scale / 16.0;
            double vz = (double)v->z / model->scale / 16.0;
            double rx = vx * cr - vy * sr, ry = vx * sr + vy * cr;
            double rotated_y = ry * cp + vz * sp;
            double rotated_z = vz * cp - ry * sp;
            points[k] = (TvFlightVertex){x + rx * cy + rotated_z * sy, h + rotated_y,
                z - rx * sy + rotated_z * cy, face->corners[k].u / 16777216.0f,
                face->corners[k].v / 16777216.0f};
        }
        if (!tv_flight_polygon_batch(&batch, texture, camera, points, face->corner_count, color))
            return 0;
    }
    return tv_flight_batch_flush(&batch);
}

int tv_model_scene_load_briefing(TvModelScene *scene, const char *path, const char *texture_path, SDL_Renderer *renderer,
                                 const TvTerrain *terrain, const char *name, const char *texture)
{
    TvPod pod = {0}, texture_pod = {0};
    size_t i;
    int ok = 0;
    if (!tv_pod_read(path, &pod) || !tv_pod_read(texture_path, &texture_pod)
        || !tv_model_load(path, &pod, name, &scene->briefing)) {
        fprintf(stderr, "Cannot load briefing model: %s\n", name); goto done;
    }
    for (i = 0; i < scene->briefing.face_count; ++i) {
        TvModelFace *face = &scene->briefing.faces[i];
        if (!face->textured) continue;
        if (!face->texture[0]) {
            if (strlen(texture) >= sizeof(face->texture)) {
                fprintf(stderr, "Briefing texture name is too long\n"); goto done;
            }
            strcpy(face->texture, texture);
        }
        if (!get_texture(scene, texture_path, &texture_pod, renderer, terrain, face->texture, face->masked)) goto done;
    }
    ok = 1;
done:
    tv_pod_free(&pod);
    tv_pod_free(&texture_pod);
    if (!ok) tv_model_free(&scene->briefing);
    return ok;
}

int tv_model_scene_draw_briefing(TvModelScene *scene, SDL_Renderer *renderer,
                                 const TvTerrain *terrain, int width, int height, double time)
{
    double radius = model_radius(&scene->briefing);
    double yaw = time * 6.283185307179586 / 16;
    TvFlightCamera eye = {.x = -2.5 * radius * sin(yaw), .z = -2.5 * radius * cos(yaw),
        .yaw = yaw, .width = width, .height = height, .near_clip = .002};
    if (!scene->briefing.vertex_count) {
        fprintf(stderr, "Briefing model has not been loaded\n");
        return 0;
    }
    return draw_flight_model(scene, renderer, terrain, &scene->briefing, &eye, 0, 0, 0, 0, 0, 0);
}

int tv_model_scene_load_departure(TvModelScene *scene, const char *path, SDL_Renderer *renderer,
                                  const TvTerrain *terrain)
{
    return load_flight_model(scene, path, renderer, terrain, "JUMP-PNT.BIN",
                              &scene->departure, &scene->departure_loaded);
}

int tv_model_scene_draw_departure(TvModelScene *scene, SDL_Renderer *renderer,
                                  const TvTerrain *terrain, const TvWaypoint *point,
                                  const TvFlightCamera *camera)
{
    double x = tv_world_to_map(point->x), z = tv_world_to_map(point->z);
    if (!scene->departure_loaded) {
        fprintf(stderr, "Departure model has not been loaded\n");
        return 0;
    }
    return draw_flight_model(scene, renderer, terrain, &scene->departure, camera,
        camera->x + nearest_delta(x - camera->x), tv_terrain_height(terrain, x, z),
        camera->z + nearest_delta(z - camera->z), 0, 0, 0);
}

int tv_model_scene_draw_player(TvModelScene *scene, SDL_Renderer *renderer,
                               const TvTerrain *terrain, const TvFlightCamera *player,
                               const TvFlightCamera *camera)
{
    if (!scene->player_loaded) {
        fprintf(stderr, "Player model has not been loaded\n");
        return 0;
    }
    return draw_flight_model(scene, renderer, terrain, &scene->player, camera,
                             camera->x + nearest_delta(player->x - camera->x), player->y,
                             camera->z + nearest_delta(player->z - camera->z),
                             player->yaw, player->pitch, player->roll);
}

int tv_model_scene_load_plasma(TvModelScene *scene, const char *path, SDL_Renderer *renderer,
                               const TvTerrain *terrain)
{
    TvPod pod = {0};
    size_t i;
    int ok = 0;
    if (scene->plasma_loaded) return 1;
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open plasma model archive: %s\n", path);
        return 0;
    }
    if (!tv_model_load(path, &pod, "LASER3.BIN", &scene->plasma)) goto done;
    for (i = 0; i < scene->plasma.face_count; ++i) {
        const TvModelFace *face = &scene->plasma.faces[i];
        if (face->textured && !get_texture(scene, path, &pod, renderer, terrain, face->texture, face->masked))
            goto done;
    }
    scene->plasma_loaded = 1;
    ok = 1;
done:
    if (!ok) tv_model_free(&scene->plasma);
    tv_pod_free(&pod);
    return ok;
}

int tv_model_scene_draw_plasma(TvModelScene *scene, SDL_Renderer *renderer,
                               const TvTerrain *terrain, const TvFlightCamera *camera,
                               double x, double y, double z, double yaw, double pitch, double roll)
{
    if (!scene->plasma_loaded) {
        fprintf(stderr, "Plasma model has not been loaded\n");
        return 0;
    }
    return draw_flight_model(scene, renderer, terrain, &scene->plasma, camera,
                             camera->x + nearest_delta(x - camera->x), y,
                             camera->z + nearest_delta(z - camera->z), yaw, pitch, roll);
}

int tv_model_scene_load_ion(TvModelScene *scene, const char *path, SDL_Renderer *renderer,
                            const TvTerrain *terrain)
{
    TvPod pod = {0};
    size_t i;
    int ok = 0;
    if (scene->ion_loaded) return 1;
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open ION model archive: %s\n", path);
        return 0;
    }
    if (!tv_model_load(path, &pod, "LASER4.BIN", &scene->ion)) goto done;
    for (i = 0; i < scene->ion.face_count; ++i) {
        const TvModelFace *face = &scene->ion.faces[i];
        if (face->textured && !get_texture(scene, path, &pod, renderer, terrain, face->texture, face->masked))
            goto done;
    }
    scene->ion_loaded = ok = 1;
done:
    if (!ok) tv_model_free(&scene->ion);
    tv_pod_free(&pod);
    return ok;
}

int tv_model_scene_draw_ion(TvModelScene *scene, SDL_Renderer *renderer,
                            const TvTerrain *terrain, const TvFlightCamera *camera,
                            double x, double y, double z)
{
    if (!scene->ion_loaded) {
        fprintf(stderr, "ION model has not been loaded\n");
        return 0;
    }
    return draw_flight_model(scene, renderer, terrain, &scene->ion, camera,
                             camera->x + nearest_delta(x - camera->x), y,
                             camera->z + nearest_delta(z - camera->z),
                             camera->yaw, camera->pitch, 0);
}

static TvFlightCamera object_pose(const TvTerrain *terrain, const TvObjects *objects,
                                  size_t object_index, const TvFlightCamera *camera,
                                  const TvFighter *fighter)
{
    const TvObject *obj = &objects->objects[object_index];
    const TvObjectDefinition *def = &objects->definitions[obj->definition];
    double mx = tv_world_offset_to_map(obj->x, def->offset_x);
    double mz = tv_world_offset_to_map(obj->z, def->offset_z);
    double x = camera->x + nearest_delta(mx - camera->x);
    double z = camera->z + nearest_delta(mz - camera->z);
    double h = tv_terrain_height(terrain, tv_world_to_map(obj->x), tv_world_to_map(obj->z))
             + def->offset_y / 1048576.0;
    double angle = obj->yaw * (6.283185307179586 / 65536.0);
    double pitch = 0;
    if (fighter && fighter->enabled) {
        x = camera->x + nearest_delta(fighter->x - camera->x);
        z = camera->z + nearest_delta(fighter->z - camera->z);
        h = fighter->y;
        angle = fighter->yaw;
        pitch = fighter->pitch;
    }
    return (TvFlightCamera){.x = x, .y = h, .z = z, .yaw = angle, .pitch = pitch};
}

int tv_model_scene_flight_object_visible(const TvModelScene *scene, const TvTerrain *terrain,
                                         const TvObjects *objects, size_t object_index,
                                         const TvFlightCamera *camera, const TvFighter *fighter)
{
    const TvObject *obj = &objects->objects[object_index];
    TvFlightCamera pose = object_pose(terrain, objects, object_index, camera, fighter);
    double radius = obj->destroyed ? scene->wreck_radii[obj->definition] : scene->radii[obj->definition];
    return tv_flight_sphere_visible(camera, pose.x, pose.y, pose.z, radius);
}

int tv_model_scene_draw_flight_object(TvModelScene *scene, SDL_Renderer *renderer,
                                      const TvTerrain *terrain, const TvObjects *objects,
                                      size_t object_index, const TvFlightCamera *camera,
                                      const TvFighter *fighter)
{
    const TvObject *obj = &objects->objects[object_index];
    const TvModel *model = obj->destroyed ? &scene->wrecks[obj->definition] : &scene->models[obj->definition];
    TvFlightCamera pose = object_pose(terrain, objects, object_index, camera, fighter);
    return draw_flight_model(scene, renderer, terrain, model, camera,
                             pose.x, pose.y, pose.z, pose.yaw, pose.pitch, pose.roll);
}

int tv_model_scene_draw(TvModelScene *scene, SDL_Renderer *renderer,
                        const TvTerrain *terrain, const TvObjects *objects,
                        float zoom, float pan_x, float pan_y)
{
    ObjectOrder *order = malloc(objects->object_count * sizeof(*order));
    size_t i, j, k, count = 0, triangles = 0;
    if (objects->object_count && !order) {
        fprintf(stderr, "Cannot allocate object drawing order\n");
        return 0;
    }
    for (i = 0; i < objects->object_count; ++i) {
        const TvObject *obj = &objects->objects[i];
        const TvObjectDefinition *def = &objects->definitions[obj->definition];
        if (obj->strength == 0) continue;
        order[count].index = i;
        order[count++].depth = tv_world_offset_to_map(obj->x, def->offset_x)
                             + tv_world_offset_to_map(obj->z, def->offset_z);
    }
    qsort(order, count, sizeof(*order), compare_depth);
    for (i = 0; i < count; ++i) {
        const TvObject *obj = &objects->objects[order[i].index];
        const TvObjectDefinition *def = &objects->definitions[obj->definition];
        const TvModel *model = &scene->models[obj->definition];
        double x = tv_world_offset_to_map(obj->x, def->offset_x);
        double z = tv_world_offset_to_map(obj->z, def->offset_z);
        double h = tv_terrain_height(terrain, tv_world_to_map(obj->x), tv_world_to_map(obj->z))
                 + def->offset_y / 1048576.0;
        double angle = obj->yaw * (6.283185307179586 / 65536.0);
        double cy = cos(angle), sy = sin(angle);
        for (j = 0; j < model->face_count; ++j) {
            const TvModelFace *face = &model->faces[j];
            SDL_Vertex vertices[18];
            SDL_Vertex corners[8];
            SDL_Texture *texture = NULL;
            SDL_Color color = {255, 255, 255, 255};
            int n = 0;
            if (face->textured) {
                texture = lookup_texture(scene, face->texture, face->masked);
                if (!texture) { free(order); return 0; }
            } else {
                int index = face->color < 0 ? (int)(-(int64_t)face->color & 255) : 16;
                color.r = terrain->palette[index * 3];
                color.g = terrain->palette[index * 3 + 1];
                color.b = terrain->palette[index * 3 + 2];
            }
            for (k = 0; k < face->corner_count; ++k) {
                const TvModelVertex *v = &model->vertices[face->corners[k].vertex];
                double vx = (double)v->x / model->scale / 16.0;
                double vy = (double)v->y / model->scale / 16.0;
                double vz = (double)v->z / model->scale / 16.0;
                double wx = x + vx * cy + vz * sy;
                double wz = z - vx * sy + vz * cy;
                corners[k].position.x = (float)(WIDTH / 2.0 + zoom * (wx - wz) * 1.6 + pan_x);
                corners[k].position.y = (float)(HEIGHT / 2.0 + zoom * (90.0 + (wx + wz) * 1.05
                                                  - (h + vy) * 2.4 - HEIGHT / 2.0) + pan_y);
                corners[k].color = color;
                corners[k].tex_coord.x = face->corners[k].u / 16777216.0f;
                corners[k].tex_coord.y = face->corners[k].v / 16777216.0f;
            }
            for (k = 1; k + 1 < face->corner_count; ++k) {
                vertices[n++] = corners[0];
                vertices[n++] = corners[k];
                vertices[n++] = corners[k + 1];
            }
            if (SDL_RenderGeometry(renderer, texture, vertices, n, NULL, 0) != 0) {
                fprintf(stderr, "Cannot render model: %s\n", SDL_GetError());
                free(order);
                return 0;
            }
            triangles += (size_t)n / 3;
        }
    }
    free(order);
    if (!triangles) {
        fprintf(stderr, "No model triangles to render\n");
        return 0;
    }
    return 1;
}

void tv_model_scene_free(TvModelScene *scene)
{
    size_t i;
    if (!scene) return;
    tv_model_free(&scene->player);
    tv_model_free(&scene->plasma);
    tv_model_free(&scene->ion);
    tv_model_free(&scene->departure);
    tv_model_free(&scene->briefing);
    if (scene->models)
        for (i = 0; i < scene->model_count; ++i) tv_model_free(&scene->models[i]);
    if (scene->wrecks)
        for (i = 0; i < scene->model_count; ++i) tv_model_free(&scene->wrecks[i]);
    for (i = 0; i < scene->texture_count; ++i) SDL_DestroyTexture(scene->textures[i].texture);
    free(scene->models);
    free(scene->wrecks);
    free(scene->radii);
    free(scene->wreck_radii);
    free(scene->textures);
    free(scene);
}
