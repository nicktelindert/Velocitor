#include "hud.h"
#include "ai_scale.h"
#include "texture.h"
#include "tv_data.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HUD_WIDTH = 320, HUD_HEIGHT = 64, HUD_SPLIT = 242 };

/* The original status bar: STATBAR.RAW with the radar interior cleared for
   blips, the VGA palette for the gauges, and the NAVTARG.BIN marker model.
   The bar texture is run through the enhanced texture pipeline when it is
   available, so the HUD stays crisp at modern resolutions. */
struct TvHud {
    SDL_Texture *bar, *nav_texture;
    TvModel nav_model;
    unsigned char palette[768];
    /* The raw status-bar indices let an F5/F6 factor change rebuild the
       bar in place. */
    unsigned char bar_pixels[HUD_WIDTH * HUD_HEIGHT];
    int bar_width, bar_height;
    /* The clean radar ring from the HUD atlas; NULL falls back to the
       status bar's own radar section. */
    SDL_Texture *ring;
    /* The widescreen HUD artwork (the full-frame overlay); NULL falls back
       to the split status bar. */
    SDL_Texture *wide_hud;
    /* The flight HUD style: 0 = classic (the whole status bar centred in
       the 4:3 region), 1 = wide (the gauges at the left edge, the radar at
       the right edge, the objective panel between them). */
    int wide;
};

/* The view of the centered bar: the original 320x64 layout mapped onto the
   output. The original presentation stretches the layout to a centred 4:3
   region the way the DOS front end did (the vertical scale is 1.2x the
   horizontal one, so the radar dial is a circle); the stretch presentation
   scales both axes to the window width. */
typedef struct {
    float x, y, kx, ky;
} BarView;

static float bar_x(const BarView *view, int px) { return view->x + px * view->kx; }
static float bar_y(const BarView *view, int py) { return view->y + py * view->ky; }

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

/* Build the status-bar texture from the raw indices, AI-upscaled 2x at
   load time; NULL on failure. The dial interior stays transparent through
   the mask. */
static SDL_Texture *bar_texture(const TvHud *hud, SDL_Renderer *renderer,
                                int *width_out, int *height_out)
{
    SDL_Surface *surface, *scaled;
    SDL_Texture *texture;
    int x, y;
    *width_out = HUD_WIDTH;
    *height_out = HUD_HEIGHT;
    surface = SDL_CreateSurface(HUD_WIDTH, HUD_HEIGHT, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        fprintf(stderr, "Cannot allocate HUD surface: %s\n", SDL_GetError());
        return NULL;
    }
    for (y = 0; y < HUD_HEIGHT; ++y) {
        unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
        for (x = 0; x < HUD_WIDTH; ++x) {
            int source_x = x == 0 ? 1 : x;
            unsigned index = hud->bar_pixels[y * HUD_WIDTH + source_x];
            row[4 * x] = hud->palette[index * 3];
            row[4 * x + 1] = hud->palette[index * 3 + 1];
            row[4 * x + 2] = hud->palette[index * 3 + 2];
            row[4 * x + 3] = index ? 255 : 0;
        }
    }
    scaled = tv_ai_scale_2x(surface);
    if (scaled) {
        SDL_DestroySurface(surface);
        surface = scaled;
        *width_out = HUD_WIDTH * 2;
        *height_out = HUD_HEIGHT * 2;
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    if (!texture) {
        fprintf(stderr, "Cannot create HUD texture: %s\n", SDL_GetError());
        return NULL;
    }
    if (!SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND)
        || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)) {
        fprintf(stderr, "Cannot prepare HUD texture: %s\n", SDL_GetError());
        SDL_DestroyTexture(texture);
        return NULL;
    }
    return texture;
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
    /* The dial interior stays transparent: the radar content is drawn first
       and the status bar goes over it, so only the dial shows through. */
    (void)queue;
    (void)first;
    (void)last;
    (void)radar;
    /* The xBRZ build upscales the status bar as well; the dial
       interior stays transparent through the mask. */
    memcpy(hud->bar_pixels, pixels, sizeof(hud->bar_pixels));
    hud->bar = bar_texture(hud, renderer, &hud->bar_width, &hud->bar_height);
    if (!hud->bar) goto fail;
    {
        SDL_Surface *atlas = tv_surface_from_png("assets/hud/atlas.png");
        if (atlas) {
            hud->ring = SDL_CreateTextureFromSurface(renderer, atlas);
            SDL_DestroySurface(atlas);
            if (hud->ring && !SDL_SetTextureScaleMode(hud->ring, SDL_SCALEMODE_LINEAR)) {
                fprintf(stderr, "Cannot prepare HUD atlas: %s\n", SDL_GetError());
                goto fail;
            }
        } else
            fprintf(stderr, "HUD atlas unavailable; the wide style uses the status bar's radar\n");
        atlas = tv_surface_from_png("assets/hud/wide-hud.png");
        if (atlas) {
            hud->wide_hud = SDL_CreateTextureFromSurface(renderer, atlas);
            SDL_DestroySurface(atlas);
            if (hud->wide_hud && !SDL_SetTextureScaleMode(hud->wide_hud, SDL_SCALEMODE_LINEAR)) {
                fprintf(stderr, "Cannot prepare wide HUD: %s\n", SDL_GetError());
                goto fail;
            }
        } else
            fprintf(stderr, "Wide HUD artwork unavailable; the wide style uses the split status bar\n");
    }
    surface = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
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
    SDL_DestroySurface(surface);
    surface = NULL;
    if (!hud->nav_texture || !SDL_SetTextureScaleMode(hud->nav_texture, SDL_SCALEMODE_NEAREST)) {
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
    tv_pod_free(&pod);
    return hud;
fail:
    if (surface) SDL_DestroySurface(surface);
    tv_pod_free(&pod);
    tv_hud_free(hud);
    return NULL;
}

