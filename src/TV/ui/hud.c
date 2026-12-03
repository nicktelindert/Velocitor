#include "hud.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static const SDL_Color metal = {74, 81, 83, 255}, dark = {18, 27, 26, 255};
static const SDL_Color green = {172, 216, 164, 255}, orange = {226, 137, 65, 255};
static const SDL_Color target_red = {255, 54, 42, 255};

TvHudLayout tv_hud_layout(int width, int height)
{
    double scale = fmin(width / 1280.0, height / 720.0);
    float w = (float)(width / scale), h = (float)(height / scale);
    return (TvHudLayout){(float)scale, w, h,
        {20, 20, 366, 88}, {w - 208, 20, 188, 188},
        {20, h - 112, 290, 92}, {w - 268, h - 132, 248, 112}};
}

static int ink(SDL_Renderer *renderer, SDL_Color c)
{
    return SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
}

static int rect(SDL_Renderer *renderer, float x, float y, float w, float h, SDL_Color c)
{
    SDL_FRect r = {x, y, w, h};
    return ink(renderer, c) && SDL_RenderFillRect(renderer, &r);
}

static int line(SDL_Renderer *renderer, float x, float y, float xx, float yy, SDL_Color c)
{
    return ink(renderer, c) && SDL_RenderLine(renderer, x, y, xx, yy);
}

static int polygon(SDL_Renderer *renderer, const SDL_FPoint *points, int n, SDL_Color c)
{
    SDL_Vertex vertices[8];
    int indices[18], i;
    for (i = 0; i < n; ++i)
        vertices[i] = (SDL_Vertex){points[i], {c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f}, {0, 0}};
    for (i = 1; i + 1 < n; ++i) {
        indices[(i - 1) * 3] = 0;
        indices[(i - 1) * 3 + 1] = i;
        indices[(i - 1) * 3 + 2] = i + 1;
    }
    return SDL_RenderGeometry(renderer, NULL, vertices, n, indices, (n - 2) * 3);
}

static void bevel_points(SDL_FPoint p[9], SDL_FRect r, float cut)
{
    const SDL_FPoint corners[9] = {
        {r.x + cut, r.y}, {r.x + r.w - cut, r.y}, {r.x + r.w, r.y + cut},
        {r.x + r.w, r.y + r.h - cut}, {r.x + r.w - cut, r.y + r.h},
        {r.x + cut, r.y + r.h}, {r.x, r.y + r.h - cut}, {r.x, r.y + cut},
        {r.x + cut, r.y}
    };
    memcpy(p, corners, sizeof(corners));
}

static int bevel(SDL_Renderer *renderer, SDL_FRect r, float cut, SDL_Color c)
{
    SDL_FPoint p[9];
    bevel_points(p, r, cut);
    return polygon(renderer, p, 8, c);
}

int tv_hud_draw_panel_outline(SDL_Renderer *renderer, SDL_FRect bounds, SDL_Color color)
{
    SDL_FPoint points[9];
    bevel_points(points, (SDL_FRect){bounds.x + 2, bounds.y + 2, bounds.w - 4, bounds.h - 4}, 11);
    return ink(renderer, color) && SDL_RenderLines(renderer, points, 9);
}

