#include "flight.h"
#include "texture.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double x, y, z, u, v; } CameraVertex;

TvFlightProjection tv_flight_projection(const TvFlightCamera *camera)
{
    double height = camera->height > 0 ? camera->height : 768;
    double scale = camera->focal_scale > 0 ? camera->focal_scale : 1;
    return (TvFlightProjection){camera->width > 0 ? camera->width : 1024, height,
                                height * 330.0 / 768.0 * scale};
}

int tv_flight_draw_stars(SDL_Renderer *renderer, const TvFlightCamera *camera)
{
    SDL_FPoint points[4][1000];
    int counts[4] = {0};
    uint32_t random = 0x564f5801;
    TvFlightProjection view = tv_flight_projection(camera);
    double cy = cos(camera->yaw), sy = sin(camera->yaw);
    double cp = cos(camera->pitch), sp = sin(camera->pitch);
    double cr = cos(camera->roll), sr = sin(camera->roll);
    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255)
        || !SDL_RenderFillRect(renderer, NULL)) goto fail;
    for (int i = 0; i < 1000; ++i) {
        random = random * 1664525u + 1013904223u;
        double y = 2 * (random / 4294967296.0) - 1;
        random = random * 1664525u + 1013904223u;
        double angle = random / 4294967296.0 * 6.283185307179586;
        double radius = sqrt(fmax(0, 1 - y * y));
        double x = radius * sin(angle), z = radius * cos(angle);
        double right = x * cy - z * sy, forward = x * sy + z * cy;
        double up = y * cp - forward * sp, depth = y * sp + forward * cp;
        if (depth <= 0) continue;
        double px = view.width / 2 + (right * cr + up * sr) * view.focal / depth;
        double py = view.height / 2 - (up * cr - right * sr) * view.focal / depth;
        if (px < 0 || px >= view.width || py < 0 || py >= view.height) continue;
        unsigned brightness = (random >> 16) & 3;
        points[brightness][counts[brightness]++] = (SDL_FPoint){(float)px, (float)py};
    }
    for (int i = 0; i < 4; ++i) {
        Uint8 brightness = (Uint8)(144 + i * 37);
        if (!SDL_SetRenderDrawColor(renderer, brightness, brightness, brightness, 255)
            || (counts[i] && !SDL_RenderPoints(renderer, points[i], counts[i]))) goto fail;
    }
    return 1;
fail:
    fprintf(stderr, "Cannot draw star sky: %s\n", SDL_GetError());
    return 0;
}

static int flight_draw_distance = TV_FLIGHT_TERRAIN_RADIUS;

void tv_flight_set_draw_distance(int radius)
{
    if (radius < 6) radius = 6;
    if (radius > 48) radius = 48;
    flight_draw_distance = radius;
}

int tv_flight_draw_distance(void)
{
    return flight_draw_distance;
}

TvGpuFog tv_flight_atmosphere(const TvFlightCamera *camera, const TvTerrain *terrain)
{
    double cy = cos(camera->yaw), sy = sin(camera->yaw);
    double cp = cos(camera->pitch), sp = sin(camera->pitch);
    double cr = cos(camera->roll), sr = sin(camera->roll);
    float dist_scale = (float)flight_draw_distance / (float)TV_FLIGHT_TERRAIN_RADIUS;
    float fog_density = dist_scale == 1.0f ? .32f : (.32f / powf(dist_scale, 0.78f));
    float fog_distance = 8.f * dist_scale;
    TvGpuFog fog = {
        .camera_density = {(float)(camera->x - floor(camera->x / 256) * 256),
                           (float)camera->y,
                           (float)(camera->z - floor(camera->z / 256) * 256), fog_density},
        .right_height = {(float)(cy * cr - sy * sp * sr), (float)(cp * sr),
                         (float)(-sy * cr - cy * sp * sr), (float)terrain->atmosphere.height},
        .up_falloff = {(float)(-sy * sp * cr - cy * sr), (float)(cp * cr),
                       (float)(-cy * sp * cr + sy * sr), .65f},
        .forward_haze = {(float)(sy * cp), (float)sp, (float)(cy * cp), .12f},
        .color_distance = {(float)terrain->atmosphere.color[0], (float)terrain->atmosphere.color[1],
                           (float)terrain->atmosphere.color[2], fog_distance},
        .sky_variation = {(float)terrain->light.sky[0], (float)terrain->light.sky[1],
                          (float)terrain->light.sky[2], .22f},
        .sun = {-.48f, .8f, .36f,
                terrain->light.enabled ? (float)terrain->light.sunlight * .35f : 0}
    };
    return fog;
}

SDL_Color tv_flight_light_color(const TvOutdoorLight *light, const TvFlightVertex points[3],
                                SDL_Color color, double fog)
{
    if (!light || !light->enabled) return color;
    double ax = points[1].x - points[0].x, ay = points[1].y - points[0].y, az = points[1].z - points[0].z;
    double bx = points[2].x - points[0].x, by = points[2].y - points[0].y, bz = points[2].z - points[0].z;
    double nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
    double length = hypot(hypot(nx, ny), nz);
    if (length < 1e-14) return color;
    double sky = .5 + .5 * ny / length;
    /* Fixed world-space direction towards the sun; (-.48, .8, .36) is unit length. */
    double sun = fmax(0, (-.48 * nx + .8 * ny + .36 * nz) / length);
    double fade = fmax(0, fmin(1, fog));
    Uint8 *components[] = {&color.r, &color.g, &color.b};
    for (int c = 0; c < 3; ++c) {
        double gain = light->ground[c] * (1 - sky) + light->sky[c] * sky;
        gain = gain * (1 - light->sunlight) + light->sunlight * sun;
        gain = gain * (1 - fade) + fade;
        *components[c] = (Uint8)lround(*components[c] * fmax(0, fmin(1, gain)));
    }
    return color;
}

