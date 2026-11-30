#include "hud.h"
#include "tv_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

enum { HUD_WIDTH = 320, HUD_HEIGHT = 64 };

struct TvHud {
    SDL_Texture *bar;
    SDL_Texture *nav_texture;
    TvModel nav_model;
    unsigned char palette[768];
};

static int read_resource(const char *path, const TvPod *pod, const char *name,
                         unsigned char *data, size_t size)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    if (!entry || entry->size != size || !tv_pod_read_entry(path, entry, data, size)) {
        fprintf(stderr, "Cannot read HUD resource %s from %s\n", name, path);
        return 0;
    }
    return 1;
}

TvHud *tv_hud_load(const char *path, SDL_Renderer *renderer)
{
    TvHud *hud = calloc(1, sizeof(*hud));
    TvPod pod = {0};
    SDL_Surface *surface = NULL;
    unsigned char pixels[HUD_WIDTH * HUD_HEIGHT];
    unsigned char nav_pixels[64 * 64];
    unsigned char radar[HUD_WIDTH * HUD_HEIGHT] = {0};
    int queue[HUD_WIDTH * HUD_HEIGHT], first = 0, last = 0;
    int x, y;
    if (!hud) {
        fprintf(stderr, "Cannot allocate HUD\n");
        return NULL;
    }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open HUD archive: %s\n", path);
        goto fail;
    }
    if (!read_resource(path, &pod, "ART\\STATBAR.RAW", pixels, sizeof(pixels))
        || !read_resource(path, &pod, "ART\\VGA.ACT", hud->palette, sizeof(hud->palette))
        || !read_resource(path, &pod, "ART\\NAVTAR01.RAW", nav_pixels, sizeof(nav_pixels))
        || !tv_model_load(path, &pod, "NAVTARG.BIN", &hud->nav_model))
        goto fail;
    if (pixels[31 * HUD_WIDTH + 282] != 0) {
        fprintf(stderr, "Unexpected HUD radar background\n");
        goto fail;
    }
    queue[last++] = 31 * HUD_WIDTH + 282;
    radar[queue[0]] = 1;
    while (first < last) {
        int pos = queue[first++], px = pos % HUD_WIDTH, py = pos / HUD_WIDTH;
        const int ox[4] = {-1, 1, 0, 0}, oy[4] = {0, 0, -1, 1};
        int direction;
        for (direction = 0; direction < 4; ++direction) {
            int nx = px + ox[direction], ny = py + oy[direction], n;
            if (nx < 254 || nx >= 311 || ny < 7 || ny >= 54) continue;
            n = ny * HUD_WIDTH + nx;
            if (!radar[n] && pixels[n] == 0) {
                radar[n] = 1;
                queue[last++] = n;
            }
        }
    }
    surface = SDL_CreateRGBSurfaceWithFormat(0, HUD_WIDTH, HUD_HEIGHT, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        fprintf(stderr, "Cannot allocate HUD surface: %s\n", SDL_GetError());
        goto fail;
    }
    for (y = 0; y < HUD_HEIGHT; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (x = 0; x < HUD_WIDTH; ++x) {
            int source_x = x == 0 ? 1 : x;
            unsigned index = radar[y * HUD_WIDTH + source_x] ? 44 : pixels[y * HUD_WIDTH + source_x];
            row[4 * x] = hud->palette[index * 3];
            row[4 * x + 1] = hud->palette[index * 3 + 1];
            row[4 * x + 2] = hud->palette[index * 3 + 2];
            row[4 * x + 3] = index ? 255 : 0;
        }
    }
    hud->bar = SDL_CreateTextureFromSurface(renderer, surface);
    if (!hud->bar || SDL_SetTextureBlendMode(hud->bar, SDL_BLENDMODE_BLEND)
        || SDL_SetTextureScaleMode(hud->bar, SDL_ScaleModeNearest)) {
        fprintf(stderr, "Cannot create HUD texture: %s\n", SDL_GetError());
        goto fail;
    }
    SDL_FreeSurface(surface);
    surface = SDL_CreateRGBSurfaceWithFormat(0, 64, 64, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        fprintf(stderr, "Cannot allocate navigation texture: %s\n", SDL_GetError());
        goto fail;
    }
    for (y = 0; y < 64; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (x = 0; x < 64; ++x) {
            unsigned index = nav_pixels[y * 64 + x];
            memcpy(row + 4 * x, hud->palette + index * 3, 3);
            row[4 * x + 3] = 255;
        }
    }
    hud->nav_texture = SDL_CreateTextureFromSurface(renderer, surface);
    if (!hud->nav_texture || SDL_SetTextureScaleMode(hud->nav_texture, SDL_ScaleModeNearest)) {
        fprintf(stderr, "Cannot create navigation texture: %s\n", SDL_GetError());
        goto fail;
    }
    for (x = 0; (size_t)x < hud->nav_model.face_count; ++x) {
        const TvModelFace *face = &hud->nav_model.faces[x];
        if (!face->textured || strcmp(face->texture, "NAVTAR01.RAW") != 0) {
            fprintf(stderr, "Unexpected navigation model texture\n");
            goto fail;
        }
    }
    SDL_FreeSurface(surface);
    tv_pod_free(&pod);
    return hud;
