#include "game.h"
#include "mods.h"
#include "editor.h"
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
#include "ai_scale.h"
#include "terrain_atlas.h"
#include "flight_view.h"
#include "render_check.h"
#include "install.h"
#include "updater.h"
#include "campaign.h"
#include "savegame.h"
#include "movie.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 1024, HEIGHT = 768 };

/* Reads the .MOD music filename from line 15 of a .LVL descriptor so saved
   games populate DOS GAME.EXE's 0x836b0 music slot cleanly. */
static void read_level_music(const char *pod_path, const char *level_name,
                             char *out, size_t out_size)
{
    TvPod pod = {0};
    TextFile text = {0};
    char res_name[33], line[128];
    int i;
    out[0] = '\0';
    if (!pod_path || !level_name || !tv_resource_name(res_name, "LEVELS\\", level_name)) return;
    if (!tv_pod_read(pod_path, &pod)) return;
    if (tv_read_text(pod_path, &pod, res_name, &text)) {
        for (i = 0; i < 15; ++i) {
            if (!tv_next_line(&text, line, sizeof(line))) { line[0] = '\0'; break; }
        }
        if (line[0]) SDL_strlcpy(out, line, out_size);
        free(text.data);
    }
    tv_pod_free(&pod);
}

/* Applies a widescreen display resolution: (0, 0) = borderless desktop
   fullscreen; otherwise exact fullscreen mode if supported, or a widescreen
   window centred where the window system permits it. */
static int apply_window_resolution(SDL_Window *window, int width, int height)
{
    if (!window) return 1;
    if (width <= 0 || height <= 0) {
        if (!SDL_SetWindowFullscreenMode(window, NULL)
            || !SDL_SetWindowFullscreen(window, true)) {
            fprintf(stderr, "Cannot switch to desktop fullscreen: %s\n", SDL_GetError());
            return 0;
        }
        return 1;
    }
    {
        SDL_DisplayID display = SDL_GetDisplayForWindow(window);
        SDL_DisplayMode mode;
        if (display && SDL_GetClosestFullscreenDisplayMode(display, width, height, 0.0f, true, &mode)
            && mode.w == width && mode.h == height) {
            if (SDL_SetWindowFullscreenMode(window, &mode)
                && SDL_SetWindowFullscreen(window, true))
                return 1;
        }
    }
    if (!SDL_SetWindowFullscreen(window, false)
        || !SDL_SetWindowSize(window, width, height)) {
        fprintf(stderr, "Cannot switch window resolution to %dx%d: %s\n",
                width, height, SDL_GetError());
        return 0;
    }
    /* Wayland leaves placement to the compositor. A successful resize
       remains valid even when another window system refuses centring. */
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver && strcmp(driver, "wayland") != 0
        && !SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED))
        fprintf(stderr, "Cannot centre resized window: %s\n", SDL_GetError());
    return 1;
}

/* The last path separator of a string, for either separator style. */
static const char *last_separator(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *back = strrchr(path, '\\');
    return back && (!slash || back > slash) ? back : slash;
}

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
        {
            TvMovieUpscaleFn up_fn = NULL;
            if (front->texture_mode >= 2 && tv_ai_scale_level_4x_available())
                up_fn = tv_ai_scale_level_4x;
            else if (front->texture_mode > 0)
                up_fn = tv_ai_scale_2x;
            tv_movie_set_upscaler(up_fn);
            result = tv_movie_play(movie, renderer, sound, front->sound_volume);
        }
    }
    tv_movie_free(movie);
    free(path);
    return result;
}

/* Profiling timestamps (TV_PROFILE=1) for the waits the bug list tracks:
   the level load, the factor switch and the shutdown teardown. */
#define PROFILE_STEP(name) \
    do { if (tv_texture_profile()) \
        fprintf(stderr, "[profile] %8.1f ms %s\n", tv_texture_profile_ms(), name); } while (0)

/* The classic shield bar (the fallback HUD when the HUD setting is off and
   fighters or tanks are simulated). */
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

static const TvFighter *tunnel_object_pose(const TvObjects *objects, const TvFighter *fighters,
                                           const TvTank *tanks, size_t index, TvFighter *scratch)
{
    const TvObject *obj = &objects->objects[index];
    const TvObjectDefinition *def = &objects->definitions[obj->definition];
    if (obj->strength <= 0) return NULL;
    if (tanks && tanks[index].pose.enabled) return &tanks[index].pose;
    if (fighters && fighters[index].enabled) return &fighters[index];
    if (def->logic == 16 || def->logic == 7) return NULL;
    *scratch = (TvFighter){
        .enabled = 1,
        .x = (obj->x + (double)def->offset_x) / 1048576.0,
        .y = (obj->y + (double)def->offset_y) / 1048576.0,
        .z = (obj->z + (double)def->offset_z) / 1048576.0,
        .yaw = obj->yaw * (6.28318530717958647692 / 65536.0),
        .pitch = -obj->pitch * (6.28318530717958647692 / 65536.0)
    };
    return scratch;
}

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
        TvFighter scratch;
        const TvFighter *pose = tunnel_object_pose(scene->enemies, scene->fighters, scene->tanks, n, &scratch);
        if (pose && fabs(pose->z - scene->player->z) < 5
            && !tv_model_scene_draw_flight_object(scene->enemy_models, renderer, scene->terrain,
                scene->enemies, n, slice, pose)) return 0;
    }
    return tv_effects_draw(scene->effects, renderer, slice, 0)
        && (!scene->third_person || tv_model_scene_draw_player(scene->models, renderer, scene->terrain,
                                                               scene->player, slice))
        && tv_draw_player_projectiles(renderer, scene->models, scene->terrain, slice, scene->weapon);
}

static int tunnel_shot_collision(void *context, const TvFlightCamera *previous,
                                  TvFlightCamera *position, int32_t damage)
{
    return tv_tunnel_projectile_hit(context, previous, position, damage);
}

typedef struct {
    const TvTerrain *terrain;
    const TvTerrainAtlas *atlas;
    SDL_Texture *sky;
    TvModelScene *models;
    const TvObjects *objects;
    const TvFighter *fighters;
    const TvTank *tanks;
} FrontendPreview;

static int preview_point_in_cave(const TvTerrain *terrain, double x, double z)
{
    int cx = (int)floor(x), cz = (int)floor(z);
    int solid = 0;
    for (int dz = -4; dz <= 4; dz += 2) {
        for (int dx = -4; dx <= 4; dx += 2) {
            if (dx == 0 && dz == 0) continue;
            if (tv_cave_solid_tile(terrain, cx + dx, cz + dz)) ++solid;
        }
    }
    return solid >= 8;
}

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
        double radius = 0, min_y = 0, max_y = 0, yaw = front->time * 6.283185307179586 / 4;
        size_t i;
        TvFlightCamera eye = {.width = viewport.w, .height = viewport.h, .near_clip = .002};
        TvPickups pickups = {0};
        TvEnemyShots shots = {0};
        TvWorldSpace space = TV_SPACE_SURFACE;
        if (!model) goto done;
        for (i = 0; i < model->vertex_count; ++i) {
            const TvModelVertex *v = &model->vertices[i];
            double vy = (double)v->y / model->scale / 16.0;
            if (i == 0 || vy < min_y) min_y = vy;
            if (i == 0 || vy > max_y) max_y = vy;
            radius = fmax(radius, hypot(hypot(v->x, v->y), v->z) / model->scale / 16);
        }
        radius = fmax(radius, .02);
        {
            double target_x = tv_world_offset_to_map(obj->x, def->offset_x);
            double target_z = tv_world_offset_to_map(obj->z, def->offset_z);
            double pose_y = tv_terrain_height(p->terrain, target_x, target_z)
                          + def->offset_y / 1048576.0;
            if (p->fighters && p->fighters[front->report_object].enabled) {
                target_x = p->fighters[front->report_object].x;
                target_z = p->fighters[front->report_object].z;
                pose_y = p->fighters[front->report_object].y;
            } else if (p->tanks && p->tanks[front->report_object].pose.enabled) {
                target_x = p->tanks[front->report_object].pose.x;
                target_z = p->tanks[front->report_object].pose.z;
                pose_y = p->tanks[front->report_object].pose.y;
            }
            double target_y = pose_y + 0.5 * (min_y + max_y);
            double dist = 2.0 * radius;
            double cam_ground, mid_ground, min_eye_y;
            if (preview_point_in_cave(p->terrain, target_x, target_z)) {
                space = TV_SPACE_CAVE;
                dist = fmin(dist, 1.8);
            }
            eye.x = target_x - dist * sin(yaw);
            eye.z = target_z - dist * cos(yaw);
            cam_ground = tv_terrain_height(p->terrain, eye.x, eye.z);
            mid_ground = tv_terrain_height(p->terrain, 0.5 * (eye.x + target_x), 0.5 * (eye.z + target_z));
            min_eye_y = fmax(cam_ground, mid_ground) + fmax(0.10, 0.35 * radius);
            eye.y = fmax(target_y + radius * 0.85, min_eye_y);
            if (space == TV_SPACE_CAVE) {
                double roof = tv_cave_ceiling(p->terrain, eye.x, eye.z) - 0.12;
                if (eye.y > roof) eye.y = fmax(cam_ground + 0.08, roof);
            }
            eye.yaw = yaw;
            eye.pitch = -atan2(eye.y - target_y, dist);
        }
        ok = tv_flight_draw_view(renderer, p->terrain, p->atlas, p->sky, p->models, p->objects,
            NULL, NULL, &pickups, &eye, p->fighters, p->tanks, &shots, 0, &eye, NULL, 0, space, -1, NULL, NULL, NULL, NULL, 0);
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
    SDL_Renderer *renderer;
    const char *title;
    const char *last_stage;
    Uint64 last_present_ms;
} LoadProgressState;

static void draw_loading_progress(const char *stage, int current, int total, void *userdata)
{
    LoadProgressState *st = userdata;
    SDL_Renderer *renderer = st ? st->renderer : NULL;
    int lw = 0, lh = 0;
    if (!renderer) return;
    Uint64 now = SDL_GetTicks();
    int stage_changed = !st->last_stage || !stage || strcmp(st->last_stage, stage) != 0;
    if (!stage_changed && current > 0 && current < total && now - st->last_present_ms < 33)
        return;
    st->last_stage = stage;
    st->last_present_ms = now;
    SDL_PumpEvents();
    if (!SDL_GetCurrentRenderOutputSize(renderer, &lw, &lh)) return;

    float ls = (float)fmin(lw / 1280.0, lh / 720.0);
    const char *title = (st->title && st->title[0]) ? st->title : "LOADING LEVEL";
    float title_w = (float)strlen(title) * 21.0f * ls;
    float bar_w = 500.0f * ls;
    float bar_h = 18.0f * ls;
    float bar_x = lw * 0.5f - bar_w * 0.5f;
    float bar_y = lh * 0.5f + 16.0f * ls;
    float frac = (total > 0) ? (float)current / (float)total : 0.0f;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;

    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)) return;
    tv_hud_draw_text(renderer, lw * 0.5f - title_w * 0.5f, lh * 0.5f - 36.0f * ls,
                     3.0f * ls, title, (SDL_Color){226, 137, 65, 255});

    /* Progress bar track + border + amber fill. */
    SDL_FRect border = {bar_x - 2.0f * ls, bar_y - 2.0f * ls, bar_w + 4.0f * ls, bar_h + 4.0f * ls};
    SDL_FRect track = {bar_x, bar_y, bar_w, bar_h};
    SDL_FRect fill = {bar_x + 2.0f * ls, bar_y + 2.0f * ls,
                      (bar_w - 4.0f * ls) * frac, bar_h - 4.0f * ls};
    SDL_SetRenderDrawColor(renderer, 140, 96, 48, 255);
    SDL_RenderFillRect(renderer, &border);
    SDL_SetRenderDrawColor(renderer, 20, 20, 24, 255);
    SDL_RenderFillRect(renderer, &track);
    if (fill.w > 0.5f) {
        SDL_SetRenderDrawColor(renderer, 226, 137, 65, 255);
        SDL_RenderFillRect(renderer, &fill);
    }

    if (stage && stage[0]) {
        char sub[128];
        if (total > 0)
            SDL_snprintf(sub, sizeof(sub), "%s  %d / %d  (%d%%)",
                         stage, current, total, (int)(frac * 100.0f + 0.5f));
        else
            SDL_snprintf(sub, sizeof(sub), "%s", stage);
        float sub_scale = 1.6f * ls;
        float sub_w = (float)strlen(sub) * 7.0f * sub_scale;
        tv_hud_draw_text(renderer, lw * 0.5f - sub_w * 0.5f, bar_y + bar_h + 14.0f * ls,
                         sub_scale, sub, (SDL_Color){172, 216, 164, 255});
    }
    SDL_RenderPresent(renderer);
}