static int flight_polygon_impl(SDL_Renderer *renderer, SDL_Texture *texture,
                               SDL_GPUTexture *array_texture, int array_layer,
                               const TvFlightCamera *camera, const TvFlightVertex *points,
                               size_t count, SDL_Color color, int perspective, double near_plane,
                               TvFlightBatch *shared_batch, int particle);

static int flight_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                          const TvFlightCamera *camera, const TvFlightVertex *points,
                          size_t count, SDL_Color color, int perspective, double near_plane,
                          TvFlightBatch *batch, int particle)
{
    return flight_polygon_impl(renderer, texture, NULL, 0, camera, points, count,
                               color, perspective, near_plane, batch, particle);
}

static int compare_items(const void *a, const void *b)
{
    const TvFlightDrawItem *left = a, *right = b;
    if (left->distance_squared > right->distance_squared) return -1;
    if (left->distance_squared < right->distance_squared) return 1;
    return left->is_object - right->is_object;
}

void tv_flight_sort_items(TvFlightDrawItem *items, size_t count)
{
    if (count > 1) qsort(items, count, sizeof(*items), compare_items);
}

int tv_flight_tile_in_window(const TvFlightCamera *camera, int x, int z)
{
    int radius = flight_draw_distance;
    return abs(x - (int)floor(camera->x)) <= radius
        && abs(z - (int)floor(camera->z)) <= radius;
}

double tv_flight_adjust_speed(double speed, double input, double dt)
{
    speed += input * TV_FLIGHT_SPEED_CHANGE_RATE * dt;
    if (speed < TV_FLIGHT_MIN_SPEED) return TV_FLIGHT_MIN_SPEED;
    if (speed > TV_FLIGHT_MAX_SPEED) return TV_FLIGHT_MAX_SPEED;
    return speed;
}

double tv_afterburner_step(TvAfterburner *burner, double throttle, int held, int alive, double dt)
{
    if (!held || !alive || (!burner->unlimited && burner->fuel <= 0)) {
        burner->active = 0;
        burner->burn_clock = 0;
        return throttle;
    }
    if (!burner->active) {
        burner->active = 1;
        burner->burn_clock = 0;
    }
    if (burner->unlimited) return TV_FLIGHT_AFTERBURNER_SPEED;
    burner->burn_clock -= fmax(0, dt);
    while (burner->burn_clock <= 0 && burner->fuel > 0) {
        --burner->fuel;
        burner->burn_clock += 1.0 / 6.0;
    }
    return TV_FLIGHT_AFTERBURNER_SPEED;
}

/* Keep the wrapped renderer and collision coordinates intact. Count net
   travel across seams, allowing one full map width either side of START. */
int tv_flight_limit_custom_area(TvFlightOffset *offset, const TvFlightCamera *previous,
                                TvFlightCamera *camera)
{
    double x = offset->x + remainder(camera->x - previous->x, TV_MAP_SIZE);
    double z = offset->z + remainder(camera->z - previous->z, TV_MAP_SIZE);
    int hit_x = fabs(x) > TV_MAP_SIZE, hit_z = fabs(z) > TV_MAP_SIZE;
    if (hit_x) {
        camera->x = previous->x;
        camera->yaw = -camera->yaw;
    } else offset->x = x;
    if (hit_z) {
        camera->z = previous->z;
        camera->yaw = 3.141592653589793 - camera->yaw;
    } else offset->z = z;
    return hit_x || hit_z;
}

TvFlightCamera tv_flight_spawn(const TvMission *mission, const TvTerrain *terrain)
{
    TvFlightCamera camera = {0};
    if (mission->waypoint_count && mission->waypoints[0].type == 6) {
        const TvWaypoint *start = &mission->waypoints[0];
        const double angle = 6.283185307179586 / 65536.0;
        camera.x = tv_world_to_map(start->x);
        camera.z = tv_world_to_map(start->z);
        camera.yaw = start->yaw * angle;
        camera.pitch = start->pitch * angle;
        camera.roll = start->roll * angle;
    }
    camera.y = tv_terrain_height(terrain, camera.x, camera.z) + 0.5;
    return camera;
}

static double near_clip(const TvFlightCamera *camera)
{
    return camera->near_clip > 0 ? camera->near_clip : .15;
}

double tv_flight_depth(const TvFlightCamera *camera, const TvFlightVertex *point)
{
    double dx = point->x - camera->x, dy = point->y - camera->y;
    double dz = point->z - camera->z;
    return dy * sin(camera->pitch)
         + (dx * sin(camera->yaw) + dz * cos(camera->yaw)) * cos(camera->pitch);
}

SDL_Texture *tv_flight_atlas_split(const TvTerrainAtlas *atlas, int column, int fog_row,
                                   int *local_column, int *local_row,
                                   float *width, float *height)
{
    int split_x, split_y, columns, rows, split_columns, split_rows;
    SDL_Texture *texture;
    if (!atlas || !atlas->splits) return NULL;
    if (column < 0 || column >= atlas->columns || fog_row < 0 || fog_row >= atlas->fog_rows)
        return NULL;
    split_x = column / atlas->cells_per_split_x;
    split_y = fog_row / atlas->cells_per_split_y;
    if (split_x >= atlas->split_count_x || split_y >= atlas->split_count_y) return NULL;
    texture = atlas->splits[(size_t)split_y * atlas->split_count_x + split_x];
    if (!texture) return NULL;
    split_columns = atlas->columns - split_x * atlas->cells_per_split_x;
    split_rows = atlas->fog_rows - split_y * atlas->cells_per_split_y;
    if (split_columns > atlas->cells_per_split_x) split_columns = atlas->cells_per_split_x;
    if (split_rows > atlas->cells_per_split_y) split_rows = atlas->cells_per_split_y;
    columns = split_columns;
    rows = split_rows;
    if (local_column) *local_column = column % atlas->cells_per_split_x;
    if (local_row) *local_row = fog_row % atlas->cells_per_split_y;
    if (width) *width = (float)columns * atlas->cell;
    if (height) *height = (float)rows * atlas->cell;
    return texture;
}

