#include "flight.h"
#include "audio.h"
#include "hud.h"
#include "mission.h"
#include "model_render.h"
#include "objects.h"
#include "terrain.h"
#include "tank.h"
#include "text_resource.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 1024, HEIGHT = 768, RANGE = 36 };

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
                       SDL_Texture *textures[TV_MAX_TEXTURES][TV_FOG_LEVELS], SDL_Texture *sky,
                       TvModelScene *models, const TvObjects *objects, const TvFlightCamera *player,
                       const TvFighter *fighters, const TvTank *tanks,
                       const ShotList *shots, int third_person)
{
    const size_t tile_count = (2 * RANGE + 1) * (2 * RANGE + 1);
    TvFlightCamera view = third_person ? tv_flight_chase_camera(player) : *player;
    const TvFlightCamera *camera = &view;
    TvFlightDrawItem *items;
    size_t count = 0, i;
    int x, z, ok = 0;
    double sky_yaw = camera->yaw / 6.283185307179586;
    double sky_pitch = camera->pitch / 6.283185307179586;
    int sky_offset = (int)floor((sky_yaw - floor(sky_yaw)) * WIDTH);
    int sky_vertical_offset = (int)floor((sky_pitch - floor(sky_pitch)) * HEIGHT);
    int sx, sy;
    for (sy = camera->roll == 0 && sky_vertical_offset == 0 ? 0 : -2;
         sy <= (camera->roll == 0 && sky_vertical_offset == 0 ? 0 : 1); ++sy) {
        for (sx = camera->roll == 0 ? 0 : -1; sx <= (camera->roll == 0 ? 1 : 2); ++sx) {
            SDL_Rect sky_rect = {sx * WIDTH - sky_offset,
                                 sy * HEIGHT + sky_vertical_offset, WIDTH, HEIGHT};
            SDL_Point center = {WIDTH / 2 - sky_rect.x, HEIGHT / 2 - sky_rect.y};
            if (SDL_RenderCopyEx(renderer, sky, NULL, &sky_rect,
                                 camera->roll * 180.0 / 3.141592653589793,
                                 &center, SDL_FLIP_NONE) != 0) {
                fprintf(stderr, "Cannot draw sky: %s\n", SDL_GetError()); return 0;
            }
        }
    }
    if (objects->object_count > SIZE_MAX / sizeof(*items) - tile_count - 1
        || shots->count > SIZE_MAX / sizeof(*items) - tile_count - 1 - objects->object_count) {
        fprintf(stderr, "Too many objects to render\n");
        return 0;
    }
    items = malloc((tile_count + objects->object_count + shots->count + 1) * sizeof(*items));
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
        if (!obj->strength || abs(tile_x - (int)floor(camera->x)) > RANGE
            || abs(tile_z - (int)floor(camera->z)) > RANGE) continue;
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
        if (abs(tile_x - (int)floor(camera->x)) > RANGE
            || abs(tile_z - (int)floor(camera->z)) > RANGE) continue;
        dx = tile_x + 0.5 - camera->x; dz = tile_z + 0.5 - camera->z;
        items[count++] = (TvFlightDrawItem){dx * dx + dz * dz, 0, 0, i, 2};
    }
    if (third_person == 1) {
        double dx = player->x - camera->x, dz = player->z - camera->z;
        items[count++] = (TvFlightDrawItem){dx * dx + dz * dz, 0, 0, 0, 3};
    }
    tv_flight_sort_items(items, count);
    for (i = 0; i < count; ++i) {
        int x0 = items[i].x, z0 = items[i].z;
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
        SDL_Texture **tex = textures[terrain->tiles[tz * 256 + tx]];
        if (!tv_flight_fog_polygon(renderer, tex, camera, t1)
            || !tv_flight_fog_polygon(renderer, tex, camera, t2)) goto done;
    }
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