fail:
    if (surface) SDL_FreeSurface(surface);
    tv_pod_free(&pod);
    tv_hud_free(hud);
    return NULL;
}

static double wrap_delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

static int pixel(SDL_Renderer *renderer, int width, int x, int y)
{
    SDL_Rect r = {x * width / HUD_WIDTH, y * width / HUD_WIDTH,
                  (x + 1) * width / HUD_WIDTH - x * width / HUD_WIDTH,
                  (y + 1) * width / HUD_WIDTH - y * width / HUD_WIDTH};
    return SDL_RenderFillRect(renderer, &r) == 0;
}

static int text(SDL_Renderer *renderer, int width, int center, int y, const char *s)
{
    static const char *chars = "0123456789,-.TGCUNXIDOSHKB RPAFLY";
    static const unsigned char glyphs[][5] = {
        {31,17,17,17,31},{0,18,31,16,0},{29,21,21,21,23},{17,21,21,21,31},
        {7,4,4,4,31},{23,21,21,21,29},{31,21,21,21,29},{1,1,1,1,31},
        {31,21,21,21,31},{23,21,21,21,31},{0,16,8,0,0},{4,4,4,4,4},
        {0,16,16,0,0},{1,1,31,1,1},{31,17,21,21,29},{14,17,17,17,17},
        {31,16,16,16,31},{31,2,4,8,31},{17,10,4,10,17},{0,17,31,17,0},
        {31,17,17,10,4},        {31,17,17,17,31},{23,21,21,21,29},{31,4,4,4,31},{31,4,10,17,0},
        {31,21,21,21,10},{0,0,0,0,0},{31,5,13,21,18},
        {31,5,5,5,2},{30,5,5,5,30},{31,5,5,5,1},{31,16,16,16,16},{3,4,24,4,3}
    };
    int start = center - (int)strlen(s) * 6 / 2;
    size_t i;
    for (i = 0; s[i]; ++i) {
        const char *found = strchr(chars, s[i]);
        SDL_Rect pixels[25];
        int count = 0;
        int col, row;
        if (!found) continue;
        for (col = 0; col < 5; ++col)
            for (row = 0; row < 5; ++row)
                if ((glyphs[found - chars][col] >> row) & 1) {
                    int x = start + (int)i * 6 + col, py = y + row;
                    pixels[count++] = (SDL_Rect){x * width / HUD_WIDTH, py * width / HUD_WIDTH,
                        (x + 1) * width / HUD_WIDTH - x * width / HUD_WIDTH,
                        (py + 1) * width / HUD_WIDTH - py * width / HUD_WIDTH};
                }
        if (count && SDL_RenderFillRects(renderer, pixels, count)) return 0;
    }
    return 1;
}

static int color(const TvHud *hud, SDL_Renderer *renderer, unsigned index)
{
    return SDL_SetRenderDrawColor(renderer, hud->palette[index * 3],
                                  hud->palette[index * 3 + 1], hud->palette[index * 3 + 2], 255) == 0;
}

int tv_hud_draw_fps(SDL_Renderer *renderer, unsigned fps)
{
    int width, height;
    char label[32];
    SDL_Rect background;
    if (SDL_GetRendererOutputSize(renderer, &width, &height)) goto error;
    snprintf(label, sizeof(label), "FPS %u", fps);
    background = (SDL_Rect){width - 72 * width / HUD_WIDTH, height - 12 * width / HUD_WIDTH,
                            70 * width / HUD_WIDTH, 10 * width / HUD_WIDTH};
    if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255)
        || SDL_RenderFillRect(renderer, &background)
        || SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255)
        || !text(renderer, width, 283, height * HUD_WIDTH / width - 10, label)) goto error;
    return 1;