int tv_flight_fog_level(double depth)
{
    if (depth <= 64.0 / 31.0) return 0;
    if (depth >= 64.0 / 17.0) return TV_FOG_LEVELS - 1;
    return (int)floor(32.0 - 64.0 / depth);
}

static size_t clip_depth(const TvFlightCamera *camera, const TvFlightVertex *in, size_t count,
                         TvFlightVertex *out, double boundary, int keep_above)
{
    size_t i, n = 0;
    for (i = 0; i < count; ++i) {
        TvFlightVertex a = in[i], b = in[(i + 1) % count];
        double da = tv_flight_depth(camera, &a), db = tv_flight_depth(camera, &b);
        int ia = keep_above ? da >= boundary : da <= boundary;
        int ib = keep_above ? db >= boundary : db <= boundary;
        if (ia) out[n++] = a;
        if (ia != ib) {
            double f = (boundary - da) / (db - da);
            out[n++] = (TvFlightVertex){a.x + f * (b.x - a.x), a.y + f * (b.y - a.y),
                a.z + f * (b.z - a.z), (float)(a.u + f * (b.u - a.u)),
                (float)(a.v + f * (b.v - a.v))};
        }
    }
    return n;
}

/* The atlas UV mapping of one polygon corner inside its cell: `local` is
   the [0,1] tile coordinate, `origin` the cell's texel offset inside its
   split, `extent` the split's texel size along the axis. The half-texel
   inset keeps linear, mipmap and anisotropic sampling inside the cell, so
   the filtered terrain never bleeds the neighbouring cell in as a stripe
   along the tiling edges. */
float tv_flight_atlas_uv(float local, float origin, float cell, float extent)
{
    return (origin + TV_TILE_UV_INSET + local * (cell - 2 * TV_TILE_UV_INSET)) / extent;
}

/* Selects the split of the polygon's cell (one texture index, one fog
   level — every corner of the polygon lands in the same split) and writes
   the cell's local position with the split's texel extent. Returns the
   split texture, or NULL when the cell lies outside the atlas. */
static SDL_Texture *atlas_polygon_split(const TvTerrainAtlas *atlas, unsigned texture_index,
                                        int level, int *local_column, int *local_row,
                                        float *width, float *height)
{
    int fog_levels = atlas->fog_levels > 0 ? atlas->fog_levels : TV_FOG_LEVELS;
    int clamped_level = fog_levels == 1 ? 0 : level;
    int column = (int)(texture_index % (unsigned)atlas->columns);
    int fog_row = (int)((texture_index / (unsigned)atlas->columns) * (unsigned)fog_levels
                        + (unsigned)clamped_level);
    return tv_flight_atlas_split(atlas, column, fog_row, local_column, local_row, width, height);
}