static double wrap_delta(double value)
{
    return value - floor((value + 128.0) / 256.0) * 256.0;
}

void tv_hud_set_wide(TvHud *hud, int wide)
{
    if (hud) hud->wide = wide ? 1 : 0;
}

static int color(const TvHud *hud, SDL_Renderer *renderer, unsigned index)
{
    return SDL_SetRenderDrawColor(renderer, hud->palette[index * 3],
                                  hud->palette[index * 3 + 1], hud->palette[index * 3 + 2], 255);
}

static int pixel(SDL_Renderer *renderer, const BarView *view, int x, int y)
{
    SDL_FRect r = {bar_x(view, x), bar_y(view, y), view->kx, view->ky};
    return SDL_RenderFillRect(renderer, &r);
}

/* The status bar font: the original small character set, centred on x. */
static int bar_text_at(SDL_Renderer *renderer, float ox, float oy, float kx, float ky,
                       float center, float y, const char *s)
{
    static const char *chars = "0123456789,-.TGCUNXIDOSHKB RPAFLYEWMVJ:";
    static const unsigned char glyphs[][5] = {
        {31,17,17,17,31},{0,18,31,16,0},{29,21,21,21,23},{17,21,21,21,31},
        {7,4,4,4,31},{23,21,21,21,29},{31,21,21,21,29},{1,1,1,1,31},
        {31,21,21,21,31},{23,21,21,21,31},{0,16,8,0,0},{4,4,4,4,4},
        {0,16,16,0,0},{1,1,31,1,1},{31,17,21,21,29},{14,17,17,17,17},
        {31,16,16,16,31},{31,2,4,8,31},{17,10,4,10,17},{0,17,31,17,0},
        {31,17,17,10,4},        {31,17,17,17,31},{23,21,21,21,29},{31,4,4,4,31},{31,4,10,17,0},
        {31,21,21,21,10},{0,0,0,0,0},{31,5,13,21,18},
        {31,5,5,5,2},{30,5,5,5,30},{31,5,5,5,1},{31,16,16,16,16},{3,4,24,4,3},
        {31,21,21,17,17},{15,16,12,16,15},{31,2,4,2,31},{3,12,16,12,3},
        {8,16,16,0,15},{10,0,0,0,0}
    };
    float start = center - strlen(s) * 3.0f;
    size_t i;
    for (i = 0; s[i]; ++i) {
        const char *found = strchr(chars, s[i]);
        SDL_FRect pixels[25];
        int count = 0, col, row;
        if (!found) continue;
        for (col = 0; col < 5; ++col)
            for (row = 0; row < 5; ++row)
                if ((glyphs[found - chars][col] >> row) & 1)
                    pixels[count++] = (SDL_FRect){
                        ox + (start + (int)i * 6 + col) * kx, oy + (y + row) * ky, kx, ky};
        if (count && !SDL_RenderFillRects(renderer, pixels, count)) return 0;
    }
    return 1;
}

static int bar_text(SDL_Renderer *renderer, const BarView *view, int center, int y, const char *s)
{
    return bar_text_at(renderer, view->x, view->y, view->kx, view->ky, center, y, s);
}

/* One gauge row of the original paintBossBar: the palette index steps from
   0x68 toward 0x68 + 23 * fill in 16.16, two pixels per step, with the
   half-step rounding on the even pixel of even rows and the odd pixel of odd
   rows so the ramp dithers. */
static int boss_gauge_row(const TvHud *hud, SDL_Renderer *renderer, float ox, float oy,
                          float kx, float ky, int x, int y, int length, double fill, int row)
{
    int i;
    if (length <= 0) return 1;
    for (i = 0; i < length; ++i) {
        double t = (double)i / length;
        int index = (int)(23.0 * fill * t
                          + ((((i & 1) == 0) == ((row & 1) == 0)) ? 0.5 : 0.0));
        SDL_FRect r = {ox + (x + i) * kx, oy + y * ky, kx, ky};
        if (index > 23) index = 23;
        if (!color(hud, renderer, 104 + index) || !SDL_RenderFillRect(renderer, &r)) return 0;
    }
    return 1;
}