static double gamepad_axis_deadzone(SDL_Gamepad *pad, SDL_GamepadAxis axis, double deadzone)
{
    double raw = pad ? SDL_GetGamepadAxis(pad, axis) / 32767.0 : 0.0;
    double mag = fabs(raw);
    if (mag <= deadzone) return 0.0;
    double scaled = (mag - deadzone) / (1.0 - deadzone);
    if (scaled > 1.0) scaled = 1.0;
    return raw < 0.0 ? -scaled : scaled;
}

static SDL_Gamepad *gamepad_open_first(void)
{
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    SDL_Gamepad *pad = NULL;
    if (ids) {
        for (int i = 0; i < count && !pad; ++i)
            pad = SDL_OpenGamepad(ids[i]);
        SDL_free(ids);
    }
    return pad;
}

static void weapon_cycle(TvPlayerWeapon *weapon, int dir)
{
    int cur = (int)weapon->selected;
    for (int step = 1; step <= 7; ++step) {
        int next = (cur + dir * step + 7 * 4) % 7;
        if (tv_weapon_ammo(weapon, (TvGun)next)) {
            weapon->selected = (TvGun)next;
            return;
        }
    }
}

static void gamepad_rumble(SDL_Gamepad *pad, Uint16 low, Uint16 high, Uint32 ms)
{
    if (pad) SDL_RumbleGamepad(pad, low, high, ms);
}

static int tv_texture_series(const char *name, const char *prefix)
{
    size_t length = strlen(prefix);
    if (SDL_strncasecmp(name, prefix, length)) return 0;
    name += length;
    if (*name < '0' || *name > '9') return 0;
    while (*name >= '0' && *name <= '9') ++name;
    return !SDL_strcasecmp(name, ".RAW");
}

/* Terminal Velocity natural ground texture families for smooth terrain. */
static int tv_natural_ground_texture(const char *name)
{
    if (!SDL_strncasecmp(name, "ART\\", 4)) name += 4;
    return tv_texture_series(name, "MARK") || tv_texture_series(name, "CANYON")
        || tv_texture_series(name, "LAVA") || tv_texture_series(name, "TEXT")
        || tv_texture_series(name, "ASTRO")
        || !SDL_strcasecmp(name, "GOODSAND.RAW") || !SDL_strcasecmp(name, "GBUBBLE.RAW");
}

int tv_game_run(int argc, char **argv)
{
    tv_terrain_set_ground_predicate(tv_natural_ground_texture);
    const char *path = "TV/CDROM.POD", *output = NULL;
    /* The game data root switches to the OS-shared data directory unless
       --pod points elsewhere (bug list feature 2); `pod_path` owns the
       allocated archive path. */
    char *pod_path = NULL;
    int pod_argument = 0;
    const char *level_name = "ARTIC.LVL";
    TvCampaign campaign = {0};
    TvWarmup warm = {0};
    int choosing_episode = 0;
    TvModList mods = {0};
    char mods_dir[512] = "";
    TvEditor *editor = NULL;
    int editor_active = 0;
    int editor_playtest = 0;
    double editor_exit_guard = 0.0;
    TvPilotProfile profile = {0};
    int reload_level = 0, load_reason = 0, check_level = 0, loading_level = 0;
    int menu_started = 0, menu_start = 0;
    int check_startup = 0;
    int check_portals = 0, check_models = 0, check_terrain_buffer = 0;
    int saved_sound = 100, saved_music = 100;
    int desktop_width = 0, desktop_height = 0;
    char previous_briefing[64] = "";
    char *startup_path = NULL;
    char save_dir[512] = "";
    char save_fallback_dir[512] = "";
    int last_save_slot = -1;
    TvSaveState pending_load = {0};
    int has_pending_load = 0;
    int32_t campaign_air = 0, campaign_ground = 0, campaign_green = 0;
    TvDebrief game_over_partial = {0};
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
    SDL_Gamepad *gamepad = NULL;
    int gamepad_stick_x = 0, gamepad_stick_y = 0;
    int gamepad_lt_down = 0, gamepad_rt_down = 0;
    char controls_dir[512] = "";
    int prev_shields = 65535;
    double prev_bomb_flash = 0;
    TvFlightControls flight_controls = {0};
    TvFlightOffset surface_offset = {0};
    TvCinematic cinema = {0};
    SDL_Keycode cinematic_skip_key = SDLK_UNKNOWN;
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    TvGpuScene *gpu_scene = NULL;
    int software_check = 0;
    const char *texture_cache = NULL;
    TvTerrainAtlas *atlas = NULL;
    SDL_Texture *sky = NULL;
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
    TvTunnelScene *other_tunnels = NULL;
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
                            .objects = &objects, .pickups = &surface_pickups, .weapon = &weapon};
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
        else if (!strcmp(argv[i], "--no-ao")) tv_flight_view_set_ambient_occlusion(0);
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
        else if (!strcmp(argv[i], "--pod") && i + 1 < argc) { path = argv[++i]; pod_argument = 1; }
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
    /* The game data installation (bug list feature 2): without an explicit
       --pod archive the data loads from the OS-shared data directory
       (~/.local/share/Velocitor and its Windows/macOS equivalents). The
       legacy TV/ folder next to the program keeps working; the install
       flow runs only when neither has the data yet. */
    if (!pod_argument) {
        int installed = tv_install_data_present();
        {
#ifdef TV_FLIGHT_CHECK
            int interactive = !standalone_check && !pilot_enabled;
#else
            int interactive = 1;
#endif
            if (!installed && !interactive && tv_install_data_at("TV")) {
                /* Headless checks/pilot keep reading the repo's local TV/ folder directly. */
                installed = 2;
            } else if (!installed && interactive) {
                /* Interactive launches always install into the OS data directory
                   (~/.local/share/Velocitor or %AppData%\Velocitor): first try
                   a local TV/ folder if present, otherwise open the SDL3 dialog flow. */
                char *target = tv_install_data_path();
                if (target && tv_install_from_folder("TV", target))
                    installed = tv_install_data_present();
                SDL_free(target);
                if (!installed && tv_install_run(NULL))
                    installed = tv_install_data_present();
            }
        }
        if (installed) {
            char *root = installed == 2 ? SDL_strdup("TV") : tv_install_data_path();
            if (root) {
                size_t size = strlen(root) + sizeof("/CDROM.POD");
                char *archive = malloc(size);
                if (archive) {
                    snprintf(archive, size, "%s/CDROM.POD", root);
                    pod_path = archive;
                    path = pod_path;
                } else fprintf(stderr, "Cannot allocate the data archive path\n");
                SDL_free(root);
            }
        }
    }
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
        SDL_strlcpy(save_fallback_dir, directory, sizeof(save_fallback_dir));
        i = tv_campaign_load(directory, &campaign);
        SDL_free(directory);
        if (!i) goto done;
        {
            const char *env_save = SDL_getenv("TV_SAVE_DIR");
            if (env_save && *env_save) {
                SDL_strlcpy(save_dir, env_save, sizeof(save_dir));
            } else {
                char *pref = SDL_GetPrefPath("Velocitor", "Velocitor");
                if (pref) {
                    SDL_strlcpy(save_dir, pref, sizeof(save_dir));
                    SDL_free(pref);
                } else {
                    SDL_strlcpy(save_dir, save_fallback_dir, sizeof(save_dir));
                }
            }
        }