static int fog_polygon(SDL_Renderer *renderer, SDL_Texture *const textures[TV_FOG_LEVELS],
                       TvFlightBatch *batch, unsigned texture_index,
                       const TvFlightCamera *camera, const TvFlightVertex points[3])
{
    double min_depth = tv_flight_depth(camera, &points[0]), max_depth = min_depth;
    int first, last, level, i;
    for (i = 1; i < 3; ++i) {
        double depth = tv_flight_depth(camera, &points[i]);
        if (depth < min_depth) min_depth = depth;
        if (depth > max_depth) max_depth = depth;
    }
    if (max_depth < near_clip(camera)) return 1;
    first = tv_flight_fog_level(min_depth);
    last = tv_flight_fog_level(max_depth);
    if (camera->gpu) first = last = 0;
    for (level = first; level <= last; ++level) {
        TvFlightVertex a[8], b[8];
        size_t n = 3;
        SDL_Texture *split_texture = NULL;
        int local_column = 0, local_row = 0;
        float width = 0, height = 0;
        for (i = 0; i < 3; ++i) a[i] = points[i];
        if (level > 0) {
            n = clip_depth(camera, a, n, b, 64.0 / (32 - level), 1);
            for (i = 0; (size_t)i < n; ++i) a[i] = b[i];
        }
        if (level < TV_FOG_LEVELS - 1 && n && !camera->gpu)
            n = clip_depth(camera, a, n, b, 64.0 / (31 - level), 0);
        else
            for (i = 0; (size_t)i < n; ++i) b[i] = a[i];
        if (batch && batch->atlas && batch->atlas->array_texture && camera->gpu) {
            /* Mipmapped BC7 2D_ARRAY path: UVs stay in plain [0, 1] and
               texture_index selects the array slice directly. */
            if (texture_index >= (unsigned)batch->atlas->array_layers) return 0;
            TvFlightVertex normal[3] = {points[0], points[2], points[1]};
            SDL_Color color = tv_flight_light_color(camera->light, normal,
                                                    (SDL_Color){255, 255, 255, 255},
                                                    level / (double)(TV_FOG_LEVELS - 1));
            if (n >= 3 && !flight_polygon_impl(renderer, NULL, batch->atlas->array_texture,
                                               (int)texture_index, camera, b, n, color,
                                               1, near_clip(camera), batch, 0)) return 0;
            continue;
        }
        if (batch) {
            if (batch->atlas) {
                /* The cell's split: every corner of this polygon maps into
                   the same split (one texture index, one fog row), so the
                   batch binds it once and flushes when the polygon moves
                   on to another. */
                split_texture = atlas_polygon_split(batch->atlas, texture_index, level,
                                                    &local_column, &local_row, &width, &height);
                if (split_texture) {
                    float cell = batch->atlas->cell;
                    for (i = 0; (size_t)i < n; ++i) {
                        b[i].u = tv_flight_atlas_uv(b[i].u, (float)local_column * cell, cell, width);
                        b[i].v = tv_flight_atlas_uv(b[i].v, (float)local_row * cell, cell, height);
                    }
                }
            } else {
                /* The plain single-texture batch (the tests' hand-built
                   atlases): the arithmetic mapping over the whole
                   texture. */
                unsigned columns = (unsigned)batch->texture_width
                    / (unsigned)(batch->texture_cell ? batch->texture_cell : TV_TILE_SIZE);
                float cell = batch->texture_cell ? batch->texture_cell : (float)TV_TILE_SIZE;
                if (columns > 0)
                    for (i = 0; (size_t)i < n; ++i) {
                        b[i].u = tv_flight_atlas_uv(b[i].u,
                            (float)(texture_index % columns) * cell, cell, batch->texture_width);
                        b[i].v = tv_flight_atlas_uv(b[i].v,
                            (float)((texture_index / columns) * TV_FOG_LEVELS + (unsigned)level) * cell,
                            cell, batch->texture_height);
                    }
            }
        }
        /* Terrain winding points downward; lighting needs the sky-facing normal. */
        TvFlightVertex normal[3] = {points[0], points[2], points[1]};
        SDL_Color color = tv_flight_light_color(camera->light, normal, (SDL_Color){255, 255, 255, 255},
                                                 level / (double)(TV_FOG_LEVELS - 1));
        SDL_Texture *texture = batch ? batch->texture : textures[level];
        if (batch && batch->atlas && split_texture) texture = split_texture;
        if (n >= 3 && !flight_polygon(renderer, texture,
                                       camera, b, n, color,
                                       1, near_clip(camera), batch, 0)) return 0;
    }
    return 1;
}

int tv_flight_fog_polygon(SDL_Renderer *renderer, SDL_Texture *const textures[TV_FOG_LEVELS],
                          const TvFlightCamera *camera, const TvFlightVertex points[3])
{
    return fog_polygon(renderer, textures, NULL, 0, camera, points);
}

int tv_flight_fog_atlas_polygon(TvFlightBatch *batch, unsigned texture_index,
                                const TvFlightCamera *camera, const TvFlightVertex points[3])
{
    return fog_polygon(batch->renderer, NULL, batch, texture_index, camera, points);
}

TvFlightCamera tv_flight_chase_camera(const TvFlightCamera *player)
{
    TvFlightCamera camera = *player;
    camera.x -= 0.24 * sin(player->yaw) * cos(player->pitch);
    camera.z -= 0.24 * cos(player->yaw) * cos(player->pitch);
    camera.y -= 0.24 * sin(player->pitch);
    camera.x -= 0.06 * (cos(player->yaw) * sin(player->roll)
                     + sin(player->yaw) * sin(player->pitch) * cos(player->roll));
    camera.z += 0.06 * (sin(player->yaw) * sin(player->roll)
                     - cos(player->yaw) * sin(player->pitch) * cos(player->roll));
    camera.y += 0.06 * cos(player->pitch) * cos(player->roll);
    return camera;
}

TvFlightCamera tv_flight_chase_step(TvChaseCamera *state, const TvFlightCamera *player, double dt)
{
    double cy = cos(player->yaw * .5), sy = sin(player->yaw * .5);
    double cp = cos(player->pitch * .5), sp = sin(player->pitch * .5);
    double cr = cos(player->roll * .5), sr = sin(player->roll * .5);
    /* Camera-to-world rotation: yaw(Y), negative pitch(X), roll(Z). */
    double target[4] = {-cy * sp * cr + sy * cp * sr,
                        sy * cp * cr + cy * sp * sr,
                        cy * cp * sr + sy * sp * cr,
                        cy * cp * cr - sy * sp * sr};
    double *q = state->rotation;
    if (!state->initialized) {
        memcpy(q, target, sizeof(target));
        state->initialized = 1;
    } else {
        double dot = 0, length = 0;
        double blend = -expm1(-8 * fmax(0, dt));
        for (int i = 0; i < 4; ++i) dot += q[i] * target[i];
        if (dot < 0) {
            for (int i = 0; i < 4; ++i) target[i] = -target[i];
            dot = -dot;
        }
        double a = 1 - blend, b = blend;
        if (dot < .9995) {
            double angle = acos(fmin(1, dot));
            a = sin((1 - blend) * angle) / sin(angle);
            b = sin(blend * angle) / sin(angle);
        }
        for (int i = 0; i < 4; ++i) {
            q[i] = a * q[i] + b * target[i];
            length += q[i] * q[i];
        }
        length = sqrt(length);
        for (int i = 0; i < 4; ++i) q[i] /= length;
    }
    double x = q[0], y = q[1], z = q[2], w = q[3];
    TvFlightCamera orientation = *player;
    double pitch = fmax(-1, fmin(1, 2 * (y * z - w * x)));
    orientation.pitch = asin(pitch);
    if (fabs(pitch) < 1 - 1e-12) {
        orientation.yaw = atan2(2 * (x * z + w * y), 1 - 2 * (x * x + y * y));
        orientation.roll = atan2(2 * (x * y + w * z), 1 - 2 * (x * x + z * z));
    } else {
        orientation.yaw = atan2(2 * (w * y - x * z), 1 - 2 * (y * y + z * z));
        orientation.roll = 0;
    }
    return tv_flight_chase_camera(&orientation);
}