/* The original boss gauge (paintBossBar): a box of palette 8 around the lit
   label, then seven rows of the dithered palette ramp at the bottom of the
   3D window. The route keeps the boss full while its parts live. */
static int boss_bar(const TvHud *hud, SDL_Renderer *renderer, const BarView *view,
                    float height, double fill)
{
    int label_width = 4 * 6, bar_start = 5 + label_width + 2, bar_end = HUD_WIDTH - 5;
    int row;
    float x = view->x, y = height - 12 * view->ky;
    SDL_FRect box = {x + 4 * view->kx, y, (label_width + 3) * view->kx, 9 * view->ky};
    if (!color(hud, renderer, 8) || !SDL_RenderFillRect(renderer, &box)) return 0;
    if (!bar_text_at(renderer, x, y, view->kx, view->ky, 5 + label_width / 2, 1, "BOSS")) return 0;
    for (row = 0; row < 7; ++row)
        if (!boss_gauge_row(hud, renderer, x, y, view->kx, view->ky, bar_start, row,
                            (int)((bar_end - bar_start) * fill), fill, row)) return 0;
    return 1;
}

static int nav_marker(const TvHud *hud, SDL_Renderer *renderer, const BarView *view, double bearing)
{
    size_t i, j;
    double c = cos(bearing), s = sin(bearing), scale = 26.0 / hud->nav_model.scale;
    for (i = 0; i < hud->nav_model.face_count; ++i) {
        const TvModelFace *face = &hud->nav_model.faces[i];
        SDL_Vertex triangles[18];
        int n = 0;
        for (j = 1; j + 1 < face->corner_count; ++j) {
            size_t indices[3] = {0, j, j + 1}, k;
            double sx[3], sy[3];
            for (k = 0; k < 3; ++k) {
                const TvModelCorner *corner = &face->corners[indices[k]];
                const TvModelVertex *vertex = &hud->nav_model.vertices[corner->vertex];
                double px = -vertex->x * scale, py = -vertex->y * scale;
                sx[k] = bar_x(view, 282) + (float)((px * c - py * s) * view->kx);
                sy[k] = bar_y(view, 30) + (float)((px * s + py * c) * view->ky);
                /* The vertex colour is a normalised float: 255 would saturate
                   the texture multiply on the GPU renderer (a white arrow). */
                triangles[n++] = (SDL_Vertex){
                    {(float)sx[k], (float)sy[k]},
                    {1, 1, 1, 1},
                    {(float)(corner->u / 16777216.0), (float)(corner->v / 16777216.0)}
                };
            }
            /* The model faces are single-sided: skip the back-facing triangles
               so the mirrored back of each part does not draw over the front. */
            if ((sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]) >= 0) {
                n = 0;
                continue;
            }
        }
        if (n && !SDL_RenderGeometry(renderer, hud->nav_texture, triangles, n, NULL, 0)) return 0;
    }
    if (fabs(remainder(bearing, 6.283185307179586)) < 3.141592653589793 / 16) {
        int row, x;
        if (!color(hud, renderer, 138)) return 0;
        for (row = 0; row < 3; ++row)
            for (x = -(2 - row); x <= 2 - row; ++x)
                if (!pixel(renderer, view, 282 + x, 8 + row)) return 0;
    }
    return 1;
}

/* The wide presentation: the atlas artwork (assets/hud/wide-hud.png,
   2688x1512) spans the full window and the classic readouts map onto its
   displays. The layout constants are the artwork's pixel coordinates. */
enum { TV_WIDE_W = 2688, TV_WIDE_H = 1512 };