static int panel(SDL_Renderer *renderer, SDL_FRect r)
{
    SDL_FRect inset = {r.x + 2, r.y + 2, r.w - 4, r.h - 4};
    SDL_FRect inside = {r.x + 12, r.y + 12, r.w - 24, r.h - 24};
    int i;
    if (!bevel(renderer, (SDL_FRect){r.x + 3, r.y + 4, r.w, r.h}, 12, (SDL_Color){5, 9, 10, 255})
        || !bevel(renderer, r, 12, (SDL_Color){155, 160, 151, 255})
        || !bevel(renderer, inset, 11, metal)) return 0;
    for (i = 4; i < 11; ++i) {
        Uint8 shade = (Uint8)(128 - i * 5);
        if (!line(renderer, r.x + 12, r.y + i, r.x + r.w - 12, r.y + i,
                  (SDL_Color){shade, shade, (Uint8)(shade - 5), 255})
            || !line(renderer, r.x + 12, r.y + r.h - i, r.x + r.w - 12, r.y + r.h - i,
                     (SDL_Color){(Uint8)(shade / 2), (Uint8)(shade / 2 + 5), (Uint8)(shade / 2 + 5), 255}))
            return 0;
    }
    if (!bevel(renderer, (SDL_FRect){inside.x - 1, inside.y - 1, inside.w + 2, inside.h + 2}, 4,
               (SDL_Color){6, 11, 12, 255})
        || !bevel(renderer, inside, 3, dark)) return 0;
    for (i = 0; i < 4; ++i) {
        float x = i & 1 ? r.x + r.w - 12 : r.x + 6;
        float y = i & 2 ? r.y + r.h - 12 : r.y + 6;
        if (!bevel(renderer, (SDL_FRect){x, y, 6, 6}, 1, (SDL_Color){9, 14, 14, 255})
            || !rect(renderer, x + 1, y + 1, 4, 4, (SDL_Color){135, 141, 132, 255})
            || !line(renderer, x + 2, y + 2, x + 4, y + 4, (SDL_Color){28, 35, 33, 255})) return 0;
    }
    return line(renderer, r.x + 3, r.y + 14, r.x + 3, r.y + r.h - 14, (SDL_Color){115, 123, 116, 255})
        && line(renderer, r.x + r.w - 3, r.y + 14, r.x + r.w - 3, r.y + r.h - 14, (SDL_Color){28, 38, 37, 255})
        && line(renderer, r.x + 17, r.y + r.h - 5, r.x + 38, r.y + r.h - 5, orange)
        && line(renderer, r.x + r.w - 38, r.y + 5, r.x + r.w - 17, r.y + 5, orange);
}

static int text(SDL_Renderer *renderer, float x, float y, float scale, const char *label, SDL_Color c)
{
    static const char chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-.,%:/ '!?()&;+\"=$<>_|";
    static const unsigned char glyphs[][5] = {
        {31,17,17,17,31},{0,18,31,16,0},{29,21,21,21,23},{17,21,21,21,31},
        {7,4,4,4,31},{23,21,21,21,29},{31,21,21,21,29},{1,1,1,1,31},
        {31,21,21,21,31},{23,21,21,21,31},
        {30,5,5,5,30},{31,21,21,21,10},{14,17,17,17,17},{31,17,17,17,14},
        {31,21,21,21,17},{31,5,5,5,1},{14,17,21,21,29},{31,4,4,4,31},
        {17,17,31,17,17},{8,16,16,16,15},{31,4,10,17,0},{31,16,16,16,16},
        {31,2,4,2,31},{31,2,4,8,31},{14,17,17,17,14},{31,5,5,5,2},
        {14,17,25,17,30},{31,5,13,21,18},{23,21,21,21,29},{1,1,31,1,1},
        {15,16,16,16,15},{7,8,16,8,7},{31,8,4,8,31},{17,10,4,10,17},
        {1,2,28,2,1},{17,25,21,19,17},
        {4,4,4,4,4},{0,16,16,0,0},{0,16,8,0,0},{19,11,4,26,25},
        {0,10,10,0,0},{16,8,4,2,1},{0,0,0,0,0},
        {0,3,0,0,0},{0,0,23,0,0},{1,1,21,5,2},
        {0,14,17,0,0},{0,0,17,14,0},{10,21,21,10,16},
        {0,26,10,0,0},{4,4,31,4,4},{0,3,0,3,0},
        {10,10,10,10,10},{18,21,31,21,9},{4,10,17,0,0},
        {0,0,17,10,4},{16,16,16,16,16},{0,0,31,0,0}
    };
    size_t i;
    for (i = 0; label[i]; ++i) {
        const char *found = strchr(chars, label[i]);
        SDL_FRect pixels[25];
        int col, row, count = 0;
        if (!found) {
            fprintf(stderr, "Unsupported HUD character: %c\n", label[i]);
            return 0;
        }
        for (col = 0; col < 5; ++col)
            for (row = 0; row < 5; ++row)
                if ((glyphs[found - chars][col] >> row) & 1)
                    pixels[count++] = (SDL_FRect){x + ((float)i * 7 + col) * scale, y + row * scale, scale, scale};
        if (count && (!ink(renderer, c) || !SDL_RenderFillRects(renderer, pixels, count))) return 0;
    }
    return 1;
}