static void advance_unbounded(TvFlightCamera *camera, double dt, double turn, double pitch, double speed)
{
    camera->yaw += turn * dt;
    camera->pitch = remainder(camera->pitch + pitch * dt, 6.283185307179586);
    camera->x += sin(camera->yaw) * cos(camera->pitch) * speed * dt;
    camera->z += cos(camera->yaw) * cos(camera->pitch) * speed * dt;
    camera->y += sin(camera->pitch) * speed * dt;
}

static double approach_input(double value, double input, double dt);

void tv_flight_advance(TvFlightCamera *camera, const TvTerrain *terrain,
                       double dt, double turn, double pitch, double speed)
{
    double ground;
    advance_unbounded(camera, dt, turn, pitch, speed);
    camera->x -= floor(camera->x / 256.0) * 256.0;
    camera->z -= floor(camera->z / 256.0) * 256.0;
    ground = tv_terrain_height(terrain, camera->x, camera->z);
    if (camera->y < ground + TV_FLIGHT_SURFACE_CLEARANCE) camera->y = ground + TV_FLIGHT_SURFACE_CLEARANCE;
}

void tv_flight_controlled_advance_tunnel(TvFlightCamera *camera, TvFlightControls *controls,
                                         double dt, double turn, double pitch, double speed)
{
    double target_roll, blend;
    if (dt <= 0) return;
    turn = fmax(-1.0, fmin(1.0, turn));
    pitch = fmax(-1.0, fmin(1.0, pitch));
    controls->turn_input = approach_input(controls->turn_input, turn, dt);
    controls->pitch_input = approach_input(controls->pitch_input, pitch, dt);
    target_roll = -controls->turn_input * 0.75;
    blend = 1.0 - exp(-2.0 * dt);
    camera->roll += remainder(target_roll - camera->roll, 6.283185307179586) * blend;
    camera->yaw = fmax(-0.96, fmin(0.96, camera->yaw + controls->turn_input * 1.8 * dt));
    camera->pitch = fmax(-0.96, fmin(0.96, camera->pitch + controls->pitch_input * 1.8 * dt));
    advance_unbounded(camera, dt, 0, 0, speed);
}

static double approach_input(double value, double input, double dt)
{
    double rate = input == 0 || value * input < 0 ? 4.0 : 2.0;
    double change = rate * dt;
    if (value < input) return fmin(input, value + change);
    return fmax(input, value - change);
}

void tv_flight_controlled_advance(TvFlightCamera *camera, TvFlightControls *controls,
                                  const TvTerrain *terrain, double dt,
                                  double turn, double pitch, double speed)
{
    tv_flight_controlled_advance_surface(camera, controls, terrain, TV_FLIGHT_SURFACE_CLEARANCE, dt, turn, pitch, speed);
}

void tv_flight_controlled_advance_world(TvFlightCamera *camera, TvFlightControls *controls,
                                        double dt, double turn, double pitch, double speed)
{
    double target_roll, blend;
    if (dt <= 0) return;
    turn = fmax(-1.0, fmin(1.0, turn));
    pitch = fmax(-1.0, fmin(1.0, pitch));
    controls->turn_input = approach_input(controls->turn_input, turn, dt);
    controls->pitch_input = approach_input(controls->pitch_input, pitch, dt);
    target_roll = -controls->turn_input * 0.75;
    blend = 1.0 - exp(-2.0 * dt);
    camera->roll += remainder(target_roll - camera->roll, 6.283185307179586) * blend;
    advance_unbounded(camera, dt, controls->turn_input * 1.8,
                      controls->pitch_input * 1.8, speed);
    camera->x -= floor(camera->x / 256.0) * 256.0;
    camera->z -= floor(camera->z / 256.0) * 256.0;
}

void tv_flight_controlled_advance_surface(TvFlightCamera *camera, TvFlightControls *controls,
                                          const TvTerrain *terrain, double clearance, double dt,
                                          double turn, double pitch, double speed)
{
    double ground;
    if (dt <= 0) return;
    tv_flight_controlled_advance_world(camera, controls, dt, turn, pitch, speed);
    ground = tv_terrain_height(terrain, camera->x, camera->z);
    if (camera->y < ground + clearance) camera->y = ground + clearance;
}

void tv_flight_atlas_from_texture(TvTerrainAtlas *atlas, SDL_Texture *texture,
                                  int columns, int fog_rows, float cell)
{
    SDL_Texture **splits;
    memset(atlas, 0, sizeof(*atlas));
    if (!texture || columns <= 0 || fog_rows <= 0 || cell <= 0) return;
    splits = (SDL_Texture **)malloc(sizeof(*splits));
    if (!splits) { fprintf(stderr, "Cannot allocate the atlas split list\n"); return; }
    splits[0] = texture;
    atlas->splits = splits;
    atlas->split_count_x = atlas->split_count_y = 1;
    atlas->cells_per_split_x = columns;
    atlas->cells_per_split_y = fog_rows;
    atlas->columns = columns;
    atlas->fog_rows = fog_rows;
    atlas->fog_levels = fog_rows >= TV_FOG_LEVELS ? TV_FOG_LEVELS : 1;
    atlas->cell = cell;
}