static int wide_draw(const TvHud *hud, SDL_Renderer *renderer, const TvHudState *state,
                     int width, int height)
{
    static const struct { float x, y, w, h; } display[] = {
        {330, 45, 480, 80},    /* the sector */
        {330, 150, 295, 95},   /* the distance */
        {320, 260, 230, 90},   /* the nav target */
        {1130, 45, 300, 80},   /* the weapon */
        {950, 150, 300, 95},   /* the ammo */
    };
    static const struct { float x, y, w, h; } groove[] = {
        {1523, 29, 502, 48},   /* the shield */
        {1523, 100, 502, 47},  /* the throttle */
    };
    static const char *const names[] = {"TGT", "TUN", "CHK", "DUN", "XIT", "BOS", "STR"};
    static const char *const guns[] = {"PAC", "ION", "RTL", "MAM", "SAD", "SWT", "DAM"};
    const float sx = width / (float)TV_WIDE_W, sy = height / (float)TV_WIDE_H;
    /* The radar's dial: the centre and the radius in the artwork's pixels;
       the classic radar unit maps isotropically onto it. */
    const float dial_x = 2368, dial_y = 311, dial_r = 236;
    const float unit = dial_r / 24.0f * sx;
    BarView radar = {dial_x * sx - 282 * unit, dial_y * sy - 30 * unit, unit, unit};
    const float text_kx = 9.0f * sx, text_ky = 9.0f * sy;
    char buf[32];
    double target_x = 0, target_y = 0, target_z = 0;
    int has_target, x, length, throttle;
    size_t i;

    if (!SDL_RenderTexture(renderer, hud->wide_hud, NULL,
                           &(SDL_FRect){0, 0, (float)width, (float)height})) return 0;
    /* The radar content on the baked dial. */
    has_target = state->waypoint < state->mission->waypoint_count
        && tv_route_target_position(&state->mission->waypoints[state->waypoint],
                                    state->objects, state->fighters, state->tanks,
                                    &target_x, &target_y, &target_z);
    if (state->tunnel_active) {
        target_x = state->tunnel_exit_x;
        target_y = state->tunnel_exit_y;
        target_z = state->tunnel_exit_z;
    }
    if (has_target) {
        double dx = target_x - state->player->x;
        double dz = target_z - state->player->z;
        if (!state->tunnel_active) { dx = wrap_delta(dx); dz = wrap_delta(dz); }
        if (!nav_marker(hud, renderer, &radar, atan2(dx, dz) - state->player->yaw)) return 0;
    }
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
        {
            /* The original blips have a black outline: a plus for objects at
               or above the player's height, a dash for those below. */
            int above = dy >= state->player->y;
            if (!color(hud, renderer, 0)) return 0;
            for (j = -2; j <= 2; ++j) if (!pixel(renderer, &radar, bx + j, by)) return 0;
            if (above)
                for (j = -2; j <= 2; ++j) if (!pixel(renderer, &radar, bx, by + j)) return 0;
            if (!color(hud, renderer, def->logic == 7 ? 148 : 63)) return 0;
            for (j = -1; j <= 1; ++j) if (!pixel(renderer, &radar, bx + j, by)) return 0;
            if (above)
                for (j = -1; j <= 1; ++j) if (!pixel(renderer, &radar, bx, by + j)) return 0;
        }
    }
    /* The gauge fills over the artwork's grooves. */
    length = state->health->shields * 73 / 65536;
    for (x = 0; x < length;) {
        unsigned index = 180 + (unsigned)(x * 11 / 73);
        int end = x + 1;
        while (end < length && 180 + (unsigned)(end * 11 / 73) == index) ++end;
        {
            SDL_FRect segment = {(groove[0].x + 6 + x * (groove[0].w - 12) / 73.0f) * sx,
                                 (groove[0].y + 6) * sy,
                                 (end - x) * (groove[0].w - 12) / 73.0f * sx,
                                 (groove[0].h - 12) * sy};
            if (!color(hud, renderer, index) || !SDL_RenderFillRect(renderer, &segment)) return 0;
        }
        x = end;
    }
    throttle = (int)(73 * (state->speed - TV_FLIGHT_MIN_SPEED)
                     / (TV_FLIGHT_MAX_SPEED - TV_FLIGHT_MIN_SPEED));
    if (throttle < 0) throttle = 0;
    if (throttle > 73) throttle = 73;
    for (x = 0; x < throttle;) {
        unsigned index = 104 + (unsigned)(x * 23 / 73);
        int end = x + 1;
        SDL_FRect segment;
        while (end < throttle && 104 + (unsigned)(end * 23 / 73) == index) ++end;
        segment = (SDL_FRect){(groove[1].x + 6 + x * (groove[1].w - 12) / 73.0f) * sx,
                              (groove[1].y + 6) * sy,
                              (end - x) * (groove[1].w - 12) / 73.0f * sx,
                              (groove[1].h - 12) * sy};
        if (!color(hud, renderer, index) || !SDL_RenderFillRect(renderer, &segment)) return 0;
        x = end;
    }
    /* The readouts. */
    if (!color(hud, renderer, 63)) return 0;
    snprintf(buf, sizeof(buf), "%d,%d", (int)floor(state->player->x), (int)floor(state->player->z));
    if (!bar_text_at(renderer, display[0].x * sx, display[0].y * sy, text_kx, text_ky,
                     display[0].w * sx / text_kx / 2 + .5f, display[0].h * sy / text_ky / 2 - 2.5f, buf))
        return 0;
    if (has_target) {
        const TvWaypoint *waypoint = &state->mission->waypoints[state->waypoint];
        double dx = target_x - state->player->x;
        double dz = target_z - state->player->z;
        double dy = (waypoint->type == 1 || state->tunnel_active) ? target_y - state->player->y : 0;
        if (!state->tunnel_active) { dx = wrap_delta(dx); dz = wrap_delta(dz); }
        snprintf(buf, sizeof(buf), "%.0f", 16 * hypot(hypot(dx, dz), dy));
        if (!bar_text_at(renderer, display[1].x * sx, display[1].y * sy, text_kx, text_ky,
                         display[1].w * sx / text_kx / 2 + .5f, display[1].h * sy / text_ky / 2 - 2.5f, buf)
            || !bar_text_at(renderer, display[2].x * sx, display[2].y * sy, text_kx, text_ky,
                            display[2].w * sx / text_kx / 2 + .5f, display[2].h * sy / text_ky / 2 - 2.5f,
                            waypoint->type >= 0 && waypoint->type <= 6
                            ? names[waypoint->type] : "---"))
            return 0;
    } else {
        if (!bar_text_at(renderer, display[1].x * sx, display[1].y * sy, text_kx, text_ky,
                         display[1].w * sx / text_kx / 2 + .5f, display[1].h * sy / text_ky / 2 - 2.5f, "---")
            || !bar_text_at(renderer, display[2].x * sx, display[2].y * sy, text_kx, text_ky,
                            display[2].w * sx / text_kx / 2 + .5f, display[2].h * sy / text_ky / 2 - 2.5f, "---"))
            return 0;
    }
    if (state->afterburner && state->afterburner->active) {
        if (state->afterburner->unlimited) snprintf(buf, sizeof(buf), "INF");
        else snprintf(buf, sizeof(buf), "%d", state->afterburner->fuel);
        if (!bar_text_at(renderer, display[3].x * sx, display[3].y * sy, text_kx, text_ky,
                         display[3].w * sx / text_kx / 2 + .5f, display[3].h * sy / text_ky / 2 - 2.5f, "FLY")
            || !bar_text_at(renderer, display[4].x * sx, display[4].y * sy, text_kx, text_ky,
                            display[4].w * sx / text_kx / 2 + .5f, display[4].h * sy / text_ky / 2 - 2.5f, buf))
            return 0;
    } else if (state->weapon) {
        int ammo = tv_weapon_ammo(state->weapon, state->weapon->selected);
        snprintf(buf, sizeof(buf), ammo >= 0 ? "%d" : "INF", ammo);
        if (!bar_text_at(renderer, display[3].x * sx, display[3].y * sy, text_kx, text_ky,
                         display[3].w * sx / text_kx / 2 + .5f, display[3].h * sy / text_ky / 2 - 2.5f,
                         state->weapon->selected >= 0
                         && (size_t)state->weapon->selected < sizeof(guns) / sizeof(*guns)
                         ? guns[state->weapon->selected] : "---")
            || !bar_text_at(renderer, display[4].x * sx, display[4].y * sy, text_kx, text_ky,
                            display[4].w * sx / text_kx / 2 + .5f, display[4].h * sy / text_ky / 2 - 2.5f, buf))
            return 0;
    }
    /* The boss gauge: the full-width bottom bar. */
    if (state->waypoint < state->mission->waypoint_count) {
        const TvWaypoint *waypoint = &state->mission->waypoints[state->waypoint];
        if (waypoint->type == 5 && waypoint->boss_id >= 0
            && (size_t)waypoint->boss_id < state->objects->object_count) {
            const TvObject *boss = &state->objects->objects[waypoint->boss_id];
            BarView boss_view = {0, 0, width / (float)HUD_WIDTH, width / (float)HUD_WIDTH};
            if (boss->initial_strength > 0
                && !boss_bar(hud, renderer, &boss_view, height,
                             fmin(1.0, boss->strength / (double)boss->initial_strength)))
                return 0;
        }
    }
    return 1;
}