error:
    fprintf(stderr, "Cannot draw FPS counter: %s\n", SDL_GetError());
    return 0;
}

static int nav_marker(const TvHud *hud, SDL_Renderer *renderer, int width, double bearing)
{
    size_t i, j;
    double c = cos(bearing), s = sin(bearing), scale = 26.0 / hud->nav_model.scale;
    for (i = 0; i < hud->nav_model.face_count; ++i) {
        const TvModelFace *face = &hud->nav_model.faces[i];
        SDL_Vertex triangles[18];
        int n = 0;
        for (j = 1; j + 1 < face->corner_count; ++j) {
            size_t indices[3] = {0, j, j + 1}, k;
            for (k = 0; k < 3; ++k) {
                const TvModelCorner *corner = &face->corners[indices[k]];
                const TvModelVertex *vertex = &hud->nav_model.vertices[corner->vertex];
                double px = -vertex->x * scale, py = -vertex->y * scale;
                triangles[n++] = (SDL_Vertex){
                    {(float)((282 + px * c - py * s) * width / HUD_WIDTH),
                     (float)((30 + px * s + py * c) * width / HUD_WIDTH)},
                    {255, 255, 255, 255},
                    {(float)(corner->u / 16777216.0), (float)(corner->v / 16777216.0)}
                };
            }
        }
        if (SDL_RenderGeometry(renderer, hud->nav_texture, triangles, n, NULL, 0) != 0) return 0;
    }
    if (fabs(remainder(bearing, 6.283185307179586)) < 3.141592653589793 / 16) {
        int row, x;
        if (!color(hud, renderer, 138)) return 0;
        for (row = 0; row < 3; ++row)
            for (x = -(2 - row); x <= 2 - row; ++x)
                if (!pixel(renderer, width, 282 + x, 8 + row)) return 0;
    }
    return 1;
}