#ifdef TV_FLIGHT_CHECK
        if (pilot_level) {
            int found = 0;
            for (size_t episode = 0; episode < TV_CAMPAIGN_MAX_EPISODES && !found; ++episode)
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
            for (size_t episode = 0; episode < TV_CAMPAIGN_MAX_EPISODES && !found; ++episode)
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
    SDL_SetAtomicInt(&warm.paused, 1);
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
    LoadProgressState load_progress = {renderer, "LOADING LEVEL", NULL, 0};
    if (!menu_start) {
    printf("Loading level: %s\n", level_name);
    if (renderer) {
        /* Show live progress during level load & AI upscaling instead of a frozen frame. */
        draw_loading_progress("PREPARING LEVEL DATA", 0, 0, &load_progress);
        tv_terrain_atlas_set_progress(draw_loading_progress, &load_progress);
        tv_model_scene_set_progress(draw_loading_progress, &load_progress);
    }
    if (!tv_terrain_load_level(path, level_name, terrain) || !tv_mission_load(path, level_name, &mission)
        || !tv_objects_load(path, level_name, &objects)
        || !tv_objects_validate_targets(&objects, &mission)) goto done;
    terrain->bounded = editor_active;
    if (!tv_terrain_smooth(terrain)) goto done;
    terrain->smooth_enabled = smooth_terrain;
    if (!editor_active) tv_game_apply_difficulty(&objects, profile.difficulty);
    if (fog_enabled && !tv_terrain_load_fog(path, level_name, terrain)) goto done;
    camera = tv_flight_spawn(&mission, terrain);
    surface_offset = (TvFlightOffset){0};
    tv_frontend_init(&front, &objects);
    front.profile = profile;
    front.test_campaign = test_mode ? &campaign : NULL;
    front.has_hidden_episode = campaign.has_hidden;
    front.sound_volume = saved_sound;
    front.music_volume = saved_music;
    front.desktop_width = desktop_width;
    front.desktop_height = desktop_height;
    front.has_next = tv_campaign_has_next(&campaign);
    if (tv_mods_dir_path(save_dir, mods_dir, sizeof(mods_dir)))
        tv_mods_scan(mods_dir, &mods);
    front.mods = &mods;
    tv_frontend_set_save_dirs(&front, save_dir, save_fallback_dir);
    front.last_save_slot = last_save_slot;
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
    front.has_hidden_episode = campaign.has_hidden;
        front.sound_volume = saved_sound;
        front.music_volume = saved_music;
        front.desktop_width = desktop_width;
        front.desktop_height = desktop_height;
        front.has_next = tv_campaign_has_next(&campaign);
        if (tv_mods_dir_path(save_dir, mods_dir, sizeof(mods_dir)))
        tv_mods_scan(mods_dir, &mods);
    front.mods = &mods;
    tv_frontend_set_save_dirs(&front, save_dir, save_fallback_dir);
        front.last_save_slot = last_save_slot;
        tv_terrain_atlas_set_progress(NULL, NULL);
    tv_model_scene_set_progress(NULL, NULL);
    loading_level = 0;
        if (frontend_enabled && !check_frontend && !pilot_enabled && !check && !output
            && front.version[0])
            tv_updater_start_check(front.version);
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
        SDL_HideCursor();
        if (SDL_InitSubSystem(SDL_INIT_GAMEPAD))
            gamepad = gamepad_open_first();
        {
            SDL_DisplayID display = SDL_GetDisplayForWindow(window);
            const SDL_DisplayMode *desktop = display ? SDL_GetDesktopDisplayMode(display) : NULL;
            if (desktop) {
                desktop_width = desktop->w;
                desktop_height = desktop->h;
            }
        }
        {
            int prepare = 1;
#ifdef TV_FLIGHT_CHECK
            prepare = pilot_enabled || texture_cache != NULL || !standalone_check;
#endif
            if (prepare) {
                char *preferences = texture_cache ? SDL_strdup(texture_cache) : SDL_GetPrefPath("Velocitor", "Velocitor");
                int ready = preferences && tv_texture_init(preferences);
                if (preferences)
                    SDL_strlcpy(controls_dir, preferences, sizeof(controls_dir));
                /* The MSAA/anisotropy filter levels, raytracing preset and draw
                   distance load from the persisted settings. */
                tv_flight_view_set_filter(tv_filter_msaa_load(), tv_filter_anisotropy_load());
                tv_flight_view_set_raytracing(tv_raytracing_mode_load());
                tv_flight_set_draw_distance(tv_draw_distance_load());
                if (!(check || check_tunnel || check_afterburner || check_performance
                      || check_widescreen || check_cinematics || check_startup
                      || check_frontend || check_boss || check_level || check_portals
                      || check_models || check_terrain_buffer || check_fullscreen || output)) {
                    int res_w = 0, res_h = 0;
                    tv_resolution_load(&res_w, &res_h);
                    if (res_w > 0 && res_h > 0)
                        apply_window_resolution(window, res_w, res_h);
                }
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
    front.ui_mode = tv_ui_mode_load();
    front.hud_mode = tv_hud_mode_load();
    front.texture_mode = tv_texture_mode_load();
    front.filter_msaa = tv_flight_view_filter_msaa();
    front.filter_anisotropy = tv_flight_view_filter_anisotropy();
    front.raytracing_mode = tv_flight_view_raytracing();
    front.draw_distance = tv_flight_draw_distance();
    front.vsync = tv_vsync_load();
    tv_resolution_load(&front.resolution_width, &front.resolution_height);
    if (controls_dir[0]) tv_controls_load(controls_dir, &front.controls);
    front.desktop_width = desktop_width;
    front.desktop_height = desktop_height;
    {
        /* Session overrides for the A/B captures, like TV_AI_SCALE. */
        const char *mode = SDL_getenv("TV_UI_MODE");
        if (mode && *mode) front.ui_mode = !strcmp(mode, "stretch");
        mode = SDL_getenv("TV_HUD_MODE");
        if (mode && *mode) front.hud_mode = !strcmp(mode, "wide");
        mode = SDL_getenv("TV_RAYTRACING");
        if (mode && *mode) {
            int rt = (!strcmp(mode, "high") || !strcmp(mode, "2")) ? 2
                   : (!strcmp(mode, "medium") || !strcmp(mode, "1")) ? 1 : 0;
            front.raytracing_mode = rt;
            tv_flight_view_set_raytracing(rt);
        }
        mode = SDL_getenv("TV_VSYNC");
        if (mode && *mode) front.vsync = !strcmp(mode, "on") || !strcmp(mode, "1");
    }
    if (!check_performance)
        tv_gpu_scene_set_vsync(renderer, window, front.vsync);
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
        /* Vulkan everywhere (the macOS Metal backend was removed). */
        int gpu_driver = driver && !strcmp(driver, "vulkan");
        if (!software_check && (strcmp(name, "gpu") != 0 || !gpu_driver)) {
            fprintf(stderr, "GPU renderer unavailable (selected %s)\n", name); goto done;
        }
        printf("Renderer: %s (%s)\n", name, software_check ? "software" : "Vulkan");
        if (!software_check && !gpu_scene) {
            /* The scene preset follows the render mode: the quality preset
               carries 8x MSAA and 16x anisotropic filtering, the performance
               preset 4x and 8x; the native path carries the persisted filter
               settings (bug list 3). */
            tv_flight_view_scene_preset(renderer);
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
    if (!tv_sky_load_mode(path, level_name, renderer, terrain,
                          front.texture_mode, &sky)) goto done;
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
    tv_model_scene_set_texture_mode(front.texture_mode);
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
        for (n = 0; n < surface_pickups.count; ++n) {
            TvPickup *p = &surface_pickups.items[n];
            p->radius = pickup_radii[p->type];
            /* Match GAME.EXE (0x3fc46): non-tunnel .PUP pickups sit 2*radius
               above the terrain so level-editor floor coords don't bury them. */
            p->y = tv_terrain_height(terrain, p->x, p->z) + 2.0 * p->radius;
        }
    }
    {
        TvTunnelScene initial = {0};
        size_t n;
        if (!tv_tunnel_scene_load(&initial, path, level_name, 0, renderer, terrain, pickup_radii, profile.difficulty)) goto done;
        tv_tunnel_scene_swap(&initial, &tunnel, &tunnel_pickups, &tunnel_objects,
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
            if (!tv_tunnel_scene_load(&other_tunnels[n], path, level_name, n, renderer, terrain, pickup_radii, profile.difficulty))
                goto done;
    }
    if (check_pickups && (tunnel_pickups.count != 2 || tunnel_pickups.items[0].type != 6
                          || tunnel_pickups.items[1].type != 2)) {
        fprintf(stderr, "Unexpected Arctic tunnel pickup data\n"); goto done;
    }
    effects = tv_effects_load(startup_path, path, renderer, terrain);
    if (!effects) goto done;
    PROFILE_STEP("level: effects loaded");
    atlas = tv_terrain_atlas(renderer, terrain, fog_enabled,
                             front.texture_mode);
    if (!atlas) goto done;
    PROFILE_STEP("level: terrain atlas built");
    if (gpu_scene && gpu_terrain_enabled && !tv_upload_gpu_terrain(gpu_scene, terrain, atlas)) goto done;
    if (editor_active && editor) {
        if (!tv_pod_get_overlay()) tv_pickups_free(&surface_pickups);
        tv_editor_bind_level(editor, terrain, atlas, gpu_scene, &objects, &mission, level_name, 1);
        if (tv_editor_has_loaded_mod(editor))
            tv_editor_bind_tunnels(editor, &tunnel.portals);
    }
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
    tv_hud_bind_actors(&hud_state, fighters, tanks);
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
                || !tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models,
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
        || !tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera, fighters, tanks, &shots, third_person)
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
        tv_frontend_begin_level(&front, load_reason != 5
            && (load_reason != 2 || SDL_strcasecmp(previous_briefing, front.briefing_file)));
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
        if (!tv_tunnel_scene_draw_mouths(&tunnel, other_tunnels, tunnel_count, renderer, terrain, &camera)) goto done;
        SDL_RenderPresent(renderer);
        printf("Level loaded and rendered: %s (%zu objects, %zu tunnels)\n",
               level_name, objects.object_count, tunnel.portals.count);
        ok = 1; goto done;
    }
    tv_terrain_atlas_set_progress(NULL, NULL);
    tv_model_scene_set_progress(NULL, NULL);
    loading_level = 0;
    if (check_portals) {
        if (!tv_check_surface_portal(renderer, terrain, atlas, sky, &tunnel, check_terrain_buffer)) goto done;
        ok = 1; goto done;
    }
    if (check_models) {
        if (!tv_check_surface_models(renderer, terrain, models, &objects, check_terrain_buffer)) goto done;
        ok = 1; goto done;
    }
    if (check_terrain_buffer) {
        if (!tv_check_gpu_terrain(renderer, terrain, atlas, sky, &camera, output)) goto done;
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
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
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
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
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
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models,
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
                        || !tv_flight_draw_view(renderer, terrain, atlas, sky, models, &objects,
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
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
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
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)
                || !tv_render_read_rgba(renderer, NULL, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot restore building test frame: %s\n", SDL_GetError()); goto done;
            }
        }
        {
            TvFlightCamera rolled = camera;
            size_t sky_changed = 0;
            rolled.roll = 0.6;
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &rolled,
                             fighters, tanks, &shots, third_person)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read banked flight frame: %s\n", SDL_GetError()); goto done;
            }
            for (p = 0; p < WIDTH * 100; ++p)
                if (memcmp(before + p * 4, after + p * 4, 4)) ++sky_changed;
            if (sky_changed < 1000 || (after[0] == 0 && after[1] == 0 && after[2] == 0)) {
                fprintf(stderr, "Banked sky was not rendered correctly\n"); goto done;
            }
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)) goto done;
        }
        {
            TvFlightCamera inverted = camera;
            inverted.pitch = 3.141592653589793;
            inverted.y += 3;
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &inverted,
                             fighters, tanks, &shots, third_person)
                || !tv_render_read_rgba(renderer, NULL, after, WIDTH * 4)) {
                fprintf(stderr, "Cannot read inverted flight frame: %s\n", SDL_GetError()); goto done;
            }
            if (after[(WIDTH * (HEIGHT - 1) + WIDTH - 1) * 4] == 0
                && after[(WIDTH * (HEIGHT - 1) + WIDTH - 1) * 4 + 1] == 0
                && after[(WIDTH * (HEIGHT - 1) + WIDTH - 1) * 4 + 2] == 0) {
                fprintf(stderr, "Inverted flight frame has an unrendered sky corner\n"); goto done;
            }
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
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
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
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
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
                             fighters, tanks, &shots, third_person)
                || !tv_render_read_rgba(renderer, NULL, before, WIDTH * 4)) {
                fprintf(stderr, "Cannot restore HUD test frame: %s\n", SDL_GetError()); goto done;
            }
        }
        if (third_person) {
            size_t ship_pixels = 0;
            if (!tv_flight_draw(renderer, terrain, atlas, sky, models, &objects, pickup_models, &pickup_object_list, &surface_pickups, &camera,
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
        if (!tv_flight_draw_view(renderer, terrain, atlas, sky, models, &objects, pickup_models,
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
            if (!tv_flight_draw_view(renderer, terrain, atlas, sky, models, &objects, pickup_models,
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
    if (has_pending_load) {
        if (!tv_savegame_apply(&pending_load, &camera, &speed, &third_person, &health,
                               &weapon, &afterburner, &route, &mission, &objects,
                               fighters, tanks, &surface_pickups, pickup_radii,
                               terrain, found_tunnels, tunnel_count, &tunnels_found))
            goto done;
        if (test_mode) afterburner.unlimited = 1;
        actual_speed = speed;
        TvFlightCamera start = tv_flight_spawn(&mission, terrain);
        surface_offset.x = remainder(camera.x - start.x, TV_MAP_SIZE);
        surface_offset.z = remainder(camera.z - start.z, TV_MAP_SIZE);
        campaign_air = pending_load.total_air;
        campaign_ground = pending_load.total_ground;
        campaign_green = pending_load.total_green;
        hud_state.waypoint = route.waypoint;
        world_space = TV_SPACE_SURFACE;
        cinema.phase = TV_CINEMATIC_FLIGHT;
        status_notice = "GAME LOADED";
        status_notice_time = 2.0;
        has_pending_load = 0;
        load_reason = 0;
    }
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
    if (!frontend_enabled || editor_active) tv_warm_stop(&warm);
    else SDL_SetAtomicInt(&warm.paused, 0);
#ifdef TV_FLIGHT_CHECK
    if (record_path && !recording) {
        recording = tv_test_recording_open(record_path, renderer, audio, !pilot_enabled);
        if (!recording) goto done;
    }
#endif
    chase = (TvChaseCamera){0};
    last = fps_start = SDL_GetPerformanceCounter();
    while (running) {
        int choosing = frontend_enabled && !editor_active
            && (front.screen == TV_FRONT_DIFFICULTY || front.screen == TV_FRONT_PILOT);
        if (warm.thread && (!frontend_enabled || editor_active))
            tv_warm_stop(&warm);
        else if (warm.thread && (warm.preset != front.texture_mode || front.screen == TV_FRONT_MAIN
            || front.screen == TV_FRONT_PLAY || front.screen == TV_FRONT_EPISODES
            || front.screen == TV_FRONT_CUSTOM_EPISODES)) SDL_SetAtomicInt(&warm.cancel, 1);
        if (choosing && (!choosing_episode || warm.preset != front.texture_mode)) {
            if (front.draft.is_custom && front.draft.custom_mod_index < mods.count) {
                const TvModEpisode *mod = &mods.items[front.draft.custom_mod_index];
                tv_warm_start(&warm, &mod->vox, path, mod->path, front.texture_mode);
            } else if (front.draft.episode < TV_CAMPAIGN_MAX_EPISODES) {
                TvCampaign base = {0};
                const TvCampaign *selected = &campaign;
                if (campaign.custom_standalone) {
                    tv_campaign_load(save_fallback_dir, &base);
                    selected = &base;
                }
                tv_warm_start(&warm, &selected->episodes[front.draft.episode], path, NULL, front.texture_mode);
                tv_campaign_free(&base);
            }
        }
        choosing_episode = choosing;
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
        int entering_text = editor_active
            || (frontend_enabled
                && ((front.screen == TV_FRONT_PILOT && front.selection < 2)
                    || (front.screen == TV_FRONT_SAVE && front.save_editing)
                    || front.screen == TV_FRONT_WISDOM));
        if (entering_text != SDL_TextInputActive(window)
            && !(entering_text ? SDL_StartTextInput(window) : SDL_StopTextInput(window))) {
            fprintf(stderr, "Cannot change pilot text input: %s\n", SDL_GetError()); goto done;
        }
        if (frontend_enabled && front.screen == TV_FRONT_FLIGHT
            && cinema.phase == TV_CINEMATIC_FLIGHT && health.shields <= 0) {
            if (editor_playtest && editor) {
                tv_editor_end_playtest(editor);
                health.invulnerable = test_mode;
                editor_playtest = 0;
                editor_active = 1;
                tunnel.active = 0;
                world_space = TV_SPACE_SURFACE;
                flight_controls = (TvFlightControls){0};
                tv_weapon_clear_projectiles(&weapon);
                shots.count = 0;
                accumulator = 0;
                afterburner.active = 0;
                if (audio) tv_audio_stop_effects(audio);
                if (!front.gamepad_active) SDL_ShowCursor();
                SDL_StartTextInput(window);
                last = SDL_GetPerformanceCounter();
                continue;
            }
            game_over_partial = (TvDebrief){0};
            debrief_objects(&game_over_partial, &objects);
            debrief_objects(&game_over_partial, &tunnel_objects);
            for (size_t n = 0; n < tunnel_count; ++n) debrief_objects(&game_over_partial, &other_tunnels[n].objects);
            tv_frontend_game_over(&front);
            flight_controls = (TvFlightControls){0};
            tv_weapon_clear_projectiles(&weapon);
            shots.count = 0;
            accumulator = 0;
            afterburner.active = 0;
            if (audio) tv_audio_stop_effects(audio);
        }
        if (frontend_enabled && front.screen == TV_FRONT_FLIGHT && cinema.phase == TV_CINEMATIC_COMPLETE) {
            if (editor_playtest && editor) {
                tv_editor_end_playtest(editor);
                health.invulnerable = test_mode;
                editor_playtest = 0;
                editor_active = 1;
                tunnel.active = 0;
                world_space = TV_SPACE_SURFACE;
                cinema.phase = TV_CINEMATIC_FLIGHT;
                flight_controls = (TvFlightControls){0};
                tv_weapon_clear_projectiles(&weapon);
                shots.count = 0;
                accumulator = 0;
                afterburner.active = 0;
                if (audio) tv_audio_stop_effects(audio);
                if (!front.gamepad_active) SDL_ShowCursor();
                SDL_StartTextInput(window);
                last = SDL_GetPerformanceCounter();
                continue;
            }
            TvDebrief stats = {.tunnels = tunnels_found};
            debrief_objects(&stats, &objects);
            debrief_objects(&stats, &tunnel_objects);
            for (size_t n = 0; n < tunnel_count; ++n) debrief_objects(&stats, &other_tunnels[n].objects);
            campaign_air += (int32_t)stats.air;
            campaign_ground += (int32_t)stats.ground;
            campaign_green += (int32_t)stats.organic;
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
                /* Two DOWN steps move from the music volume onto the
                   textures line; RETURN toggles the AI upscaling on. */
                if (!frontend_check_key(SDLK_DOWN) || !frontend_check_key(SDLK_DOWN)) goto done;
                key = SDLK_RETURN; frontend_stage = 60;
            } else if (frontend_stage == 60 && front.screen == TV_FRONT_OPTIONS) {
                if (front.texture_mode != 1) {
                    fprintf(stderr, "Texture option was not applied\n"); goto done;
                }
                /* Escape returns from the options screen to the main menu. */
                key = SDLK_ESCAPE; frontend_stage = 7;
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
                /* Resume Game (1) -> Save (2) -> Load (3) -> Level Selection (4). */
                if (!frontend_check_key(SDLK_DOWN) || !frontend_check_key(SDLK_DOWN)) goto done;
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
                if (!engine_pickups_insert(&surface_pickups, &restore)) goto done;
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
        if (frontend_enabled && front.screen == TV_FRONT_MAIN && !check_frontend) {
            TvUpdateInfo update_info;
            if (tv_updater_poll(&update_info)) {
                char msg[256];
                SDL_ShowCursor();
                if (tv_updater_can_self_update()) {
                    static const SDL_MessageBoxButtonData buttons[2] = {
                        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Later"},
                        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Update now"}
                    };
                    SDL_MessageBoxData box = {
                        .flags = SDL_MESSAGEBOX_INFORMATION,
                        .window = window,
                        .title = "Update available",
                        .message = msg,
                        .numbuttons = 2,
                        .buttons = buttons
                    };
                    int choice = 0;
                    SDL_snprintf(msg, sizeof(msg),
                        "Velocitor %s is available (current: %s).\n\n"
                        "Download and install the update now?",
                        update_info.version, front.version);
                    if (SDL_ShowMessageBox(&box, &choice) && choice == 1) {
                        int uw = 0, uh = 0;
                        char err[256] = "";
                        if (SDL_GetCurrentRenderOutputSize(renderer, &uw, &uh)) {
                            float us = (float)fmin(uw / 1280.0, uh / 720.0);
                            float tw = (float)strlen("UPDATING VELOCITOR") * 21 * us;
                            if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer)
                                && tv_hud_draw_text(renderer, uw / 2.0f - tw / 2, uh / 2.0f - 10 * us,
                                                    3 * us, "UPDATING VELOCITOR", (SDL_Color){226, 137, 65, 255}))
                                SDL_RenderPresent(renderer);
                        }
                        if (tv_updater_apply(&update_info, err, sizeof(err))) {
                            running = 0;
                        } else {
                            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Update failed",
                                                     err[0] ? err : "Could not install the update.", window);
                        }
                    }
                } else {
                    SDL_snprintf(msg, sizeof(msg),
                        "Velocitor %s is available (current: %s).\n\n"
                        "Running a local build; download the latest release from GitHub to update.",
                        update_info.version, front.version);
                    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Update available", msg, window);
                }
                SDL_HideCursor();
                last = SDL_GetPerformanceCounter();
            }
        }
        if (editor_exit_guard > 0.0) {
            editor_exit_guard -= dt;
            if (editor_exit_guard < 0.0) editor_exit_guard = 0.0;
        }
        if (editor_active && editor) tv_editor_input_begin(editor);
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) { running = 0; break; }
            if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
                if (!gamepad) gamepad = SDL_OpenGamepad(event.gdevice.which);
                continue;
            }
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                if (gamepad && SDL_GetGamepadID(gamepad) == event.gdevice.which) {
                    tv_frontend_track_input(&front, &event);
                    gamepad_stick_x = gamepad_stick_y = 0;
                    gamepad_lt_down = gamepad_rt_down = 0;
                    SDL_CloseGamepad(gamepad);
                    gamepad = gamepad_open_first();
                }
                continue;
            }
            if (front.gamepad_active && event.type == SDL_EVENT_MOUSE_MOTION &&
                !event.motion.xrel && !event.motion.yrel) continue;
            tv_frontend_track_input(&front, &event);
            if (editor_active && editor) {
                tv_editor_set_gamepad(editor, front.gamepad_active);
                tv_editor_handle_event(editor, &event);
                continue;
            }
            if (frontend_enabled && front.screen != TV_FRONT_FLIGHT) {
                if (editor_exit_guard > 0.0
                    && (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN
                        || event.type == SDL_EVENT_KEY_DOWN))
                    continue;
                SDL_Event fev = event;
                int from_gamepad = 0;
                int osk_handled = 0;
                TvFrontendAction osk_action = TV_FRONT_NONE;
                if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                    if (tv_frontend_controls_gamepad_button(&front, (SDL_GamepadButton)event.gbutton.button, &osk_action)) {
                        osk_handled = 1;
                    } else if (tv_frontend_osk_button(&front, (SDL_GamepadButton)event.gbutton.button, &osk_action)) {
                        osk_handled = 1;
                    } else {
                        SDL_Keycode mapped = SDLK_UNKNOWN;
                        switch (event.gbutton.button) {
                        case SDL_GAMEPAD_BUTTON_DPAD_UP:    mapped = SDLK_UP; break;
                        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  mapped = SDLK_DOWN; break;
                        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  mapped = SDLK_LEFT; break;
                        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: mapped = SDLK_RIGHT; break;
                        case SDL_GAMEPAD_BUTTON_SOUTH:
                            mapped = front.save_confirm_delete ? SDLK_Y : SDLK_RETURN;
                            break;
                        case SDL_GAMEPAD_BUTTON_NORTH:
                            if (front.screen == TV_FRONT_SAVE || front.screen == TV_FRONT_LOAD)
                                mapped = SDLK_DELETE;
                            break;
                        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
                        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
                            if (front.screen == TV_FRONT_BRIEFING)
                                mapped = event.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER
                                    ? SDLK_PAGEUP : SDLK_PAGEDOWN;
                            break;
                        case SDL_GAMEPAD_BUTTON_EAST:
                        case SDL_GAMEPAD_BUTTON_START:      mapped = SDLK_ESCAPE; break;
                        case SDL_GAMEPAD_BUTTON_BACK:       mapped = SDLK_F1; break;
                        default: break;
                        }
                        if (mapped == SDLK_UNKNOWN) continue;
                        memset(&fev, 0, sizeof(fev));
                        fev.type = SDL_EVENT_KEY_DOWN;
                        fev.key.key = mapped;
                        from_gamepad = 1;
                    }
                } else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
                    if (tv_frontend_controls_gamepad_axis(&front, (SDL_GamepadAxis)event.gaxis.axis,
                                                          event.gaxis.value, &osk_action)) {
                        osk_handled = 1;
                    } else if (tv_frontend_controls_listening(&front)) {
                        continue;
                    } else {
                        SDL_Keycode mapped = SDLK_UNKNOWN;
                        double v = event.gaxis.value / 32767.0;
                        int dx = 0, dy = 0;
                        if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) {
                            int dir = v > 0.55 ? 1 : (v < -0.55 ? -1 : (fabs(v) < 0.30 ? 0 : gamepad_stick_x));
                            if (dir != gamepad_stick_x) {
                                gamepad_stick_x = dir;
                                dx = dir;
                                if (dir > 0) mapped = SDLK_RIGHT;
                                else if (dir < 0) mapped = SDLK_LEFT;
                            }
                        } else if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
                            int dir = v > 0.55 ? 1 : (v < -0.55 ? -1 : (fabs(v) < 0.30 ? 0 : gamepad_stick_y));
                            if (dir != gamepad_stick_y) {
                                gamepad_stick_y = dir;
                                dy = dir;
                                if (dir > 0) mapped = SDLK_DOWN;
                                else if (dir < 0) mapped = SDLK_UP;
                            }
                        }
                        if ((dx || dy) && tv_frontend_osk_move(&front, dx, dy))
                            continue;
                        if (mapped == SDLK_UNKNOWN) continue;
                        memset(&fev, 0, sizeof(fev));
                        fev.type = SDL_EVENT_KEY_DOWN;
                        fev.key.key = mapped;
                        from_gamepad = 1;
                    }
                }
                int ww, wh;
                int was_res_w = front.resolution_width;
                int was_res_h = front.resolution_height;
                int was_texture = front.texture_mode;
                int was_ui = front.ui_mode;
                int was_hud = front.hud_mode;
                int was_draw_dist = front.draw_distance;
                int was_msaa = front.filter_msaa;
                int was_anisotropy = front.filter_anisotropy;
                int was_rt = front.raytracing_mode;
                int was_vsync = front.vsync;
                TvControlBindings was_controls = front.controls;
                TvFrontendScreen was_screen = front.screen;
                TvFrontendAction action;
                SDL_GetWindowSize(window, &ww, &wh);
                if (osk_handled) {
                    action = osk_action;
                } else {
                    if (from_gamepad) front.held_key = SDLK_UNKNOWN;
                    action = tv_frontend_event(&front, &fev, ww, wh);
                    if (from_gamepad) front.held_key = SDLK_UNKNOWN;
                }
                if (!check_frontend && was_screen == TV_FRONT_GAME_OVER && front.screen == TV_FRONT_MAIN) {
                    tv_frontend_record_score(&front,
                        campaign_air + (int32_t)game_over_partial.air,
                        campaign_ground + (int32_t)game_over_partial.ground,
                        campaign_green + (int32_t)game_over_partial.organic);
                    campaign_air = campaign_ground = campaign_green = 0;
                    game_over_partial = (TvDebrief){0};
                }
                if (action == TV_FRONT_EXIT) running = 0;
                if (action == TV_FRONT_EDITOR && editor_exit_guard <= 0.0) {
                    if (!editor) editor = tv_editor_create(window, renderer, path, mods_dir);
                    if (editor) {
                        editor_active = 1;
                        editor_playtest = 0;
                        tv_pod_set_overlay(NULL);
                        tv_model_scene_set_load_all(1);
                        if (!front.gamepad_active) SDL_ShowCursor();
                        SDL_StartTextInput(window);
                        level_name = tv_editor_requested_theme_level(editor);
                        reload_level = 1;
                        goto release_level;
                    }
                }
                if (action == TV_FRONT_NEW_GAME) frontend_new_game = 1;
                if (action == TV_FRONT_NEXT_LEVEL) frontend_new_game = 2;
                if (action == TV_FRONT_SELECT_LEVEL && test_mode) frontend_new_game = 3;
                if (action == TV_FRONT_RETRY_LEVEL) frontend_new_game = 4;
                if (action == TV_FRONT_SAVE_GAME) {
                    if (tunnel.active || world_space == TV_SPACE_CAVE) {
                        SDL_strlcpy(front.save_error, "CANNOT SAVE IN TUNNEL!", sizeof(front.save_error));
                    } else {
                        TvSaveState snap;
                        char save_path[1024], level_music[40];
                        read_level_music(path, level_name, level_music, sizeof(level_music));
                        tv_savegame_capture(&snap, &campaign, profile.name, profile.callsign,
                                            front.save_description, profile.difficulty,
                                            &camera, speed, third_person, &health, &weapon,
                                            &afterburner, &route, &objects, fighters, tanks,
                                            &surface_pickups, found_tunnels, tunnel_count,
                                            level_music);
                        snap.total_air = campaign_air;
                        snap.total_ground = campaign_ground;
                        snap.total_green = campaign_green;
                        tv_savegame_slot_path(save_dir, front.save_slot, save_path, sizeof(save_path));
                        if (tv_savegame_write_file(save_path, &snap)) {
                            last_save_slot = front.save_slot;
                            front.last_save_slot = last_save_slot;
                            tv_frontend_refresh_saves(&front);
                            if (front.save_parent == TV_FRONT_FLIGHT) {
                                front.screen = TV_FRONT_FLIGHT;
                                flight_controls = (TvFlightControls){0};
                                accumulator = 0;
                                status_notice = "GAME SAVED";
                                status_notice_time = 2.0;
                            } else {
                                front.screen = TV_FRONT_PLAY;
                                front.selection = 1;
                            }
                        } else {
                            SDL_strlcpy(front.save_error, "UNABLE TO WRITE SAVE FILE!", sizeof(front.save_error));
                        }
                    }
                }
                if (action == TV_FRONT_LOAD_GAME) {
                    char save_path[1024];
                    if (tv_savegame_resolve_read(save_dir, save_fallback_dir, front.save_slot,
                                                 save_path, sizeof(save_path))
                        && tv_savegame_read_file(save_path, &pending_load)
                        && pending_load.info.episode < TV_CAMPAIGN_MAX_EPISODES
                        && pending_load.info.level_index >= 0
                        && (size_t)pending_load.info.level_index < campaign.episodes[pending_load.info.episode].entry_count) {
                        last_save_slot = front.save_slot;
                        front.last_save_slot = last_save_slot;
                        has_pending_load = 1;
                        frontend_new_game = 5;
                    } else {
                        SDL_strlcpy(front.save_error, "UNABLE TO LOAD SAVE FILE!", sizeof(front.save_error));
                    }
                }
                if (action == TV_FRONT_RESUME) {
                    cinematic_skip_key = front.held_key;
                    flight_controls = (TvFlightControls){0};
                    accumulator = 0;
                }
                if (action == TV_FRONT_SETTINGS) {
                    if (controls_dir[0]
                        && memcmp(&front.controls, &was_controls, sizeof(was_controls)) != 0)
                        tv_controls_save(controls_dir, &front.controls);
                    if (front.ui_mode != was_ui
                        || front.hud_mode != was_hud || front.texture_mode != was_texture
                        || front.draw_distance != was_draw_dist
                        || front.resolution_width != was_res_w
                        || front.resolution_height != was_res_h
                        || front.filter_msaa != was_msaa
                        || front.filter_anisotropy != was_anisotropy
                        || front.raytracing_mode != was_rt
                        || front.vsync != was_vsync) {
                        if (!tv_texture_settings_save(front.ui_mode, front.hud_mode,
                                                 front.texture_mode, front.filter_msaa,
                                                 front.filter_anisotropy,
                                                 front.raytracing_mode,
                                                 front.resolution_width, front.resolution_height,
                                                 front.draw_distance, front.vsync)) {
                            front.texture_mode = was_texture;
                            front.ui_mode = was_ui;
                            front.hud_mode = was_hud;
                            front.draw_distance = was_draw_dist;
                            front.resolution_width = was_res_w;
                            front.resolution_height = was_res_h;
                            front.filter_msaa = was_msaa;
                            front.filter_anisotropy = was_anisotropy;
                            front.raytracing_mode = was_rt;
                            front.vsync = was_vsync;
                            if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Render setting unavailable",
                                "Could not change the default render mode. The previous setting is still active.\n"
                                "See the application log for details.", window)) goto done;
                        }
                        tv_flight_view_set_filter(front.filter_msaa, front.filter_anisotropy);
                        tv_flight_view_set_raytracing(front.raytracing_mode);
                        tv_flight_set_draw_distance(front.draw_distance);
                        if (front.vsync != was_vsync)
                            tv_gpu_scene_set_vsync(renderer, window, front.vsync);
                    }
                    if (front.texture_mode != was_texture) SDL_SetAtomicInt(&warm.cancel, 1);
                    if (front.texture_mode != was_texture && atlas) {
                        /* The texture option applies immediately: the atlas
                           rebuilds and the GPU terrain re-uploads with the
                           new cell size, showing live upscaler progress. */
                        LoadProgressState rebuild_prog = {renderer, "UPDATING TEXTURES", NULL, 0};
                        tv_terrain_atlas_set_progress(draw_loading_progress, &rebuild_prog);
                        TvTerrainAtlas *rebuilt = tv_terrain_atlas(renderer, terrain, fog_enabled,
                                                              front.texture_mode);
                        tv_terrain_atlas_set_progress(NULL, NULL);
                        if (rebuilt) {
                            tv_terrain_atlas_free(atlas);
                            atlas = rebuilt;
                            if (gpu_scene && gpu_terrain_enabled && !tv_upload_gpu_terrain(gpu_scene, terrain, atlas))
                                goto done;
                            if (sky && !terrain->star_sky) {
                                SDL_Texture *new_sky = NULL;
                                if (tv_sky_load_mode(path, level_name, renderer, terrain,
                                                     front.texture_mode, &new_sky)) {
                                    terrain->light.enabled = skylight_enabled;
                                    if (!sunlight_enabled) terrain->light.sunlight = 0;
                                    tv_texture_destroy(sky);
                                    sky = new_sky;
                                }
                            }
                        } else {
                            front.texture_mode = was_texture;
                            if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Textures unavailable",
                                "Could not switch the level textures. The previous setting is still active.\n"
                                "See the application log for details.", window)) goto done;
                        }
                        tv_model_scene_set_texture_mode(front.texture_mode);
                    }
                    if (audio && !tv_audio_set_volume(audio, front.sound_volume, front.music_volume)) goto done;
                    if ((front.resolution_width != was_res_w || front.resolution_height != was_res_h)
                        && !apply_window_resolution(window, front.resolution_width, front.resolution_height))
                        goto done;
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
            /* Original DOS GAME.EXE hotkeys: F2 = Save Game, F3 = Restore Game,
               F6 = Quick Save (blocked inside tunnels/caves). */
            if (frontend_enabled && cinema.phase == TV_CINEMATIC_FLIGHT
                && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F2) {
                if (tunnel.active || world_space == TV_SPACE_CAVE) {
                    status_notice = "CANNOT SAVE IN TUNNEL!";
                    status_notice_time = 2.0;
                } else {
                    front.save_in_tunnel = 0;
                    tv_frontend_open_save(&front, TV_FRONT_FLIGHT);
                    front.held_key = SDLK_F2;
                    flight_controls = (TvFlightControls){0};
                    accumulator = 0;
                }
                continue;
            }
            if (frontend_enabled && cinema.phase == TV_CINEMATIC_FLIGHT
                && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F3) {
                tv_frontend_open_load(&front, TV_FRONT_FLIGHT);
                front.held_key = SDLK_F3;
                flight_controls = (TvFlightControls){0};
                accumulator = 0;
                continue;
            }
            if (frontend_enabled && cinema.phase == TV_CINEMATIC_FLIGHT
                && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F6) {
                if (tunnel.active || world_space == TV_SPACE_CAVE) {
                    status_notice = "CANNOT SAVE IN TUNNEL!";
                    status_notice_time = 2.0;
                } else if (last_save_slot >= 0 && last_save_slot < TV_SAVE_SLOTS) {
                    TvSaveSlotInfo existing = {0};
                    TvSaveState snap;
                    char save_path[1024], level_music[40];
                    const char *desc = "QUICKSAVE";
                    if (tv_savegame_resolve_read(save_dir, save_fallback_dir, last_save_slot,
                                                 save_path, sizeof(save_path))
                        && tv_savegame_read_header(save_path, &existing)
                        && existing.description[0])
                        desc = existing.description;
                    read_level_music(path, level_name, level_music, sizeof(level_music));
                    tv_savegame_capture(&snap, &campaign, profile.name, profile.callsign,
                                        desc, profile.difficulty, &camera, speed, third_person,
                                        &health, &weapon, &afterburner, &route, &objects,
                                        fighters, tanks, &surface_pickups, found_tunnels,
                                        tunnel_count, level_music);
                    snap.total_air = campaign_air;
                    snap.total_ground = campaign_ground;
                    snap.total_green = campaign_green;
                    tv_savegame_slot_path(save_dir, last_save_slot, save_path, sizeof(save_path));
                    status_notice = tv_savegame_write_file(save_path, &snap)
                        ? "QUICK SAVED" : "SAVE FAILED";
                    status_notice_time = 2.0;
                    tv_frontend_refresh_saves(&front);
                } else {
                    front.save_in_tunnel = 0;
                    tv_frontend_open_save(&front, TV_FRONT_FLIGHT);
                    front.held_key = SDLK_F6;
                    flight_controls = (TvFlightControls){0};
                    accumulator = 0;
                }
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
                for (size_t n = 0; n < objects.object_count; ++n) {
                    const TvObject *obj = &objects.objects[n];
                    const TvObjectDefinition *def = &objects.definitions[obj->definition];
                    if (tanks && tanks[n].pose.enabled)
                        tv_tank_reseat(&tanks[n], obj, def, terrain,
                                       models ? tv_model_scene_model(models, obj->definition) : NULL);
                    if (fighters && fighters[n].enabled && fighters[n].grounded && fighters[n].substate == 0) {
                        fighters[n].y = tv_terrain_height(terrain, fighters[n].x, fighters[n].z)
                                      + def->offset_y / 1048576.0;
                        fighters[n].home_y = fighters[n].y;
                    }
                }
                if (gpu_scene && gpu_terrain_enabled && !tv_upload_gpu_terrain(gpu_scene, terrain, atlas)) goto done;
                continue;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F9) {
                gpu_terrain_enabled = !gpu_terrain_enabled;
                status_notice = gpu_terrain_enabled ? "TERRAIN RENDER: GPU" : "TERRAIN RENDER: CPU";
                status_notice_time = 2.5;
                if (gpu_scene && gpu_terrain_enabled && !tv_upload_gpu_terrain(gpu_scene, terrain, atlas)) goto done;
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
            if (frontend_enabled && ((event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
                && event.key.key == SDLK_ESCAPE) || (editor_playtest
                && event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN
                && event.gbutton.button == SDL_GAMEPAD_BUTTON_START))) {
                if (editor_playtest && editor) {
                    tv_editor_end_playtest(editor);
                    health.invulnerable = test_mode;
                    editor_playtest = 0;
                    editor_active = 1;
                    if (!front.gamepad_active) SDL_ShowCursor();
                    SDL_StartTextInput(window);
                    last = SDL_GetPerformanceCounter();
                    continue;
                }
                front.save_in_tunnel = tunnel.active || world_space == TV_SPACE_CAVE;
                tv_frontend_return(&front);
                front.held_key = SDLK_ESCAPE;
                continue;
            }
            if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                if ((cinema.phase == TV_CINEMATIC_ARRIVAL || cinema.phase == TV_CINEMATIC_DEPARTURE)
                    && (event.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH
                        || event.gbutton.button == SDL_GAMEPAD_BUTTON_EAST
                        || event.gbutton.button == SDL_GAMEPAD_BUTTON_START)) {
                    tv_cinematic_skip(&cinema);
                    flight_controls = (TvFlightControls){0};
                    continue;
                }
                if (frontend_enabled && cinema.phase == TV_CINEMATIC_FLIGHT
                    && event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) {
                    tv_frontend_controls(&front);
                    flight_controls = (TvFlightControls){0};
                    accumulator = 0;
                    continue;
                }
                if (frontend_enabled && event.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
                    front.save_in_tunnel = tunnel.active || world_space == TV_SPACE_CAVE;
                    tv_frontend_return(&front);
                    continue;
                }
                if (cinema.phase != TV_CINEMATIC_FLIGHT) continue;
                {
                    const TvControlBindings *cb = &front.controls;
                    SDL_GamepadButton btn = (SDL_GamepadButton)event.gbutton.button;
                    if (tv_controls_pad_matches_button(cb->pad[TV_ACT_CAMERA], btn)) {
                        if (!third_person && !tv_model_scene_load_player(models, startup_path, renderer, terrain)) goto done;
                        third_person = !third_person;
                        chase.initialized = 0;
                    } else if (tv_controls_pad_matches_button(cb->pad[TV_ACT_SIGHT], btn)) {
                        sight_enabled = !sight_enabled;
                    } else if (tv_controls_pad_matches_button(cb->pad[TV_ACT_PREV_WEAPON], btn)) {
                        weapon_cycle(&weapon, -1);
                    } else if (tv_controls_pad_matches_button(cb->pad[TV_ACT_NEXT_WEAPON], btn)) {
                        weapon_cycle(&weapon, 1);
                    }
                }
                continue;
            }
            if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && cinema.phase == TV_CINEMATIC_FLIGHT) {
                int bind = TV_PAD_NONE, pressed = 0;
                if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
                    int now = event.gaxis.value > 12000;
                    if (now && !gamepad_lt_down) { bind = TV_PAD_LT; pressed = 1; }
                    gamepad_lt_down = now;
                } else if (event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
                    int now = event.gaxis.value > 12000;
                    if (now && !gamepad_rt_down) { bind = TV_PAD_RT; pressed = 1; }
                    gamepad_rt_down = now;
                }
                if (pressed) {
                    const TvControlBindings *cb = &front.controls;
                    if (cb->pad[TV_ACT_CAMERA] == bind) {
                        if (!third_person && !tv_model_scene_load_player(models, startup_path, renderer, terrain)) goto done;
                        third_person = !third_person;
                        chase.initialized = 0;
                    } else if (cb->pad[TV_ACT_SIGHT] == bind) {
                        sight_enabled = !sight_enabled;
                    } else if (cb->pad[TV_ACT_PREV_WEAPON] == bind) {
                        weapon_cycle(&weapon, -1);
                    } else if (cb->pad[TV_ACT_NEXT_WEAPON] == bind) {
                        weapon_cycle(&weapon, 1);
                    }
                }
                continue;
            }
            if (event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_KEY_DOWN
                && (event.key.key == SDLK_ESCAPE))) running = 0;
            if (cinema.phase != TV_CINEMATIC_FLIGHT) continue;
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                const TvControlBindings *cb = &front.controls;
                SDL_Scancode sc = event.key.scancode;
                if (sc == cb->keys[TV_ACT_CAMERA]) {
                    if (!third_person && !tv_model_scene_load_player(models, startup_path, renderer, terrain)) goto done;
                    third_person = !third_person;
                    chase.initialized = 0;
                } else if (sc == cb->keys[TV_ACT_SIGHT]) {
                    sight_enabled = !sight_enabled;
                } else if (sc == cb->keys[TV_ACT_PREV_WEAPON]) {
                    weapon_cycle(&weapon, -1);
                } else if (sc == cb->keys[TV_ACT_NEXT_WEAPON]) {
                    weapon_cycle(&weapon, 1);
                } else if (event.key.key >= SDLK_1 && event.key.key <= SDLK_7) {
                    tv_weapon_select(&weapon, (TvGun)(event.key.key - SDLK_1));
                }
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
                    if (profile.is_custom && profile.custom_mod_index < mods.count) {
                        const TvModEpisode *mod = &mods.items[profile.custom_mod_index];
                        tv_pod_set_overlay(mod->path);
                        tv_campaign_free(&campaign);
                        campaign.episodes[0].entries = calloc(mod->vox.entry_count,
                                                              sizeof(*campaign.episodes[0].entries));
                        if (!campaign.episodes[0].entries) goto done;
                        memcpy(campaign.episodes[0].entries, mod->vox.entries,
                               mod->vox.entry_count * sizeof(*campaign.episodes[0].entries));
                        campaign.episodes[0].entry_count = mod->vox.entry_count;
                        SDL_strlcpy(campaign.episodes[0].title, mod->vox.title,
                                    sizeof(campaign.episodes[0].title));
                        campaign.custom_standalone = 1;
                        campaign.episode = 0;
                        campaign.level = 0;
                    } else {
                        tv_pod_set_overlay(NULL);
                        if (campaign.custom_standalone) {
                            tv_campaign_free(&campaign);
                            if (!tv_campaign_load(save_fallback_dir, &campaign)) goto done;
                        }
                        campaign.episode = profile.episode;
                        campaign.level = 0;
                    }
                }
            }
            else if (load_reason == 2 && !tv_campaign_next(&campaign)) {
                fprintf(stderr, "Cannot advance past the final campaign level\n"); goto done;
            }
            if (load_reason == 3) {
                if (!test_mode || front.selected_episode >= TV_CAMPAIGN_MAX_EPISODES
                    || front.selected_level >= campaign.episodes[front.selected_episode].entry_count) {
                    fprintf(stderr, "Cannot load invalid test level selection\n"); goto done;
                }
                campaign.episode = front.selected_episode;
                campaign.level = front.selected_level;
            }
            if (load_reason == 5) {
                profile.episode = pending_load.info.episode;
                profile.difficulty = pending_load.difficulty;
                SDL_strlcpy(profile.name, pending_load.info.pilot_name, sizeof(profile.name));
                SDL_strlcpy(profile.callsign, pending_load.info.callsign, sizeof(profile.callsign));
                campaign.episode = pending_load.info.episode;
                campaign.level = (size_t)pending_load.info.level_index;
            }
            SDL_strlcpy(previous_briefing, front.briefing_file, sizeof(previous_briefing));
            level_name = tv_campaign_current(&campaign)->level_name;
            flight_controls = (TvFlightControls){0};
            if (load_reason == 1 || load_reason == 3) {
                campaign_air = campaign_ground = campaign_green = 0;
                game_over_partial = (TvDebrief){0};
            }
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
        if (editor_active && editor) {
            int ew = 0, eh = 0;
            TvEditorAction ed_act;
            tv_editor_set_gamepad(editor, front.gamepad_active);
            tv_editor_update_gamepad(editor, gamepad, dt);
            tv_editor_input_end(editor);
            SDL_GetCurrentRenderOutputSize(renderer, &ew, &eh);
            ed_act = tv_editor_step(editor, dt, ew, eh);
            if (ed_act == TV_EDITOR_EXIT) {
                editor_active = 0;
                editor_playtest = 0;
                SDL_HideCursor();
                editor_exit_guard = 0.4;
                tv_pod_set_overlay(NULL);
                tv_model_scene_set_load_all(0);
                SDL_StopTextInput(window);
                SDL_FlushEvents(SDL_EVENT_KEY_DOWN, SDL_EVENT_TEXT_INPUT);
                SDL_FlushEvents(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP);
                tv_mods_scan(mods_dir, &mods);
                front.screen = TV_FRONT_MAIN;
                front.selection = 0;
                front.held_key = SDLK_UNKNOWN;
                front.held_mouse = (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK) != 0;
                continue;
            }
            if (ed_act == TV_EDITOR_PLAYTEST) {
                /* Stage all native scenes before releasing the previous set. */
                size_t count = tv_editor_tunnels(editor)->count;
                TvTunnelScene *next = count ? calloc(count,sizeof(*next)) : NULL;
                unsigned char *found = count ? calloc(count,1) : NULL;
                if (count) {
                    char preview[512];
                    SDL_CreateDirectory(mods_dir);
                    int len = snprintf(preview,sizeof preview,"%s/.play-%llu.tmp",mods_dir,
                                       (unsigned long long)SDL_GetTicksNS());
                    int ready = next && found && len>0 && (size_t)len<sizeof preview
                             && tv_editor_write_pod(editor,preview);
                    if (ready) {
                        tv_pod_thread_overlay(preview);
                        for (size_t i=0;i<count && ready;++i)
                            ready=tv_tunnel_scene_load(&next[i],path,"LEVEL1-1.LVL",i,
                                                       renderer,terrain,pickup_radii,profile.difficulty);
                        tv_pod_thread_overlay(NULL);
                        SDL_RemovePath(preview);
                    }
                    if (!ready) {
                        if (next) for (size_t i=0;i<count;++i) tv_tunnel_scene_free(next+i);
                        free(next);
                        free(found);
                        SDL_Log("Could not prepare playtest tunnels");
                        continue;
                    }
                }
                TvTunnelScene old = {0};
                tv_tunnel_scene_swap(&old,&tunnel,&tunnel_pickups,&tunnel_objects,
                                     &tunnel_models,&tunnel_fighters,&tunnel_tanks,&tunnel_targets);
                tv_tunnel_scene_free(&old);
                for (size_t i=0;i<tunnel_count;++i) tv_tunnel_scene_free(other_tunnels+i);
                free(other_tunnels);
                free(found_tunnels);
                other_tunnels=next;
                found_tunnels=found;
                tunnel_count=count;
                current_tunnel=0;
                if (count) tv_tunnel_scene_swap(next,&tunnel,&tunnel_pickups,&tunnel_objects,
                                                &tunnel_models,&tunnel_fighters,&tunnel_tanks,&tunnel_targets);
                tv_editor_begin_playtest(editor, &tunnel.portals);
                tv_pickups_free(&surface_pickups);
                if (tv_editor_has_loaded_mod(editor)) {
                    if (!tv_pickups_load(path, level_name, &surface_pickups)) goto done;
                    for (size_t i = 0; i < surface_pickups.count; ++i) {
                        TvPickup *p = surface_pickups.items + i;
                        p->radius = pickup_radii[p->type];
                        p->y = tv_terrain_height(terrain, p->x, p->z) + 2.0 * p->radius;
                    }
                }
                editor_active = 0;
                editor_playtest = 1;
                SDL_StopTextInput(window);
                SDL_HideCursor();
                free(fighters); fighters = NULL;
                free(tanks); tanks = NULL;
                free(weapon_targets); weapon_targets = NULL;
                for (size_t n = 0; n < objects.object_count; ++n) {
                    objects.objects[n].destroyed = 0;
                    objects.objects[n].strength = objects.objects[n].initial_strength;
                }
                tv_game_apply_difficulty(&objects, profile.difficulty);
                tunnel.active = 0;
                world_space = TV_SPACE_SURFACE;
                tunnels_found = 0;
                if (found_tunnels && tunnel_count) memset(found_tunnels, 0, tunnel_count);
                afterburner.active = 0;
                status_notice_time = 0;
                if (objects.object_count) {
                    if (fighter_ai) fighters = calloc(objects.object_count, sizeof(*fighters));
                    if (fighter_ai || tank_ai) tanks = calloc(objects.object_count, sizeof(*tanks));
                    weapon_targets = calloc(objects.object_count, sizeof(*weapon_targets));
                    for (size_t n = 0; n < objects.object_count; ++n) {
                        const TvObject *obj = &objects.objects[n];
                        const TvObjectDefinition *def = &objects.definitions[obj->definition];
                        const TvModel *model = tv_model_scene_model(models, obj->definition);
                        if (fighters) {
                            tv_fighter_init(&fighters[n], obj, def, terrain);
                            if (fighters[n].enabled)
                                tv_fighter_set_radius(&fighters[n], terrain,
                                                      tv_model_scene_object_radius(models, obj));
                        }
                        if (tanks && obj->strength > 0 && model)
                            tv_tank_init(&tanks[n], obj, def, terrain, model);
                        if (weapon_targets && model && model->scale > 0)
                            tv_weapon_target_bounds(&weapon_targets[n], model, def->logic);
                    }
                }
                /* Playtest replaced both arrays, even when the level stayed loaded. */
                tv_hud_bind_actors(&hud_state, fighters, tanks);
                camera = tv_flight_spawn(&mission,terrain);
                surface_offset = (TvFlightOffset){0};
                speed = actual_speed = TV_FLIGHT_START_SPEED;
                flight_controls = (TvFlightControls){0};
                tv_weapon_clear_projectiles(&weapon);
                shots.count = 0;
                tv_effects_clear(effects);
                tv_route_free(&route);
                if (!tv_route_init(&route, &mission)) goto done;
                front.screen = TV_FRONT_FLIGHT;
                cinema.phase = TV_CINEMATIC_FLIGHT;
                health = (TvPlayerHealth){.shields = 65535, .invulnerable = 1, .difficulty = profile.difficulty};
                accumulator = 0;
                last = SDL_GetPerformanceCounter();
                continue;
            }
            if (ed_act == TV_EDITOR_SWITCH_THEME) {
                tv_pod_set_overlay(NULL);
                level_name = tv_editor_requested_theme_level(editor);
                reload_level = 1;
                goto release_level;
            }
            if (ed_act == TV_EDITOR_LOAD_MOD) {
                tv_pod_set_overlay(tv_editor_requested_mod_path(editor));
                level_name = tv_editor_requested_mod_level(editor);
                reload_level = 1;
                goto release_level;
            }
            if (ed_act == TV_EDITOR_REBUILD_ATLAS) {
                tv_terrain_atlas_free(atlas);
                atlas = tv_terrain_atlas(renderer, terrain, fog_enabled, front.texture_mode);
                if (atlas && gpu_scene && gpu_terrain_enabled)
                    tv_upload_gpu_terrain(gpu_scene, terrain, atlas);
                tv_editor_bind_level(editor, terrain, atlas, gpu_scene, &objects, &mission, level_name, 0);
            }
            if (ew > 0 && eh > 0 && SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255)
                && SDL_RenderClear(renderer)) {
                TvFlightCamera ecam = *tv_editor_camera(editor);
                ecam.width = ew;
                ecam.height = eh;
                if (!tv_editor_draw_tunnel(editor) && atlas) {
                    tv_flight_draw_view(renderer, terrain, atlas, sky, models, &objects,
                                        pickup_models, &pickup_object_list, &surface_pickups,
                                        &ecam, NULL, NULL, &shots, 0, &ecam, NULL, 0,
                                        TV_SPACE_SURFACE, -1, NULL, NULL, NULL,
                                        effects, gpu_terrain_enabled);
                    tv_editor_draw_overlay(editor, renderer, &ecam);
                }
                tv_editor_draw_ui(editor, renderer);
                SDL_RenderPresent(renderer);
            }
            continue;
        }
        if (frontend_enabled) {
            int menu_music = front.screen <= TV_FRONT_RESTART || front.screen == TV_FRONT_LEVEL_ERROR
                || front.screen == TV_FRONT_GAME_OVER || front.screen >= TV_FRONT_EPISODES;
            if (front.screen == TV_FRONT_CONTROLS && front.controls_parent == TV_FRONT_FLIGHT)
                menu_music = 0;
            if ((front.screen == TV_FRONT_SAVE || front.screen == TV_FRONT_LOAD)
                && front.save_parent == TV_FRONT_FLIGHT)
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
                FrontendPreview preview = {terrain, atlas, sky, models, &objects, fighters, tanks};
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
                    TvFrontendScreen movie_screen = front.screen;
                    action = tv_frontend_movie_done(&front);
                    if (!check_frontend && movie_screen == TV_FRONT_END_MOVIE && front.screen == TV_FRONT_MAIN) {
                        tv_frontend_record_score(&front, campaign_air, campaign_ground, campaign_green);
                        campaign_air = campaign_ground = campaign_green = 0;
                    }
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
            if (!tv_update_weapon_targets(weapon_targets, &objects, fighters, tanks, terrain, models,
                                       tv_cave_boss_id(&mission, &route, world_space))
                || !tv_test_pilot_step(&pilot, &mission, &route,
                                       tunnel.active ? &tunnel_objects : &objects,
                                       tunnel.active ? tunnel_targets : weapon_targets,
                                       tunnel.active ? tunnel_fighters : fighters,
                                       tunnel.active ? tunnel_tanks : tanks, terrain,
                                       &tunnel, world_space, &camera, &flight_controls, speed, dt, &pilot_input)) goto done;
        }