int tv_hud_draw(const TvHud *hud, SDL_Renderer *renderer, const TvHudState *state)
{
    int width, height, x, length, throttle;
    int step = 0;
#define HUD_STEP(s) do { step = (s); } while (0)
    size_t i;
    double target_x = 0, target_y = 0, target_z = 0;
    int has_target;
    char buf[32];
    BarView view, radar;
    if (!hud) return 1;
    if (!SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) goto error;
    if (hud->wide && hud->wide_hud)
        return wide_draw(hud, renderer, state, width, height);
    {
        /* Both styles keep the 4:3 proportions (the vertical scale 1.2x the
           horizontal one, so the radar dial is a circle): classic centres
           the whole status bar in the 4:3 region, wide splits it — the
           gauges hug the left edge, the radar hugs the right edge, and the
           widescreen space between them carries the objective panel. */
        float ui_width = (float)fmin(width, height * 4.0 / 3.0);
        view.kx = ui_width / HUD_WIDTH;
        view.ky = ui_width * 0.75f / 200.0f;
        view.y = 0;
        view.x = hud->wide ? 0 : (width - ui_width) / 2;
        radar = view;
        radar.x = hud->wide ? width - ui_width : view.x;
    }
    has_target = state->waypoint < state->mission->waypoint_count
                  && tv_route_target_position(&state->mission->waypoints[state->waypoint],
                                              state->objects, state->fighters, state->tanks,
                                              &target_x, &target_y, &target_z);
    if (state->tunnel_active) {
        target_x = state->tunnel_exit_x;
        target_y = state->tunnel_exit_y;
        target_z = state->tunnel_exit_z;
    }
    /* The radar content is drawn first: the status bar goes over it, so only
       the dial interior shows through the transparent hole in the bitmap. */
    HUD_STEP(1);
    if (hud->wide && hud->ring) {
        /* The radar's backdrop: a disc inscribed in the atlas ring, so the
           fill stays inside the ring at the 4:3 proportions. */
        SDL_Vertex disc[33];
        int indices[96], i;
        SDL_Color fill = {hud->palette[44 * 3], hud->palette[44 * 3 + 1],
                          hud->palette[44 * 3 + 2], 255};
        float cx = radar.x + 282.5f * radar.kx, cy = radar.y + 30.5f * radar.ky;
        float radius = 25.9f * radar.kx;
        disc[0] = (SDL_Vertex){{cx, cy},
            {fill.r / 255.0f, fill.g / 255.0f, fill.b / 255.0f, 1}, {0, 0}};
        for (i = 0; i < 32; ++i) {
            double a = i * 3.141592653589793 * 2 / 32;
            disc[i + 1] = (SDL_Vertex){{cx + radius * cos(a), cy + radius * sin(a)},
                {fill.r / 255.0f, fill.g / 255.0f, fill.b / 255.0f, 1}, {0, 0}};
            indices[i * 3] = 0;
            indices[i * 3 + 1] = 1 + i;
            indices[i * 3 + 2] = 1 + (i + 1) % 32;
        }
        if (!SDL_RenderGeometry(renderer, NULL, disc, 33, indices, 96)) goto error;
    } else {
        SDL_FRect dial = {bar_x(&radar, 254), bar_y(&radar, 7), 57 * radar.kx, 47 * radar.ky};
        if (!color(hud, renderer, 44) || !SDL_RenderFillRect(renderer, &dial)) goto error;
    }
    if (has_target) {
        double dx = target_x - state->player->x;
        double dz = target_z - state->player->z;
        double bearing;
        if (!state->tunnel_active) { dx = wrap_delta(dx); dz = wrap_delta(dz); }
        bearing = atan2(dx, dz) - state->player->yaw;
        HUD_STEP(2);
        if (!nav_marker(hud, renderer, &radar, bearing)) goto error;
    }
    HUD_STEP(3);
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
        /* The original blips have a black outline: a plus for objects at or
           above the player's height, a dash for those below. */
        int above = dy >= state->player->y;
        if (!color(hud, renderer, 0)) goto error;
        for (j = -2; j <= 2; ++j) if (!pixel(renderer, &radar, bx + j, by)) goto error;
        if (above)
            for (j = -2; j <= 2; ++j) if (!pixel(renderer, &radar, bx, by + j)) goto error;
        if (!color(hud, renderer, def->logic == 7 ? 148 : 63)) goto error;
        for (j = -1; j <= 1; ++j) if (!pixel(renderer, &radar, bx + j, by)) goto error;
        if (above)
            for (j = -1; j <= 1; ++j) if (!pixel(renderer, &radar, bx, by + j)) goto error;
    }
    /* The status bar over the radar content: the gauge part hugs the left
       edge and the radar part hugs the right edge; in the stretch
       presentation the two parts tile back into the full bar. */
    {
        float factor = hud->bar_width / (float)HUD_WIDTH;
        SDL_FRect src = {0, 0, HUD_SPLIT * factor, (float)hud->bar_height};
        SDL_FRect dst = {view.x, 0, HUD_SPLIT * view.kx, HUD_HEIGHT * view.ky};
        HUD_STEP(4);
        if (!SDL_RenderTexture(renderer, hud->bar, &src, &dst)) goto error;
        if (hud->wide && hud->ring) {
            /* The clean atlas ring: purely the ring with the radar. */
            SDL_FRect ring_dst = {bar_x(&radar, 250), bar_y(&radar, 3),
                                  65 * radar.kx, 55 * radar.ky};
            if (!SDL_RenderTexture(renderer, hud->ring, NULL, &ring_dst)) goto error;
        } else {
            src.x = HUD_SPLIT * factor;
            src.w = hud->bar_width - src.x;
            dst = (SDL_FRect){bar_x(&radar, HUD_SPLIT), 0,
                              (HUD_WIDTH - HUD_SPLIT) * radar.kx, HUD_HEIGHT * radar.ky};
            if (!SDL_RenderTexture(renderer, hud->bar, &src, &dst)) goto error;
        }
    }
    /* The wide presentation's objective panel: a plate in the status bar's
       style centred between the gauges and the radar, with the weapon and
       the objective readouts. */
    if (hud->wide) {
        static const char *const guns[] = {"PAC", "ION", "RTL", "MAM", "SAD", "SWT", "DAM"};
        static const char *const objectives[] = {
            "DESTROY TARGET", "ENTER TUNNEL", "REACH CHECKPOINT", "REACH DESTINATION",
            "EXIT TUNNEL", "DESTROY BOSS", "START"};
        float left_end = view.x + HUD_SPLIT * view.kx;
        float right_start = bar_x(&radar, HUD_SPLIT);
        float panel_x = left_end + 10 * view.kx;
        float panel_w = right_start - panel_x - 10 * view.kx;
        float panel_h = 30 * view.ky;
        float panel_y = (HUD_HEIGHT * view.ky - panel_h) / 2;
        float text_scale = (panel_w / view.kx - 8) / (26 * 6.0f);
        char line[48];
        HUD_STEP(4);
        if (text_scale > 1) text_scale = 1;
        if (text_scale > 0) {
            SDL_FRect border = {panel_x, panel_y, panel_w, panel_h};
            SDL_FRect inner = {panel_x + view.kx, panel_y + view.ky,
                               panel_w - 2 * view.kx, panel_h - 2 * view.ky};
            const char *weapon = state->weapon
                && state->weapon->selected >= 0
                && (size_t)state->weapon->selected < sizeof(guns) / sizeof(*guns)
                ? guns[state->weapon->selected] : "NONE";
            const char *objective = "NONE", *next = "NONE";
            if (state->waypoint < state->mission->waypoint_count) {
                const TvWaypoint *waypoint = &state->mission->waypoints[state->waypoint];
                if (waypoint->type >= 0 && waypoint->type <= 6)
                    objective = objectives[waypoint->type];
                if (state->waypoint + 1 < state->mission->waypoint_count) {
                    const TvWaypoint *next_waypoint =
                        &state->mission->waypoints[state->waypoint + 1];
                    if (next_waypoint->type >= 0 && next_waypoint->type <= 6)
                        next = objectives[next_waypoint->type];
                }
            }
            if (!color(hud, renderer, 8) || !SDL_RenderFillRect(renderer, &border)
                || !color(hud, renderer, 0) || !SDL_RenderFillRect(renderer, &inner)
                || !color(hud, renderer, 63)) goto error;
            {
                float text_kx = text_scale * view.kx, text_ky = text_scale * view.ky;
                float center = panel_w / text_kx / 2;
                snprintf(line, sizeof(line), "WEAPON : %s", weapon);
                if (!bar_text_at(renderer, panel_x, panel_y + 4 * view.ky,
                                 text_kx, text_ky, center, 0, line)) goto error;
                snprintf(line, sizeof(line), "OBJECTIVE : %s", objective);
                if (!bar_text_at(renderer, panel_x, panel_y + 13 * view.ky,
                                 text_kx, text_ky, center, 0, line)) goto error;
                snprintf(line, sizeof(line), "NEXT : %s", next);
                if (!bar_text_at(renderer, panel_x, panel_y + 22 * view.ky,
                                 text_kx, text_ky, center, 0, line)) goto error;
            }
        }
    }
    length = state->health->shields * (HUD_SPLIT - 175) / 65536;
    for (x = 0; x < length;) {
        unsigned index = 180 + (unsigned)(x * 11 / (HUD_SPLIT - 175));
        int end = x + 1;
        while (end < length && 180 + (unsigned)(end * 11 / (HUD_SPLIT - 175)) == index) ++end;
        {
            SDL_FRect segment = {bar_x(&view, 175 + x), bar_y(&view, 3),
                                 (end - x) * view.kx, 3 * view.ky};
            HUD_STEP(2);
            if (!color(hud, renderer, index) || !SDL_RenderFillRect(renderer, &segment)) goto error;
        }
        x = end;
    }
    throttle = (int)((HUD_SPLIT - 175) * (state->speed - TV_FLIGHT_MIN_SPEED)
                     / (TV_FLIGHT_MAX_SPEED - TV_FLIGHT_MIN_SPEED));
    if (throttle < 0) throttle = 0;
    if (throttle > HUD_SPLIT - 175) throttle = HUD_SPLIT - 175;
    for (x = 0; x < throttle;) {
        unsigned index = 104 + (unsigned)(x * 23 / (HUD_SPLIT - 175));
        int end = x + 1;
        SDL_FRect segment;
        while (end < throttle && 104 + (unsigned)(end * 23 / (HUD_SPLIT - 175)) == index) ++end;
        segment = (SDL_FRect){bar_x(&view, 175 + x), bar_y(&view, 12),
                              (end - x) * view.kx, 3 * view.ky};
        HUD_STEP(3);
        if (!color(hud, renderer, index) || !SDL_RenderFillRect(renderer, &segment)) goto error;
        x = end;
    }
    HUD_STEP(4);
    if (!color(hud, renderer, 63)) goto error;
    snprintf(buf, sizeof(buf), "%d,%d", (int)floor(state->player->x), (int)floor(state->player->z));
    if (!bar_text(renderer, &view, 66, 6, buf)) goto error;
    if (has_target) {
        const TvWaypoint *waypoint = &state->mission->waypoints[state->waypoint];
        double dx = target_x - state->player->x;
        double dz = target_z - state->player->z;
        double dy = (waypoint->type == 1 || state->tunnel_active) ? target_y - state->player->y : 0;
        static const char *names[] = {"TGT", "TUN", "CHK", "DUN", "XIT", "BOS", "STR"};
        if (!state->tunnel_active) { dx = wrap_delta(dx); dz = wrap_delta(dz); }
        snprintf(buf, sizeof(buf), "%.0f", 16 * hypot(hypot(dx, dz), dy));
        if (!bar_text(renderer, &view, 56, 17, buf)
            || !bar_text(renderer, &view, 52, 28,
                         waypoint->type >= 0 && waypoint->type <= 6 ? names[waypoint->type] : "---"))
            goto error;
    } else {
        if (!bar_text(renderer, &view, 56, 17, "---")
            || !bar_text(renderer, &view, 52, 28, "---")) goto error;
    }
    if (!color(hud, renderer, 63)) goto error;
    if (state->afterburner && state->afterburner->active) {
        if (state->afterburner->unlimited) snprintf(buf, sizeof(buf), "INF");
        else snprintf(buf, sizeof(buf), "%d", state->afterburner->fuel);
        if (!bar_text(renderer, &view, 153, 6, "FLY")
            || !bar_text(renderer, &view, 131, 17, buf)) goto error;
    } else if (state->weapon) {
        static const char *guns[] = {"PAC", "ION", "RTL", "MAM", "SAD", "SWT", "DAM"};
        int ammo = tv_weapon_ammo(state->weapon, state->weapon->selected);
        snprintf(buf, sizeof(buf), ammo >= 0 ? "%d" : "INF", ammo);
        if (!bar_text(renderer, &view, 153, 6, guns[state->weapon->selected])
            || !bar_text(renderer, &view, 131, 17, buf)) goto error;
    }
    HUD_STEP(5);
    if (!state->tunnel_active && state->waypoint < state->mission->waypoint_count) {
        const TvWaypoint *waypoint = &state->mission->waypoints[state->waypoint];
        if (waypoint->type == 5 && waypoint->boss_id >= 0
            && (size_t)waypoint->boss_id < state->objects->object_count) {
            const TvObject *boss = &state->objects->objects[waypoint->boss_id];
            if (boss->initial_strength > 0)
                if (!boss_bar(hud, renderer, &view, height,
                              fmin(1.0, boss->strength / (double)boss->initial_strength)))
                    goto error;
        }
    }
    return 1;