int tv_hud_draw_panel(SDL_Renderer *renderer, SDL_FRect bounds)
{
    return panel(renderer, bounds);
}

int tv_hud_draw_text(SDL_Renderer *renderer, float x, float y, float scale,
                      const char *label, SDL_Color color)
{
    return text(renderer, x, y, scale, label, color);
}

static int meter(SDL_Renderer *renderer, float x, float y, float width, double fraction, SDL_Color c)
{
    float fill = width * (float)fmax(0, fmin(1, fraction));
    if (!rect(renderer, x - 2, y - 2, width + 4, 16, (SDL_Color){89, 97, 88, 255})
        || !rect(renderer, x - 1, y - 1, width + 2, 14, (SDL_Color){3, 10, 11, 255})) return 0;
    return fill <= 0 || (rect(renderer, x, y, fill, 12, c)
        && line(renderer, x, y + 1, x + fill, y + 1, (SDL_Color){205, 213, 181, 255})
        && line(renderer, x, y + 11, x + fill, y + 11, (SDL_Color){36, 51, 48, 255}));
}

static double wrap_delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

static void count_label(char *label, size_t size, int value)
{
    if (value >= 1000000000) snprintf(label, size, "%.1fG", value / 1000000000.0);
    else if (value >= 1000000) snprintf(label, size, "%dM", value / 1000000);
    else if (value >= 1000) snprintf(label, size, "%dK", value / 1000);
    else snprintf(label, size, "%d", value);
}

static int circle(SDL_Renderer *renderer, float x, float y, float radius, SDL_Color c)
{
    SDL_FPoint points[65];
    int i;
    for (i = 0; i <= 64; ++i) {
        double angle = i * 6.283185307179586 / 64;
        points[i] = (SDL_FPoint){x + radius * (float)cos(angle), y + radius * (float)sin(angle)};
    }
    return ink(renderer, c) && SDL_RenderLines(renderer, points, 65);
}

static int radar(SDL_Renderer *renderer, SDL_FRect r, const TvHudState *state,
                  int has_target, double bearing)
{
    float cx = r.x + r.w / 2, cy = r.y + r.h / 2, radius = r.w / 2 - 20;
    SDL_Color grid = {55, 87, 68, 255};
    const SDL_FPoint ship[3] = {{cx, cy - 7}, {cx - 5, cy + 5}, {cx + 5, cy + 5}};
    size_t i;
    int ring;
    for (ring = 1; ring <= 3; ++ring)
        if (!circle(renderer, cx, cy, radius * ring / 3, grid)) return 0;
    for (ring = 0; ring < 12; ++ring) {
        double angle = ring * 6.283185307179586 / 12;
        float dx = (float)cos(angle), dy = (float)sin(angle);
        if (!line(renderer, cx + dx * (radius - 3), cy + dy * (radius - 3),
                  cx + dx * (radius + 2), cy + dy * (radius + 2), green)) return 0;
    }
    if (!line(renderer, cx - radius, cy, cx + radius, cy, grid)
        || !line(renderer, cx, cy - radius, cx, cy + radius, grid)
        || !polygon(renderer, ship, 3, green)) return 0;
    for (i = 0; !state->tunnel_active && i < state->objects->object_count; ++i) {
        const TvObject *obj = &state->objects->objects[i];
        const TvObjectDefinition *def = &state->objects->definitions[obj->definition];
        double x, z, y, dx, dz, right, forward;
        if (obj->strength <= 0 || obj->destroyed) continue;
        if (def->logic != 7 && def->logic != 10) continue;
        x = tv_world_offset_to_map(obj->x, def->offset_x);
        z = tv_world_offset_to_map(obj->z, def->offset_z);
        y = obj->y / 1048576.0;
        if (state->fighters && state->fighters[i].enabled) {
            x = state->fighters[i].x; y = state->fighters[i].y; z = state->fighters[i].z;
        } else if (state->tanks && state->tanks[i].pose.enabled) {
            x = state->tanks[i].pose.x; y = state->tanks[i].pose.y; z = state->tanks[i].pose.z;
        }
        dx = wrap_delta(x - state->player->x); dz = wrap_delta(z - state->player->z);
        right = dx * cos(state->player->yaw) - dz * sin(state->player->yaw);
        forward = dx * sin(state->player->yaw) + dz * cos(state->player->yaw);
        if (fabs(right) >= 3.5 || fabs(forward) >= 3.5 || hypot(right, forward) >= 3.7) continue;
        {
            float bx = cx + (float)(right / 4) * radius, by = cy - (float)(forward / 4) * radius;
            SDL_Color c = def->logic == 10 ? green : orange;
            if (!rect(renderer, bx - 2, by - 1, 5, 3, c)) return 0;
            if (y >= state->player->y && !rect(renderer, bx - 1, by - 2, 3, 5, c)) return 0;
        }
    }
    if (has_target) {
        float x = cx + (float)sin(bearing) * (radius - 4), y = cy - (float)cos(bearing) * (radius - 4);
        if (!rect(renderer, x - 5, y - 5, 10, 10, dark)
            || !rect(renderer, x - 3, y - 3, 6, 6, target_red)) return 0;
    }
    return 1;
}