int main(int argc, char **argv)
{
    const char *path = "TV/CDROM.POD", *output = NULL;
    char *startup_path = NULL;
    int check = 0, check_audio = 0, fighter_ai = 0, tank_ai = 0;
    int third_person = 0, original_hud = 0, no_sound = 0;
    int fog_enabled = 1, i, j, running = 1, ok = 0;
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvMission mission = {0};
    TvObjects objects = {0};
    TvFlightCamera camera;
    TvFlightControls flight_controls = {0};
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *textures[TV_MAX_TEXTURES][TV_FOG_LEVELS] = {{0}}, *sky = NULL;
    TvModelScene *models = NULL;
    TvHud *hud = NULL;
    TvAudio *audio = NULL;
    TvFighter *fighters = NULL;
    TvTank *tanks = NULL;
    ShotList shots = {0};
    TvPlayerHealth health = {65535, 0};
    TvHudState hud_state = {&health, &camera, &mission, &objects, NULL, NULL, 0, TV_FLIGHT_START_SPEED};
    size_t check_fighter = SIZE_MAX;
    size_t check_tank = SIZE_MAX;
    unsigned char *before = NULL, *after = NULL;
    double speed = TV_FLIGHT_START_SPEED, accumulator = 0;
    Uint64 last;
    if (!terrain) { fprintf(stderr, "Cannot allocate terrain\n"); return 1; }
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--check")) check = 1;
        else if (!strcmp(argv[i], "--check-audio")) check_audio = 1;
        else if (!strcmp(argv[i], "--fighter-ai")) fighter_ai = 1;
        else if (!strcmp(argv[i], "--tank-ai")) tank_ai = 1;
        else if (!strcmp(argv[i], "--third-person")) third_person = 1;
        else if (!strcmp(argv[i], "--original-hud")) original_hud = 1;
        else if (!strcmp(argv[i], "--no-fog")) fog_enabled = 0;
        else if (!strcmp(argv[i], "--no-sound")) no_sound = 1;
        else if (!strcmp(argv[i], "--pod") && i + 1 < argc) path = argv[++i];
        else if (!strcmp(argv[i], "--output") && i + 1 < argc) output = argv[++i];
        else { fprintf(stderr, "Usage: %s [--pod FILE] [--check] [--check-audio] [--output FILE.bmp] [--fighter-ai] [--tank-ai] [--third-person] [--original-hud] [--no-fog] [--no-sound]\n", argv[0]); goto done; }
    }
    if (check_audio && (!check || no_sound || (!fighter_ai && !tank_ai))) {
        fprintf(stderr, "--check-audio requires --check, an AI option and sound enabled\n");
        goto done;
    }
    {
        const char *slash = strrchr(path, '/');
        size_t directory = slash ? (size_t)(slash - path + 1) : 0;
        startup_path = malloc(directory + sizeof("STARTUP.POD"));
        if (!startup_path) { fprintf(stderr, "Cannot allocate startup archive path\n"); goto done; }
        memcpy(startup_path, path, directory);
        memcpy(startup_path + directory, "STARTUP.POD", sizeof("STARTUP.POD"));
    }
    if (!tv_terrain_load(path, terrain) || !tv_mission_load(path, "ARTIC.LVL", &mission)
        || !tv_objects_load(path, "ARTIC.LVL", &objects)) goto done;
    if (fog_enabled && !tv_terrain_load_fog(path, "ARTIC.LVL", terrain)) goto done;
    camera = tv_flight_spawn(&mission, terrain);
    if (mission.waypoint_count && mission.waypoints[0].type == 6) hud_state.waypoint = 1;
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
    if ((fighter_ai || tank_ai) && !no_sound && ((!check && !output) || check_audio)) {
        audio = tv_audio_load(startup_path);
        if (!audio) goto done;
    }
    window = SDL_CreateWindow("Velocitor - Arctic flight experiment", SDL_WINDOWPOS_CENTERED,
                              SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT,
                              (check || output) ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN);
    if (!window) { fprintf(stderr, "Cannot create window: %s\n", SDL_GetError()); goto done; }
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) { fprintf(stderr, "Cannot create renderer: %s\n", SDL_GetError()); goto done; }
    if (!sky_load(path, renderer, terrain, &sky)) goto done;
    for (i = 0; (size_t)i < terrain->texture_count; ++i) {
        for (j = 0; j < TV_FOG_LEVELS; ++j) {
            textures[i][j] = indexed_texture(renderer, terrain->textures + i * 4096, 64,
                                             terrain->palette,
                                             fog_enabled ? terrain->fog + j * 256 : NULL);
            if (!textures[i][j]) goto done;
        }
    }
    models = tv_model_scene_create(path, renderer, terrain, &objects);
    if (!models) goto done;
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
    if (original_hud) {
        hud = tv_hud_load(startup_path, renderer);
        if (!hud) goto done;
    }
    hud_state.fighters = fighters;
    hud_state.tanks = tanks;
    if (!models || (third_person && !tv_model_scene_load_player(models, startup_path, renderer, terrain))
        || !draw_flight(renderer, terrain, textures, sky, models, &objects, &camera, fighters, tanks, &shots, third_person)
        || (!check && (hud ? !tv_hud_draw(hud, renderer, &hud_state)
                           : (fighters || tanks) && !draw_shields(renderer, &health)))) goto done;
    if (output) {
        SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, WIDTH, HEIGHT, 32, SDL_PIXELFORMAT_RGBA32);
        if (!surface) { fprintf(stderr, "Cannot allocate screenshot: %s\n", SDL_GetError()); goto done; }
        if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, surface->pixels, surface->pitch)
            || SDL_SaveBMP(surface, output)) {
            fprintf(stderr, "Cannot save screenshot: %s\n", SDL_GetError()); SDL_FreeSurface(surface); goto done;
        }
        SDL_FreeSurface(surface);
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
            TvFlightCamera rolled = camera;
            size_t sky_changed = 0;
            rolled.roll = 0.6;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &rolled,
                             fighters, tanks, &shots, third_person)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read banked flight frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * 100; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++sky_changed;
            if (sky_changed < 1000 || (after[0] == 0 && after[1] == 0 && after[2] == 0)) {
                fprintf(stderr, "Banked sky was not rendered correctly\n"); goto done;
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        {
            TvFlightCamera inverted = camera;
            inverted.pitch = 3.141592653589793;
            inverted.y += 3;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &inverted,
                             fighters, tanks, &shots, third_person)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read inverted flight frame: %s\n", SDL_GetError()); goto done;
            }
            if (after[(WIDTH * (HEIGHT - 1) + WIDTH - 1) * 4] == 0
                && after[(WIDTH * (HEIGHT - 1) + WIDTH - 1) * 4 + 1] == 0
                && after[(WIDTH * (HEIGHT - 1) + WIDTH - 1) * 4 + 2] == 0) {
                fprintf(stderr, "Inverted flight frame has an unrendered sky corner\n"); goto done;
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        if (hud) {
            size_t hud_pixels = 0, shield_pixels = 0;
            TvPlayerHealth empty = {0, 0};
            TvHudState empty_state = hud_state;
            empty_state.health = &empty;
            if (!tv_hud_draw(hud, renderer, &hud_state)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read HUD test frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++hud_pixels;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera,
                             fighters, tanks, &shots, third_person)
                || !tv_hud_draw(hud, renderer, &empty_state)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot read empty-shield test frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * HEIGHT; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++shield_pixels;
            printf("HUD changed %zu pixels; shield gauge changed %zu pixels\n", hud_pixels, shield_pixels);
            if (hud_pixels < 1000 || shield_pixels < 100) {
                fprintf(stderr, "HUD or shield gauge was not visibly rendered\n"); goto done;
            }
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera,
                             fighters, tanks, &shots, third_person)
                || SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGBA32, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot restore HUD test frame: %s\n", SDL_GetError()); goto done;
            }
        }
        if (third_person) {
            size_t ship_pixels = 0;
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera,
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
        if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera, fighters, tanks, &shots, third_person)) goto done;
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
            if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera,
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
    last = SDL_GetPerformanceCounter();
    while (running) {
        SDL_Event event;
        const Uint8 *keys;
        Uint64 now = SDL_GetPerformanceCounter();
        double dt = (double)(now - last) / SDL_GetPerformanceFrequency();
        last = now;
        if (dt > 0.1) dt = 0.1;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT || (event.type == SDL_KEYDOWN
                && (event.key.keysym.sym == SDLK_ESCAPE || event.key.keysym.sym == SDLK_q))) running = 0;
            if (event.type == SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym == SDLK_c) {
                if (!third_person && !tv_model_scene_load_player(models, startup_path, renderer, terrain)) goto done;
                third_person = !third_person;
            }
            if (hud && event.type == SDL_KEYDOWN && !event.key.repeat
                && event.key.keysym.sym == SDLK_n && mission.waypoint_count > 1) {
                hud_state.waypoint = (hud_state.waypoint + 1) % mission.waypoint_count;
                if (mission.waypoints[hud_state.waypoint].type == 6)
                    hud_state.waypoint = (hud_state.waypoint + 1) % mission.waypoint_count;
            }
        }
        if (!running) break;
        keys = SDL_GetKeyboardState(NULL);
        speed = tv_flight_adjust_speed(speed,
                (int)keys[SDL_SCANCODE_W] - (int)keys[SDL_SCANCODE_S], dt);
        hud_state.speed = speed;
        tv_flight_controlled_advance(&camera, &flight_controls, terrain, dt,
                (int)keys[SDL_SCANCODE_RIGHT] - (int)keys[SDL_SCANCODE_LEFT],
                (int)keys[SDL_SCANCODE_DOWN] - (int)keys[SDL_SCANCODE_UP], speed);
        if (fighters || tanks) {
            accumulator += dt;
            while (accumulator >= 1.0 / 60.0) {
                if (!step_fighters(fighters, tanks, &objects, terrain, &camera, speed, &shots, &health, audio, 1.0 / 60.0)) goto done;
                accumulator -= 1.0 / 60.0;
            }
        }
        if (!draw_flight(renderer, terrain, textures, sky, models, &objects, &camera, fighters, tanks, &shots, third_person)
            || (hud ? !tv_hud_draw(hud, renderer, &hud_state)
                    : (fighters || tanks) && !draw_shields(renderer, &health))) goto done;
        SDL_RenderPresent(renderer);
        SDL_Delay(1);
    }
    ok = 1;
done:
    free(before); free(after); free(fighters); free(tanks); free(shots.shots); free(startup_path);
    tv_hud_free(hud);
    tv_audio_free(audio);
    tv_model_scene_free(models);
    if (sky) SDL_DestroyTexture(sky);
    for (i = 0; i < TV_MAX_TEXTURES; ++i)
        for (j = 0; j < TV_FOG_LEVELS; ++j)
            if (textures[i][j]) SDL_DestroyTexture(textures[i][j]);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    tv_objects_free(&objects);
    tv_mission_free(&mission);
    tv_terrain_free(terrain);
    free(terrain);
    return ok ? 0 : 1;
}