error:
    fprintf(stderr, "Cannot draw HUD at step %d: %s\n", step, SDL_GetError());
    return 0;
#undef HUD_STEP
}

/* The standalone text renderer used for the ship preview and diagnostics. */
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
        if (count && (!SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a)
                      || !SDL_RenderFillRects(renderer, pixels, count))) return 0;
    }
    return 1;
}

int tv_hud_draw_text(SDL_Renderer *renderer, float x, float y, float scale,
                     const char *label, SDL_Color color)
{
    return text(renderer, x, y, scale, label, color);
}

int tv_hud_draw_fps(SDL_Renderer *renderer, unsigned fps)
{
    int width, height;
    char label[32];
    SDL_FRect background;
    if (!SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) goto error;
    snprintf(label, sizeof(label), "FPS %u", fps);
    background = (SDL_FRect){width / 2.0f - 90, height - 40, 180, 32};
    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255)
        || !SDL_RenderFillRect(renderer, &background)
        || !text(renderer, width / 2.0f - 78, height - 34, 3, label,
                 (SDL_Color){172, 216, 164, 255})) goto error;
    return 1;
error:
    fprintf(stderr, "Cannot draw FPS counter: %s\n", SDL_GetError());
    return 0;
}

void tv_hud_free(TvHud *hud)
{
    if (!hud) return;
    if (hud->bar) SDL_DestroyTexture(hud->bar);
    if (hud->ring) SDL_DestroyTexture(hud->ring);
    if (hud->nav_texture) SDL_DestroyTexture(hud->nav_texture);
    tv_model_free(&hud->nav_model);
    free(hud);
}