#endif
        const TvControlBindings *cb = &front.controls;
        int pad_throttle = 0, pad_fire = 0, pad_afterburner = 0;
        double pad_turn = 0.0, pad_pitch = 0.0;
        if (gamepad && !pilot_enabled) {
            pad_turn = gamepad_axis_deadzone(gamepad, SDL_GAMEPAD_AXIS_LEFTX, 0.18);
            pad_pitch = gamepad_axis_deadzone(gamepad, SDL_GAMEPAD_AXIS_LEFTY, 0.18);
            if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) pad_turn = 1.0;
            else if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) pad_turn = -1.0;
            double rstick_y = gamepad_axis_deadzone(gamepad, SDL_GAMEPAD_AXIS_RIGHTY, 0.25);
            if (rstick_y < -0.1 || SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_UP))
                pad_throttle = 1;
            else if (rstick_y > 0.1 || SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_DOWN))
                pad_throttle = -1;
            pad_fire = tv_controls_pad_active(gamepad, cb->pad[TV_ACT_FIRE]);
            pad_afterburner = tv_controls_pad_active(gamepad, cb->pad[TV_ACT_AFTERBURNER]);
        }
        {
            int kb_throttle = (int)keys[cb->keys[TV_ACT_THROTTLE_UP]]
                            - (int)keys[cb->keys[TV_ACT_THROTTLE_DOWN]];
            int throttle_cmd = kb_throttle ? kb_throttle : pad_throttle;
            speed = tv_flight_adjust_speed(speed,
                pilot_enabled
#ifdef TV_FLIGHT_CHECK
                ? pilot_input.throttle
#else
                ? 0
#endif
                : throttle_cmd, dt);
        }
        {
            int was_active = afterburner.active;
            int kb_afterburner = keys[cb->keys[TV_ACT_AFTERBURNER]]
                || (cb->keys[TV_ACT_AFTERBURNER] == SDL_SCANCODE_LALT && keys[SDL_SCANCODE_RALT]);
            actual_speed = tv_afterburner_step(&afterburner, speed,
                            (check_afterburner && surface_pickups.count == 1
                             && !surface_pickups.items[0].active)
#ifdef TV_FLIGHT_CHECK
                            || (pilot_enabled && pilot_input.afterburner)
#endif
                            || kb_afterburner
                            || pad_afterburner, health.shields > 0, dt);
            if (audio && was_active != afterburner.active) tv_audio_afterburner(audio, afterburner.active);
            if (was_active && !afterburner.active && !afterburner.unlimited && !afterburner.fuel)
                weapon.selected = TV_GUN_PAC;
        }
        {
            TvFlightCamera previous = camera;
            int was_tunnel = tunnel.active;
            double turn = (int)keys[cb->keys[TV_ACT_TURN_RIGHT]] - (int)keys[cb->keys[TV_ACT_TURN_LEFT]];
            double pitch = (int)keys[cb->keys[TV_ACT_PITCH_DOWN]] - (int)keys[cb->keys[TV_ACT_PITCH_UP]];
            if (turn == 0.0) turn = pad_turn;
            if (pitch == 0.0) pitch = pad_pitch;
            if (cb->invert_pitch) pitch = -pitch;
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
                if (tv_tunnel_player_damage(&tunnel, &health)) {
                    if (audio) tv_audio_play_scrape(audio);
                    gamepad_rumble(gamepad, 0x5000, 0x8000, 110);
                }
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
                    tv_tunnel_scene_swap(&other_tunnels[current_tunnel], &tunnel, &tunnel_pickups, &tunnel_objects,
                                      &tunnel_models, &tunnel_fighters, &tunnel_tanks, &tunnel_targets);
                    current_tunnel = nearest;
                    tv_tunnel_scene_swap(&other_tunnels[current_tunnel], &tunnel, &tunnel_pickups, &tunnel_objects,
                                      &tunnel_models, &tunnel_fighters, &tunnel_tanks, &tunnel_targets);
                }
                if (!tv_update_weapon_targets(weapon_targets, &objects, fighters, tanks, terrain, models,
                                           tv_cave_boss_id(&mission, &route, world_space))) goto done;
                tv_flight_controlled_advance_world(&camera, &flight_controls, dt, turn, pitch, actual_speed);
                if (world_space != TV_SPACE_CAVE && camera.y > TV_FLIGHT_MAX_ALTITUDE)
                    camera.y = TV_FLIGHT_MAX_ALTITUDE;
                int portal_blocked = (!check_tunnel && tunnel_count > 0)
                    ? tv_route_tunnel_blocked(&route, &mission, &objects,
                                              tunnel.portals.portals[current_tunnel].level)
                    : 0;
                if (!portal_blocked && tv_transition_enter(&tunnel, terrain, &previous, &camera)) {
                    if (!found_tunnels[current_tunnel]) {
                        found_tunnels[current_tunnel] = 1;
                        ++tunnels_found;
                    }
                    tv_route_enter_tunnel(&route, &mission, &objects, tunnel.portals.portals[current_tunnel].level);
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
            if (!tunnel.active && world_space == TV_SPACE_SURFACE &&
                (editor_playtest || tv_pod_get_overlay())) {
                if (was_tunnel) {
                    /* A tunnel exit, like a loaded save, has only local coordinates. */
                    TvFlightCamera start = tv_flight_spawn(&mission, terrain);
                    surface_offset.x = remainder(camera.x - start.x, TV_MAP_SIZE);
                    surface_offset.z = remainder(camera.z - start.z, TV_MAP_SIZE);
                } else if (tv_flight_limit_custom_area(&surface_offset, &previous, &camera)) {
                    status_notice = "MISSION BOUNDARY";
                    status_notice_time = 2.0;
                    flight_controls = (TvFlightControls){0};
                    chase.initialized = 0;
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
        /* The object morph and 0x1d texture animations run on the same clock. */
        model_anim += dt;
        tv_model_scene_set_time(models, model_anim);
        tv_model_scene_set_time(tunnel_models, model_anim);
        accumulator += dt;
        while (health.shields > 0 && accumulator >= 1.0 / 60.0) {
            if (tunnel.active) {
                size_t n;
                tv_player_health_step(&health, 1.0 / 60.0);
                {
                    double pre_clock = weapon.fire_clock;
                    tv_game_fire_weapon(&weapon, &camera, actual_speed, !afterburner.active
                                        && (check_tunnel
#ifdef TV_FLIGHT_CHECK
                                            || (pilot_enabled && pilot_input.fire)
#endif
                                            || pad_fire
                                            || ((cinematic_skip_key == SDLK_UNKNOWN
                                                 || SDL_GetScancodeFromKey(cinematic_skip_key, NULL) != cb->keys[TV_ACT_FIRE])
                                                && keys[cb->keys[TV_ACT_FIRE]])),
                                        health.shields > 0, 1.0 / 60.0, audio);
                    if (weapon.fire_clock > pre_clock)
                        gamepad_rumble(gamepad, 0x1800, 0x2200, 45);
                }
                for (n = 0; n < tunnel_objects.object_count; ++n) {
                    TvFighter *fighter = &tunnel_fighters[n];
                    TvObject *obj = &tunnel_objects.objects[n];
                    const TvObjectDefinition *def = &tunnel_objects.definitions[obj->definition];
                    TvTank *tank = &tunnel_tanks[n];
                    TvFighter scratch;
                    const TvFighter *pose;
                    if (obj->strength <= 0) continue;
                    if (fighter->enabled) {
                        if (tv_fighter_step_tunnel(fighter, def, &tunnel.tunnel, &camera, 1.0 / 60.0)
                            && !tv_game_add_enemy_shot(&shots, fighter, NULL, def)) goto done;
                        if (!fighter->enabled) {
                            /* Deactivated after exiting segment 0 (GAME.EXE 0x2701f). */
                            obj->strength = 0;
                            continue;
                        }
                    }
                    if (tv_tank_step(tank, def, &camera, actual_speed, 1.0 / 60.0)
                        && !tv_game_add_enemy_shot(&shots, NULL, tank, def)) goto done;
                    pose = tunnel_object_pose(&tunnel_objects, tunnel_fighters, tunnel_tanks, n, &scratch);
                    if (pose) {
                        tunnel_targets[n].x = pose->x;
                        tunnel_targets[n].y = pose->y;
                        tunnel_targets[n].z = pose->z;
                        tunnel_targets[n].yaw = pose->yaw;
                        tunnel_targets[n].pitch = pose->pitch;
                    }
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
            {
                double pre_clock = weapon.fire_clock;
                tv_game_fire_weapon(&weapon, &camera, actual_speed, !afterburner.active
                                    && (((cinematic_skip_key == SDLK_UNKNOWN
                                          || SDL_GetScancodeFromKey(cinematic_skip_key, NULL) != cb->keys[TV_ACT_FIRE])
                                         && keys[cb->keys[TV_ACT_FIRE]])
                                        || pad_fire
#ifdef TV_FLIGHT_CHECK
                                        || (pilot_enabled && pilot_input.fire)
#endif
                                       ),
                                    health.shields > 0, 1.0 / 60.0, audio);
                if (weapon.fire_clock > pre_clock)
                    gamepad_rumble(gamepad, 0x1800, 0x2200, 45);
            }
            if (check_boss && boss_check_stage == 1) {
                const TvWaypoint *point = &mission.waypoints[route.waypoint];
                if (audio && !no_music && !boss_music_changed) {
                    fprintf(stderr, "Boss music did not start\n"); goto done;
                }
                objects.objects[boss_check_part].strength = 0;
                objects.objects[point->boss_id].strength = 4096;
            }
            if (!tv_update_weapon_targets(weapon_targets, &objects, fighters, tanks, terrain, models,
                                       tv_cave_boss_id(&mission, &route, world_space))) goto done;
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
        if (gamepad && cinema.phase == TV_CINEMATIC_FLIGHT) {
            if (health.shields < prev_shields)
                gamepad_rumble(gamepad, 0x9500, 0xD800, 180);
            else if (bomb_flash > prev_bomb_flash + 0.05)
                gamepad_rumble(gamepad, 0xC000, 0xA000, 320);
        }
        prev_shields = health.shields;
        prev_bomb_flash = bomb_flash;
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
        hud_state.time = pickup_anim;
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
        if (!cinematic && !tunnel.active && world_space == TV_SPACE_CAVE) {
            /* Keep cave near-clip tight (matching tunnels) and constrain the camera
               between the cave floor, ceiling, and solid rock walls so low flight
               never clips under the floor into the black background. */
            if (effect_camera.near_clip <= 0 || effect_camera.near_clip > 0.01)
                effect_camera.near_clip = 0.01;
            if (third_person) {
                double dx = effect_camera.x - camera.x;
                double dz = effect_camera.z - camera.z;
                dx -= floor((dx + 128.0) / 256.0) * 256.0;
                dz -= floor((dz + 128.0) / 256.0) * 256.0;
                for (int step = 0; step < 8; ++step) {
                    double ground = tv_terrain_height(terrain, effect_camera.x, effect_camera.z);
                    double roof = tv_cave_ceiling(terrain, effect_camera.x, effect_camera.z);
                    if (!tv_cave_solid_tile(terrain, (int)floor(effect_camera.x), (int)floor(effect_camera.z))
                        && roof - ground > 0.06)
                        break;
                    dx *= 0.65;
                    dz *= 0.65;
                    effect_camera.x = camera.x + dx;
                    effect_camera.z = camera.z + dz;
                }
            }
            {
                double floor_y = tv_terrain_height(terrain, effect_camera.x, effect_camera.z) + 0.025;
                double roof_y = tv_cave_ceiling(terrain, effect_camera.x, effect_camera.z) - 0.025;
                if (floor_y < roof_y) {
                    if (effect_camera.y < floor_y) effect_camera.y = floor_y;
                    if (effect_camera.y > roof_y) effect_camera.y = roof_y;
                }
            }
        } else if (!cinematic && !tunnel.active && third_person) {
            double floor_y = tv_terrain_height(terrain, effect_camera.x, effect_camera.z) + 0.04;
            if (effect_camera.y < floor_y) effect_camera.y = floor_y;
        }
        if (cinema.flash > 0) {
            effect_camera.pitch += sin(cinema.time * 173) * .035 * cinema.flash / .25;
            effect_camera.roll += cos(cinema.time * 127) * .035 * cinema.flash / .25;
        }
        /* The hit shake of bug list 2: a fresh hit jolts the view with a
           fast decaying oscillation, like the original game's plane shake. */
        if (!cinematic && health.shake_time > 0) {
            double shake = health.shake_time / TV_PLAYER_HIT_SHAKE;
            effect_camera.pitch += sin(shake * 41.0) * .06 * shake;
            effect_camera.roll += cos(shake * 37.0) * .06 * shake;
            effect_camera.yaw += sin(shake * 43.0) * .02 * shake;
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
        /* Match GAME.EXE (0x13168 & 0x12dd0): in 3rd-person view, flicker the
           ship while cloaked or in post-hit grace, and flash SHEILD0..3.RAW
           for 0.25s after taking a hit. */
        int ship_flicker = !cinematic && third_person == 1 && health.shields > 0
            && (health.invisibility_time > 0 || health.grace > 0)
            && ((int)floor(pickup_anim * 20.0) & 1);
        double shield_elapsed = (!cinematic && third_person == 1 && health.shields > 0
                                 && health.shake_time > 0)
            ? (TV_PLAYER_HIT_SHAKE - health.shake_time) : -1.0;
        tv_model_scene_set_player_shield(models, shield_elapsed);
        Uint64 phase = check_performance ? SDL_GetPerformanceCounter() : 0;
        TunnelDrawContext tunnel_scene = {
            .terrain = terrain, .models = models, .pickup_models = pickup_models, .enemy_models = tunnel_models,
            .pickup_objects = &pickup_object_list, .enemies = &tunnel_objects, .pickups = &tunnel_pickups,
            .fighters = tunnel_fighters, .tanks = tunnel_tanks, .weapon = &weapon, .effects = effects,
            .player = &camera, .third_person = third_person && !ship_flicker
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
        TvTunnelMouths mouths = {&tunnel, other_tunnels, tunnel_count,
            route.waypoint < mission.waypoint_count && mission.waypoints[route.waypoint].type == 5};
        if (tunnel.active) tv_effects_projectiles(effects, &weapon, shots.shots, shots.count, terrain);
        else if (!world_space && cinema.phase == TV_CINEMATIC_FLIGHT)
            tv_effects_terrain_particles(effects, terrain, camera.x, camera.y, camera.z,
                                         camera.yaw, actual_speed, dt);
        if (tunnel.active ? !tv_tunnel_draw_contents(&tunnel, renderer, &effect_camera,
                                                    draw_tunnel_contents, &tunnel_scene)
                          : !tv_flight_draw_view(renderer, terrain, atlas, sky, models, &objects,
                                pickup_models, &pickup_object_list, &surface_pickups, &camera,
                                fighters, tanks, &shots, third_person, &effect_camera, &mission,
                                cinematic ? cinema.ship_visible : (third_person == 1 && !ship_flicker), world_space,
                                tv_cave_boss_id(&mission, &route, world_space),
                                tv_draw_surface_tunnel_mouths, &mouths,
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
    if (renderer) SDL_FlushRenderer(renderer);
    if (gpu_scene) tv_gpu_scene_terrain_clear(gpu_scene);
    saved_sound = front.sound_volume;
    saved_music = front.music_volume;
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
    tv_terrain_atlas_free(atlas);
    tv_objects_free(&objects);
    tv_objects_free(&tunnel_objects);
    tv_mission_free(&mission);
    tv_terrain_free(terrain);
    if (other_tunnels) {
        for (size_t n = 0; n < tunnel_count; ++n) tv_tunnel_scene_free(&other_tunnels[n]);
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
        sky = NULL; atlas = NULL;
        hud = NULL; effects = NULL; notice = NULL;
        cinema = (TvCinematic){0};
        status_notice_time = 0;
        status_notice = NULL;
        cinematic_skip_key = SDLK_UNKNOWN;
        memset(pickup_radii, 0, sizeof(pickup_radii));
        if (reload_level < 0) {
            reload_level = 0;
            tv_terrain_atlas_set_progress(NULL, NULL);
    tv_model_scene_set_progress(NULL, NULL);
    loading_level = 0;
            tv_frontend_init(&front, &objects);
            front.profile = profile;
            front.test_campaign = test_mode ? &campaign : NULL;
            front.mods = &mods;
    front.has_hidden_episode = campaign.has_hidden;
            front.sound_volume = saved_sound;
            front.music_volume = saved_music;
            front.desktop_width = desktop_width;
            front.desktop_height = desktop_height;
                if (!tv_frontend_load(&front, startup_path, path, "ARTIC.LVL", renderer)) goto done;
            front.screen = TV_FRONT_LEVEL_ERROR;
            SDL_strlcpy(front.load_error, level_name, sizeof(front.load_error));
            if (audio) tv_audio_stop_effects(audio);
            goto run_loop;
        }
        goto load_level;
    }
    if (gamepad) {
        SDL_CloseGamepad(gamepad);
        gamepad = NULL;
    }
    tv_warm_stop(&warm);
    tv_editor_destroy(editor);
    tv_updater_shutdown();
    tv_pod_set_overlay(NULL);
    tv_mods_free(&mods);
    tv_campaign_free(&campaign);
    tv_audio_free(audio);
    free(startup_path);
    free(pod_path);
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