int tv_flight_batch_init(TvFlightBatch *batch, SDL_Renderer *renderer, SDL_Texture *texture)
{
    batch->renderer = renderer;
    batch->texture = texture;
    batch->color = (SDL_Color){255, 255, 255, 255};
    batch->count = 0;
    batch->texture_cell = 0; /* the plain tile size unless the caller sets it */
    batch->atlas = NULL;    /* a plain model batch; terrain batches use init_terrain */
    if (!SDL_GetTextureSize(texture, &batch->texture_width, &batch->texture_height)) {
        fprintf(stderr, "Cannot query terrain atlas: %s\n", SDL_GetError());
        return 0;
    }
    batch->texture_scale = tv_texture_resolve(texture) != texture ? 4 : 1;
    return 1;
}

int tv_flight_batch_init_terrain(TvFlightBatch *batch, SDL_Renderer *renderer,
                                  const TvTerrainAtlas *atlas)
{
    /* A terrain batch over the split atlas: the split texture is selected
        per polygon, so no single texture is queried up front. The caller
        owns the projection (fog_polygon sets it from its camera). */
    batch->renderer = renderer;
    batch->texture = NULL;
    batch->color = (SDL_Color){255, 255, 255, 255};
    batch->count = 0;
    batch->texture_cell = 0;
    batch->texture_width = batch->texture_height = 0;
    batch->texture_scale = 1;
    batch->projection = (TvFlightProjection){0};
    batch->atlas = atlas;
    return atlas && (atlas->array_texture || atlas->splits) ? 1 : 0;
}

int tv_flight_batch_flush(TvFlightBatch *batch)
{
    if (!batch->count) return 1;
    if (!SDL_RenderGeometry(batch->renderer, tv_texture_resolve(batch->texture),
                           batch->vertices, batch->count, NULL, 0)) {
        fprintf(stderr, "Flight geometry batch failed: %s\n", SDL_GetError());
        return 0;
    }
    batch->count = 0;
    return 1;
}

static int terrain_triangle(TvFlightBatch *batch, CameraVertex a, CameraVertex b,
                            CameraVertex c, int depth)
{
    CameraVertex vertices[3] = {a, b, c};
    TvFlightProjection view = batch->projection;
    double best = 0;
    int left = 1, right = 1, top = 1, bottom = 1;
    int i, edge = 0;
    for (i = 0; i < 3; ++i) {
        CameraVertex p = vertices[i], q = vertices[(i + 1) % 3];
        double sx = view.width / 2 + view.focal * p.x / p.z;
        double sy = view.height / 2 - view.focal * p.y / p.z;
        double error = (batch->texture_scale ? batch->texture_scale : 1)
                     * 0.5 * fabs(p.z - q.z) / (p.z + q.z)
                     * fmax(batch->texture_width * fabs(p.u - q.u),
                            batch->texture_height * fabs(p.v - q.v));
        double screen_error = 0.5 * fabs(p.z - q.z) / (p.z + q.z) * view.focal
            * hypot(p.x / p.z - q.x / q.z, p.y / p.z - q.y / q.z);
        error = fmax(error, screen_error);
        left &= sx < 0; right &= sx >= view.width;
        top &= sy < 0; bottom &= sy >= view.height;
        if (error > best) { best = error; edge = i; }
    }
    if (left || right || top || bottom) return 1;
    if (best > 0.5 && depth < 14) {
        CameraVertex p = vertices[edge], q = vertices[(edge + 1) % 3];
        CameraVertex r = vertices[(edge + 2) % 3];
        CameraVertex m = {(p.x + q.x) * 0.5, (p.y + q.y) * 0.5,
                          (p.z + q.z) * 0.5, (p.u + q.u) * 0.5, (p.v + q.v) * 0.5};
        return terrain_triangle(batch, p, m, r, depth + 1)
            && terrain_triangle(batch, m, q, r, depth + 1);
    }
    if (batch->count == TV_FLIGHT_BATCH_VERTICES && !tv_flight_batch_flush(batch)) return 0;
    for (i = 0; i < 3; ++i) {
        CameraVertex p = vertices[i];
        batch->vertices[batch->count++] = (SDL_Vertex){
            {(float)(view.width / 2 + view.focal * p.x / p.z),
             (float)(view.height / 2 - view.focal * p.y / p.z)},
            {batch->color.r / 255.f, batch->color.g / 255.f, batch->color.b / 255.f, batch->color.a / 255.f},
            {(float)p.u, (float)p.v}
        };
    }
    return 1;
}

static double viewport_distance(CameraVertex p, int side, TvFlightProjection view)
{
    switch (side) {
    case 0: return p.x + p.z * (view.width / 2 / view.focal);
    case 1: return p.z * (view.width / 2 / view.focal) - p.x;
    case 2: return p.y + p.z * (view.height / 2 / view.focal);
    default: return p.z * (view.height / 2 / view.focal) - p.y;
    }
}

int tv_flight_sphere_visible(const TvFlightCamera *camera, double x, double y, double z, double radius)
{
    double dx = x - camera->x, dy = y - camera->y, dz = z - camera->z;
    double sy = sin(camera->yaw), cy = cos(camera->yaw);
    double sp = sin(camera->pitch), cp = cos(camera->pitch);
    double sr = sin(camera->roll), cr = cos(camera->roll);
    double forward = dx * sy + dz * cy;
    double right = dx * cy - dz * sy, up = dy * cp - forward * sp;
    CameraVertex center = {right * cr + up * sr, up * cr - right * sr,
                           dy * sp + forward * cp, 0, 0};
    int side;
    TvFlightProjection view = tv_flight_projection(camera);
    if (center.z + radius < near_clip(camera)) return 0;
    for (side = 0; side < 4; ++side) {
        double ratio = (side < 2 ? view.width : view.height) / 2 / view.focal;
        if (viewport_distance(center, side, view) < -radius * hypot(1, ratio) - 1e-9) return 0;
    }
    return 1;
}