int tv_hud_draw(const TvHud *hud, SDL_Renderer *renderer, const TvHudState *state)
{
    int width, height, x, length, throttle;
    size_t i;
    double target_x = 0, target_y = 0, target_z = 0;
    int has_target = state->waypoint < state->mission->waypoint_count
                  && tv_route_target_position(&state->mission->waypoints[state->waypoint],
                                              state->objects, state->fighters, state->tanks,
                                              &target_x, &target_y, &target_z);
    char buf[32];
    SDL_Rect dst;
    if (state->tunnel_active) {
        target_x = state->tunnel_exit_x;
        target_y = state->tunnel_exit_y;
        target_z = state->tunnel_exit_z;
    }
    if (SDL_GetRendererOutputSize(renderer, &width, &height)) goto error;
    (void)height;
    dst = (SDL_Rect){0, 0, width, width * HUD_HEIGHT / HUD_WIDTH};
    if (SDL_RenderCopy(renderer, hud->bar, NULL, &dst)) goto error;
    length = state->health->shields * 73 / 65536;
    for (x = 0; x < length;) {
        unsigned index = 180 + (unsigned)(x * 11 / 73);
        int end = x + 1;
        while (end < length && 180 + (unsigned)(end * 11 / 73) == index) ++end;
        SDL_Rect segment = {(175 + x) * width / HUD_WIDTH, 3 * width / HUD_WIDTH,
                            (175 + end) * width / HUD_WIDTH - (175 + x) * width / HUD_WIDTH,
                            3 * width / HUD_WIDTH};
        if (SDL_SetRenderDrawColor(renderer, hud->palette[index * 3],
                                   hud->palette[index * 3 + 1], hud->palette[index * 3 + 2], 255)
            || SDL_RenderFillRect(renderer, &segment)) goto error;
        x = end;
    }
    throttle = (int)(73 * (state->speed - TV_FLIGHT_MIN_SPEED)
                     / (TV_FLIGHT_MAX_SPEED - TV_FLIGHT_MIN_SPEED));
    if (throttle < 0) throttle = 0;
    if (throttle > 73) throttle = 73;
    for (x = 0; x < throttle;) {
        unsigned index = 104 + (unsigned)(x * 23 / 73);
        int end = x + 1;
        SDL_Rect segment;
        while (end < throttle && 104 + (unsigned)(end * 23 / 73) == index) ++end;
        segment = (SDL_Rect){(175 + x) * width / HUD_WIDTH, 12 * width / HUD_WIDTH,
                             (175 + end) * width / HUD_WIDTH - (175 + x) * width / HUD_WIDTH,
                             15 * width / HUD_WIDTH - 12 * width / HUD_WIDTH};
        if (!color(hud, renderer, index) || SDL_RenderFillRect(renderer, &segment)) goto error;
        x = end;
    }
    if (!color(hud, renderer, 63)) goto error;
    snprintf(buf, sizeof(buf), "%d,%d", (int)floor(state->player->x), (int)floor(state->player->z));
    if (!text(renderer, width, 66, 6, buf)) goto error;
    if (has_target) {
        const TvWaypoint *waypoint = &state->mission->waypoints[state->waypoint];
        double dx = target_x - state->player->x;
        double dz = target_z - state->player->z;
        double dy = (waypoint->type == 1 || state->tunnel_active) ? target_y - state->player->y : 0;
        if (!state->tunnel_active) { dx = wrap_delta(dx); dz = wrap_delta(dz); }
        static const char *names[] = {"TGT", "TUN", "CHK", "DUN", "XIT", "BOS", "STR"};
        double bearing = atan2(dx, dz) - state->player->yaw;
        snprintf(buf, sizeof(buf), "%.0f", 16 * hypot(hypot(dx, dz), dy));
        if (!text(renderer, width, 56, 17, buf)
            || !text(renderer, width, 52, 28,
                     waypoint->type >= 0 && waypoint->type <= 6 ? names[waypoint->type] : "---")) goto error;
        if (!nav_marker(hud, renderer, width, bearing)) goto error;
    } else {
        if (!text(renderer, width, 56, 17, "---") || !text(renderer, width, 52, 28, "---")) goto error;
    }
    if (!color(hud, renderer, 63)) goto error;
    if (state->afterburner && state->afterburner->active) {
        snprintf(buf, sizeof(buf), "%d", state->afterburner->fuel);
        if (!text(renderer, width, 153, 6, "FLY") || !text(renderer, width, 131, 17, buf)) goto error;
    } else if (state->weapon && state->weapon->selected_ion) {
        snprintf(buf, sizeof(buf), "%d", state->weapon->ion_ammo);
        if (!text(renderer, width, 153, 6, "ION") || !text(renderer, width, 131, 17, buf)) goto error;
    } else if (!text(renderer, width, 153, 6, "PAC") || !text(renderer, width, 131, 17, "INF"))
        goto error;
    for (i = 0; !state->tunnel_active && i < state->objects->object_count; ++i) {
        const TvObject *obj = &state->objects->objects[i];
        const TvObjectDefinition *def = &state->objects->definitions[obj->definition];
        double dx, dz, dy, right, forward;
        int bx, by, j;
        if (obj->strength <= 0 || obj->destroyed || (def->logic != 7 && def->logic != 10)) continue;
        dx = tv_world_offset_to_map(obj->x, def->offset_x);
        dz = tv_world_offset_to_map(obj->z, def->offset_z);
        dy = obj->y / 1048576.0;
        if (state->fighters && state->fighters[i].enabled) {
            dx = state->fighters[i].x; dz = state->fighters[i].z; dy = state->fighters[i].y;
        } else if (state->tanks && state->tanks[i].pose.enabled) {
            dx = state->tanks[i].pose.x; dz = state->tanks[i].pose.z; dy = state->tanks[i].pose.y;
        }
        dx = wrap_delta(dx - state->player->x); dz = wrap_delta(dz - state->player->z);
        right = dx * cos(state->player->yaw) - dz * sin(state->player->yaw);
        forward = dx * sin(state->player->yaw) + dz * cos(state->player->yaw);
        bx = (int)lround(282 + right * 57 / 8);
        by = (int)lround(30 - forward * 47 / 8);
        if (fabs(right) >= 3.5 || fabs(forward) >= 3.5
            || pow((bx - 282) / 24.0, 2) + pow((by - 30) / 19.0, 2) > 0.85) continue;
        if (!color(hud, renderer, def->logic == 7 ? 148 : 63)) goto error;
        for (j = -1; j <= 1; ++j) if (!pixel(renderer, width, bx + j, by)) goto error;
        if (dy >= state->player->y)
            for (j = -1; j <= 1; ++j) if (!pixel(renderer, width, bx, by + j)) goto error;
    }
    return 1;
error:
    fprintf(stderr, "Cannot draw HUD: %s\n", SDL_GetError());
    return 0;
}

void tv_hud_free(TvHud *hud)
{
    if (!hud) return;
    if (hud->bar) SDL_DestroyTexture(hud->bar);
    if (hud->nav_texture) SDL_DestroyTexture(hud->nav_texture);
    tv_model_free(&hud->nav_model);
    free(hud);
}