int tv_hud_draw(SDL_Renderer *renderer, const TvHudState *state)
{
    int width, height, ok = 0, has_target;
    float old_x, old_y;
    double tx = 0, ty = 0, tz = 0, distance = 0, bearing = 0;
    TvHudLayout layout;
    SDL_FRect vitals, weapon, nav;
    const TvWaypoint *waypoint = state->waypoint < state->mission->waypoint_count
                              ? &state->mission->waypoints[state->waypoint] : NULL;
    const char *target = "---";
    char buf[64];
    if (!SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) goto error;
    layout = tv_hud_layout(width, height);
    SDL_GetRenderScale(renderer, &old_x, &old_y);
    if (!SDL_SetRenderScale(renderer, layout.scale, layout.scale)) goto error;
    vitals = layout.vitals; weapon = layout.weapon; nav = layout.navigation;
    has_target = state->tunnel_active || (waypoint && tv_route_target_position(waypoint,
        state->objects, state->fighters, state->tanks, &tx, &ty, &tz));
    if (state->tunnel_active) {
        tx = state->tunnel_exit_x; ty = state->tunnel_exit_y; tz = state->tunnel_exit_z;
    }
    if (has_target) {
        double dx = tx - state->player->x, dz = tz - state->player->z;
        double dy = state->tunnel_active || (waypoint && waypoint->type == 1) ? ty - state->player->y : 0;
        static const char *names[] = {"TGT", "TUN", "CHK", "DUN", "XIT", "BOS", "STR"};
        if (!state->tunnel_active) { dx = wrap_delta(dx); dz = wrap_delta(dz); }
        distance = 16 * hypot(hypot(dx, dz), dy);
        bearing = atan2(dx, dz) - state->player->yaw;
        target = state->tunnel_active ? "XIT"
              : waypoint && waypoint->type >= 0 && waypoint->type <= 6 ? names[waypoint->type] : "---";
    }
    if (!panel(renderer, vitals) || !panel(renderer, layout.radar)
        || !panel(renderer, weapon) || !panel(renderer, nav)) goto restore;
    snprintf(buf, sizeof(buf), "%d%%", (int)lround(state->health->shields * 100.0 / 65535));
    if (!text(renderer, vitals.x + 22, vitals.y + 24, 2, "SHIELDS", green)
        || !meter(renderer, vitals.x + 134, vitals.y + 22, 140, state->health->shields / 65535.0, orange)
        || !text(renderer, vitals.x + 290, vitals.y + 24, 2, buf, green)
        || !text(renderer, vitals.x + 22, vitals.y + 54, 2, "BOOST",
                 state->afterburner && state->afterburner->active ? orange : green)
        || !meter(renderer, vitals.x + 134, vitals.y + 52, 140,
                  state->afterburner ? state->afterburner->unlimited ? 1 :
                      state->afterburner->fuel / 120.0 : 0, (SDL_Color){59, 160, 201, 255}))
        goto restore;
    if (state->afterburner && state->afterburner->unlimited) SDL_strlcpy(buf, "INF", sizeof(buf));
    else count_label(buf, sizeof(buf), state->afterburner ? state->afterburner->fuel : 0);
    if (!text(renderer, vitals.x + 290, vitals.y + 54, 2, buf, green)) goto restore;
    if (state->health->invisibility_time > 0 || state->health->invincibility_time > 0) {
        double remaining = state->health->invisibility_time > 0
                         ? state->health->invisibility_time : state->health->invincibility_time;
        snprintf(buf, sizeof(buf), "POWER %d", (int)(remaining / TV_GAME_SECOND));
        if (!text(renderer, vitals.x + 220, vitals.y + 5, 1, buf, green)) goto restore;
    }
    {
        const SDL_FPoint icon[3] = {{weapon.x + 54, weapon.y + 34},
            {weapon.x + 80, weapon.y + 46}, {weapon.x + 54, weapon.y + 58}};
        static const char *names[] = {"P.A.C.", "I.O.N.", "R.T.L.", "M.A.M.", "S.A.D.", "S.W.T.", "D.A.M."};
        TvGun gun = state->weapon ? state->weapon->selected : TV_GUN_PAC;
        int count = state->weapon ? tv_weapon_ammo(state->weapon, gun) : -1;
        if (!polygon(renderer, icon, 3, green)
            || !rect(renderer, weapon.x + 24, weapon.y + 40, 34, 3, green)
            || !rect(renderer, weapon.x + 24, weapon.y + 49, 34, 3, green)
            || !line(renderer, weapon.x + 94, weapon.y + 22, weapon.x + 94, weapon.y + 70, green)
            || !text(renderer, weapon.x + 110, weapon.y + 26, 2, names[gun], green)) goto restore;
        if (count >= 0) {
            char ammo[16];
            count_label(ammo, sizeof(ammo), count);
            snprintf(buf, sizeof(buf), "AMMO %s", ammo);
        } else snprintf(buf, sizeof(buf), "AMMO INF");
        if (!text(renderer, weapon.x + 110, weapon.y + 54, 2, buf, green)) goto restore;
    }
    if (!text(renderer, nav.x + 24, nav.y + 22, 2, "TARGET", green)
        || !line(renderer, nav.x + 24, nav.y + 39, nav.x + nav.w - 24, nav.y + 39, (SDL_Color){73, 101, 77, 255})
        || !text(renderer, nav.x + 24, nav.y + 49, 2, target, green)) goto restore;
    if (has_target) snprintf(buf, sizeof(buf), "DIST %.0f", distance);
    else snprintf(buf, sizeof(buf), "DIST ---");
    if (!text(renderer, nav.x + 24, nav.y + 76, 2, buf, green)
        || !radar(renderer, layout.radar, state, has_target, bearing)) goto restore;
    if (!state->tunnel_active && waypoint && waypoint->type == 5 && waypoint->boss_id >= 0
        && (size_t)waypoint->boss_id < state->objects->object_count) {
        const TvObject *boss = &state->objects->objects[waypoint->boss_id];
        if (boss->initial_strength > 0) {
            float left = layout.width / 2 - 150, top = layout.height - 70;
            if (!rect(renderer, left - 12, top - 8, 324, 42, dark)
                || !text(renderer, left, top, 2, "BOSS", green)
                || !meter(renderer, left + 66, top, 226,
                          boss->strength / (double)boss->initial_strength, target_red)) goto restore;
        }
    }
    ok = 1;
restore:
    if (!SDL_SetRenderScale(renderer, old_x, old_y)) ok = 0;
    if (ok) return 1;
error:
    fprintf(stderr, "Cannot draw HUD: %s\n", SDL_GetError());
    return 0;
}

int tv_hud_draw_fps(SDL_Renderer *renderer, unsigned fps)
{
    int width, height, ok;
    float old_x, old_y;
    char label[32];
    TvHudLayout layout;
    if (!SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) goto error;
    layout = tv_hud_layout(width, height);
    SDL_GetRenderScale(renderer, &old_x, &old_y);
    if (!SDL_SetRenderScale(renderer, layout.scale, layout.scale)) goto error;
    snprintf(label, sizeof(label), "FPS %u", fps);
    ok = rect(renderer, layout.width / 2 - 82, layout.height - 30, 164, 20, (SDL_Color){6, 14, 13, 255})
        && text(renderer, layout.width / 2 - 76, layout.height - 24, 2, label, green);
    if (!SDL_SetRenderScale(renderer, old_x, old_y)) ok = 0;
    if (ok) return 1;
error:
    fprintf(stderr, "Cannot draw FPS counter: %s\n", SDL_GetError());
    return 0;
}