static size_t clip_viewport(const CameraVertex *in, size_t count, CameraVertex *out, int side,
                            TvFlightProjection view)
{
    size_t i, n = 0;
    for (i = 0; i < count; ++i) {
        CameraVertex a = in[i], b = in[(i + 1) % count];
        double da = viewport_distance(a, side, view), db = viewport_distance(b, side, view);
        if (da >= 0) out[n++] = a;
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
            double t = da / (da - db);
            out[n++] = (CameraVertex){a.x + t * (b.x - a.x), a.y + t * (b.y - a.y),
                a.z + t * (b.z - a.z), a.u + t * (b.u - a.u), a.v + t * (b.v - a.v)};
        }
    }
    return n;
}

static int flight_polygon_impl(SDL_Renderer *renderer, SDL_Texture *texture,
                               SDL_GPUTexture *array_texture, int array_layer,
                               const TvFlightCamera *camera, const TvFlightVertex *points,
                               size_t count, SDL_Color color, int perspective, double near_plane,
                               TvFlightBatch *shared_batch, int particle)
{
    CameraVertex input[32], clipped[32], viewport[32];
    TvFlightVertex slice[2][16];
    SDL_Vertex triangles[90];
    size_t i, n = 0, t = 0;
    TvFlightProjection view = tv_flight_projection(camera);
    double focal = view.focal;
    double sy = sin(camera->yaw), cy = cos(camera->yaw);
    double sp = sin(camera->pitch), cp = cos(camera->pitch);
    double sr = sin(camera->roll), cr = cos(camera->roll);
    if (count < 3 || count > 8) return 0;
    /* Keep the original triangle planes when clipping non-planar quads. */
    if (perspective && (texture || array_texture) && count > 3) {
        for (i = 1; i + 1 < count; ++i) {
            TvFlightVertex triangle[3] = {points[0], points[i], points[i + 1]};
            if (!flight_polygon_impl(renderer, texture, array_texture, array_layer,
                                     camera, triangle, 3, color,
                                     perspective, near_plane, shared_batch, particle)) return 0;
        }
        return 1;
    }
    if (camera->clip_z_max > camera->clip_z_min || camera->clip_x_max > camera->clip_x_min) {
        int side;
        for (side = 0; side < 4; ++side) {
            double low = side < 2 ? camera->clip_x_min : camera->clip_z_min;
            double high = side < 2 ? camera->clip_x_max : camera->clip_z_max;
            double plane = side % 2 ? high : low;
            size_t j, length = 0;
            if (high <= low) continue;
            for (j = 0; j < count; ++j) {
                TvFlightVertex a = points[j], b = points[(j + 1) % count];
                double da = side < 2 ? a.x : a.z, db = side < 2 ? b.x : b.z;
                int inside_a = side % 2 ? da < plane : da >= plane;
                int inside_b = side % 2 ? db < plane : db >= plane;
                if (inside_a) slice[side % 2][length++] = a;
                if (inside_a != inside_b) {
                    double f = (plane - da) / (db - da);
                    slice[side % 2][length++] = (TvFlightVertex){
                        side < 2 ? plane : a.x + f * (b.x - a.x), a.y + f * (b.y - a.y),
                        side < 2 ? a.z + f * (b.z - a.z) : plane,
                        (float)(a.u + f * (b.u - a.u)), (float)(a.v + f * (b.v - a.v))
                    };
                }
            }
            count = length;
            points = slice[side % 2];
            if (count < 3) return 1;
        }
    }
    for (i = 0; i < count; ++i) {
        double dx = points[i].x - camera->x, dy = points[i].y - camera->y;
        double dz = points[i].z - camera->z;
        double forward = dx * sy + dz * cy;
        double right = dx * cy - dz * sy, up = dy * cp - forward * sp;
        input[i] = (CameraVertex){right * cr + up * sr, up * cr - right * sr,
                                  dy * sp + forward * cp, points[i].u, points[i].v};
    }
    for (i = 0; i < count; ++i) {
        CameraVertex a = input[i], b = input[(i + 1) % count];
        int inside_a = a.z >= near_plane, inside_b = b.z >= near_plane;
        if (inside_a) clipped[n++] = a;
        if (inside_a != inside_b) {
            double f = (near_plane - a.z) / (b.z - a.z);
            clipped[n++] = (CameraVertex){a.x + f * (b.x - a.x), a.y + f * (b.y - a.y),
                near_plane, a.u + f * (b.u - a.u), a.v + f * (b.v - a.v)};
        }
    }
    if (n < 3) return 1;
    {
        int side;
        for (side = 0; side < 4; ++side) {
            int outside = 1;
            for (i = 0; i < n; ++i) {
                if (viewport_distance(clipped[i], side, view) >= 0) {
                    outside = 0;
                    break;
                }
            }
            if (outside) return 1;
        }
    }
    if (near_plane < 0.15) {
        int side;
        for (side = 0; side < 4 && n >= 3; ++side) {
            n = clip_viewport(clipped, n, viewport, side, view);
            for (i = 0; i < n; ++i) clipped[i] = viewport[i];
        }
        if (n < 3) return 1;
    }
    if (camera->gpu) {
        TvGpuVertex vertices[32];
        double nx = 0, ny = 0, nz = 0, distance = 1;
        if (camera->depth_plane) {
            const double *p = camera->depth_plane;
            nx = p[0] * (cy * cr - sy * sp * sr) + p[1] * cp * sr
               + p[2] * (-sy * cr - cy * sp * sr);
            ny = p[0] * (-sy * sp * cr - cy * sr) + p[1] * cp * cr
               + p[2] * (-cy * sp * cr + sy * sr);
            nz = p[0] * sy * cp + p[1] * sp + p[2] * cy * cp;
            distance = p[3] - p[0] * camera->x - p[1] * camera->y - p[2] * camera->z;
        }
        for (i = 0; i < n; ++i) {
            CameraVertex p = clipped[i];
            /* Reverse-Z with an infinite far plane; CPU clipping retains the
               existing near plane, including close cinematic cameras. */
            vertices[i] = (TvGpuVertex){
                {(float)(2 * focal * p.x / view.width), (float)(2 * focal * p.y / view.height),
                 .001f, (float)p.z},
                {(float)p.u, (float)p.v, array_texture ? (float)array_layer : (perspective ? 0.f : 1.f)},
                {color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f},
                {(float)(.001 * nx / (distance * focal)),
                 (float)(-.001 * ny / (distance * focal)),
                 camera->depth_plane
                    ? (float)(.001 * (nz - nx * view.width / (2 * focal)
                                          + ny * view.height / (2 * focal)) / distance) : 0.f},
                {(float)p.x, (float)p.y, (float)p.z,
                 camera->depth_plane ? 0.f : camera->light ? 1.f : 2.f}
            };
        }
        if (array_texture)
            return tv_gpu_scene_polygon_array(camera->gpu, array_texture, vertices, n);
        return particle ? tv_gpu_scene_particle(camera->gpu, tv_texture_resolve(texture), vertices, n)
                        : tv_gpu_scene_polygon(camera->gpu, tv_texture_resolve(texture), vertices, n);
    }
    if (perspective && texture) {
        TvFlightBatch local = {.renderer = renderer, .texture = texture, .color = color};
        TvFlightBatch *batch = shared_batch ? shared_batch : &local;
        if (shared_batch && shared_batch->texture != texture) {
            if (!tv_flight_batch_flush(shared_batch)) return 0;
            shared_batch->texture = texture;
            if (!SDL_GetTextureSize(texture, &batch->texture_width, &batch->texture_height)) {
                fprintf(stderr, "Cannot query perspective batch texture: %s\n", SDL_GetError());
                return 0;
            }
        }
        batch->color = color;
        batch->projection = view;
        batch->texture_scale = tv_texture_resolve(texture) != texture ? 4 : 1;
        if (!shared_batch && !SDL_GetTextureSize(texture, &batch->texture_width, &batch->texture_height)) {
            fprintf(stderr, "Cannot query perspective texture: %s\n", SDL_GetError());
            return 0;
        }
        for (i = 1; i + 1 < n; ++i)
            if (!terrain_triangle(batch, clipped[0], clipped[i], clipped[i + 1], 0)) return 0;
        return shared_batch || tv_flight_batch_flush(batch);
    }
    for (i = 1; i + 1 < n; ++i) {
        size_t ids[3] = {0, i, i + 1}, j;
        for (j = 0; j < 3; ++j) {
            CameraVertex p = clipped[ids[j]];
            triangles[t++] = (SDL_Vertex){{(float)(view.width / 2 + focal * p.x / p.z),
                                           (float)(view.height / 2 - focal * p.y / p.z)},
                                          {color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f},
                                          {(float)p.u, (float)p.v}};
        }
    }
    if (shared_batch) {
        if ((shared_batch->texture != texture || shared_batch->count + (int)t > TV_FLIGHT_BATCH_VERTICES)
            && !tv_flight_batch_flush(shared_batch)) return 0;
        shared_batch->texture = texture;
        for (i = 0; i < t; ++i) shared_batch->vertices[shared_batch->count++] = triangles[i];
        return 1;
    }
    if (!SDL_RenderGeometry(renderer, tv_texture_resolve(texture), triangles, (int)t, NULL, 0)) {
        fprintf(stderr, "Flight geometry failed: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}

int tv_flight_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                      const TvFlightCamera *camera, const TvFlightVertex *points,
                      size_t count, SDL_Color color)
{
    return flight_polygon(renderer, texture, camera, points, count, color, 0, near_clip(camera), NULL, 0);
}

int tv_flight_particle_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                               const TvFlightCamera *camera, const TvFlightVertex *points,
                               size_t count, SDL_Color color)
{
    return flight_polygon(renderer, texture, camera, points, count, color, 0, near_clip(camera), NULL, 1);
}

int tv_flight_polygon_batch(TvFlightBatch *batch, SDL_Texture *texture,
                            const TvFlightCamera *camera, const TvFlightVertex *points,
                            size_t count, SDL_Color color)
{
    return flight_polygon(batch->renderer, texture, camera, points, count, color, 0, near_clip(camera), batch, 0);
}

int tv_flight_perspective_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                                  const TvFlightCamera *camera, const TvFlightVertex *points,
                                  size_t count, SDL_Color color)
{
    return flight_polygon(renderer, texture, camera, points, count, color, 1, near_clip(camera), NULL, 0);
}

int tv_flight_perspective_polygon_batch(TvFlightBatch *batch, SDL_Texture *texture,
                                        const TvFlightCamera *camera, const TvFlightVertex *points,
                                        size_t count, SDL_Color color)
{
    return flight_polygon(batch->renderer, texture, camera, points, count, color, 1, near_clip(camera), batch, 0);
}

int tv_flight_tunnel_polygon(SDL_Renderer *renderer, SDL_Texture *texture,
                             const TvFlightCamera *camera, const TvFlightVertex *points,
                             size_t count, SDL_Color color)
{
    return flight_polygon(renderer, texture, camera, points, count, color, 1, 0.005, NULL, 0);
}
