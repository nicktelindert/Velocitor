#include "model_render.h"
#include "ai_scale.h"
#include "proc_synth.h"
#include "bc7_cache.h"
#include "gpu_scene.h"
#include "texture.h"
#include "model.h"
#include "text_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 1024, HEIGHT = 768 };

static int model_cache_ai;
static int model_load_all;

void tv_model_scene_set_load_all(int enable)
{
    model_load_all = enable ? 1 : 0;
}

void tv_model_scene_set_texture_mode(int ai_textures)
{
    model_cache_ai = ai_textures < 0 ? 0 : ai_textures > 2 ? 2 : ai_textures;
}

typedef struct {
    char name[33];
    SDL_Texture *texture;
    int masked;
} ModelTexture;
struct TvModelScene {
    TvModel *models;
    TvModel *morphed;
    TvModel *wrecks;
    double *radii;
    double *wreck_radii;
    size_t model_count;
    ModelTexture *textures;
    size_t texture_count;
    double animation_time;
    TvModel player;
    TvModel *projectiles;
    size_t projectile_count;
    TvModel departure;
    TvModel briefing;
    int player_loaded;
    int departure_loaded;
    int shield_loaded;
    double player_shield_elapsed;
    struct ModelBsp *geometry;
};

typedef struct BspTriangle {
    TvFlightVertex vertices[3];
    size_t face;
    struct BspTriangle *next;
} BspTriangle;

typedef struct BspNode {
    double nx, ny, nz, offset;
    BspTriangle *triangles;
    struct BspNode *front, *back;
} BspNode;

typedef struct ModelBsp {
    const TvModel *model;
    BspNode *root;
    struct ModelBsp *next;
} ModelBsp;

static void triangle_list_free(BspTriangle *triangles)
{
    while (triangles) {
        BspTriangle *next = triangles->next;
        free(triangles);
        triangles = next;
    }
}

static void bsp_free(BspNode *node)
{
    if (!node) return;
    bsp_free(node->front);
    bsp_free(node->back);
    triangle_list_free(node->triangles);
    free(node);
}

static double plane_distance(const BspNode *plane, TvFlightVertex p)
{
    return plane->nx * p.x + plane->ny * p.y + plane->nz * p.z - plane->offset;
}

static int triangle_plane(const TvFlightVertex points[3], BspNode *plane)
{
    double ax = points[1].x - points[0].x, ay = points[1].y - points[0].y, az = points[1].z - points[0].z;
    double bx = points[2].x - points[0].x, by = points[2].y - points[0].y, bz = points[2].z - points[0].z;
    double nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
    double length = hypot(hypot(nx, ny), nz);
    if (length < 1e-14) return 0;
    plane->nx = nx / length; plane->ny = ny / length; plane->nz = nz / length;
    plane->offset = plane->nx * points[0].x + plane->ny * points[0].y + plane->nz * points[0].z;
    return 1;
}

static int triangle_sides(const BspTriangle *triangle, const BspNode *plane)
{
    int sides = 0;
    for (int i = 0; i < 3; ++i) {
        double d = plane_distance(plane, triangle->vertices[i]);
        if (d > 1e-9) sides |= 1;
        if (d < -1e-9) sides |= 2;
    }
    return sides;
}

static int triangle_append(BspTriangle **list, const TvFlightVertex points[3], size_t face,
                            size_t *fragments)
{
    BspTriangle *triangle;
    BspNode plane;
    if (!triangle_plane(points, &plane)) return 1;
    if (++*fragments > 131072) {
        fprintf(stderr, "Model BSP exceeds geometry limit\n"); return 0;
    }
    triangle = malloc(sizeof(*triangle));
    if (!triangle) { fprintf(stderr, "Cannot allocate model BSP triangle\n"); return 0; }
    memcpy(triangle->vertices, points, sizeof(triangle->vertices));
    triangle->face = face; triangle->next = *list;
    *list = triangle;
    return 1;
}

static int split_triangle(const BspTriangle *triangle, const BspNode *plane,
                           BspTriangle **front, BspTriangle **back, size_t *fragments)
{
    TvFlightVertex polygon[2][4];
    int count[2] = {0, 0};
    for (int i = 0; i < 3; ++i) {
        TvFlightVertex a = triangle->vertices[i], b = triangle->vertices[(i + 1) % 3];
        double da = plane_distance(plane, a), db = plane_distance(plane, b);
        if (da >= -1e-9) polygon[0][count[0]++] = a;
        if (da <= 1e-9) polygon[1][count[1]++] = a;
        if ((da > 1e-9 && db < -1e-9) || (da < -1e-9 && db > 1e-9)) {
            double t = da / (da - db);
            TvFlightVertex p = {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y),
                a.z + t * (b.z - a.z), (float)(a.u + t * (b.u - a.u)), (float)(a.v + t * (b.v - a.v))};
            polygon[0][count[0]++] = p;
            polygon[1][count[1]++] = p;
        }
    }
    for (int side = 0; side < 2; ++side) for (int i = 1; i + 1 < count[side]; ++i) {
        TvFlightVertex points[3] = {polygon[side][0], polygon[side][i], polygon[side][i + 1]};
        if (!triangle_append(side ? back : front, points, triangle->face, fragments)) return 0;
    }
    return 1;
}

static BspNode *bsp_build(BspTriangle *triangles, unsigned depth, size_t *fragments, int *ok)
{
    BspNode *node;
    BspTriangle *front = NULL, *back = NULL, *candidate;
    size_t best = SIZE_MAX;
    unsigned tested = 0;
    if (!triangles) return NULL;
    if (depth > 2048 || !(node = calloc(1, sizeof(*node)))) {
        fprintf(stderr, "Cannot build model BSP (depth %u)\n", depth);
        triangle_list_free(triangles); *ok = 0; return NULL;
    }
    for (candidate = triangles; candidate && tested < 16; candidate = candidate->next, ++tested) {
        BspNode plane = {0};
        size_t f = 0, b = 0, splits = 0, score;
        triangle_plane(candidate->vertices, &plane);
        for (BspTriangle *t = triangles; t; t = t->next) {
            int sides = triangle_sides(t, &plane);
            f += sides == 1; b += sides == 2; splits += sides == 3;
        }
        score = 4 * splits + (f > b ? f - b : b - f);
        if (score < best) { best = score; *node = plane; }
    }
    while (triangles) {
        BspTriangle *t = triangles;
        int sides = triangle_sides(t, node);
        triangles = t->next;
        if (!sides) {
            BspTriangle **position = &node->triangles;
            while (*position && (*position)->face <= t->face) position = &(*position)->next;
            t->next = *position; *position = t;
        } else if (sides == 1) {
            t->next = front; front = t;
        } else if (sides == 2) {
            t->next = back; back = t;
        } else {
            int split = split_triangle(t, node, &front, &back, fragments);
            free(t);
            if (!split) {
                triangle_list_free(triangles); triangle_list_free(front); triangle_list_free(back);
                bsp_free(node); *ok = 0; return NULL;
            }
        }
    }
    node->front = bsp_build(front, depth + 1, fragments, ok);
    if (*ok) node->back = bsp_build(back, depth + 1, fragments, ok);
    else triangle_list_free(back);
    if (!*ok) { bsp_free(node); return NULL; }
    return node;
}

static ModelBsp *model_geometry(TvModelScene *scene, const TvModel *model)
{
    ModelBsp *geometry;
    BspTriangle *triangles = NULL;
    size_t fragments = 0;
    int ok = 1;
    for (geometry = scene->geometry; geometry; geometry = geometry->next)
        if (geometry->model == model) return geometry;
    geometry = calloc(1, sizeof(*geometry));
    if (!geometry) { fprintf(stderr, "Cannot allocate model BSP cache\n"); return NULL; }
    for (size_t j = 0; j < model->face_count; ++j) {
        const TvModelFace *face = &model->faces[j];
        TvFlightVertex points[8];
        for (size_t k = 0; k < face->corner_count; ++k) {
            const TvModelVertex *v = &model->vertices[face->corners[k].vertex];
            points[k] = (TvFlightVertex){v->x / (model->scale * 16.0), v->y / (model->scale * 16.0),
                v->z / (model->scale * 16.0), face->corners[k].u / 16777216.0f,
                face->corners[k].v / 16777216.0f};
        }
        for (size_t k = 1; k + 1 < face->corner_count; ++k) {
            TvFlightVertex triangle[3] = {points[0], points[k], points[k + 1]};
            if (!triangle_append(&triangles, triangle, j, &fragments)) {
                triangle_list_free(triangles); free(geometry); return NULL;
            }
        }
    }
    geometry->root = bsp_build(triangles, 0, &fragments, &ok);
    if (!ok) { free(geometry); return NULL; }
    geometry->model = model;
    geometry->next = scene->geometry;
    scene->geometry = geometry;
    return geometry;
}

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

double tv_model_scene_object_radius(const TvModelScene *scene, const TvObject *object)
{
    return object->destroyed ? scene->wreck_radii[object->definition] : scene->radii[object->definition];
}

double tv_model_scene_player_radius(const TvModelScene *scene)
{
    return model_radius(&scene->player);
}

double tv_model_scene_departure_radius(const TvModelScene *scene)
{
    return model_radius(&scene->departure);
}

const TvModel *tv_model_scene_model(const TvModelScene *scene, size_t index)
{
    if (index >= scene->model_count) {
        fprintf(stderr, "Invalid model index %zu\n", index);
        return NULL;
    }
    return &scene->models[index];
}

const TvModel *tv_model_scene_current(const TvModelScene *scene, size_t index)
{
    if (index >= scene->model_count) {
        fprintf(stderr, "Invalid model index %zu\n", index);
        return NULL;
    }
    if (scene->morphed && scene->morphed[index].vertices)
        return &scene->morphed[index];
    return tv_model_morph_key(&scene->models[index], scene->animation_time);
}

const TvModel *tv_model_scene_wreck(const TvModelScene *scene, size_t index)
{
    if (index >= scene->model_count || !scene->wrecks[index].vertex_count) {
        fprintf(stderr, "Invalid wreck model index %zu\n", index);
        return NULL;
    }
    return &scene->wrecks[index];
}

/* Clamp-pads a square RGBA32 surface by `pad` texels on each side into `dst`
   at `(origin_x, origin_y)`, optionally dilating RGB into transparent cutout
   pixels so SPAN sees clean edges. */
static int pad_model_surface_into(SDL_Surface *dst, int origin_x, int origin_y,
                                  const SDL_Surface *src, int pad, int dilate_alpha)
{
    int w = src->w, h = src->h;
    SDL_Surface *base = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    if (!base) return 0;
    for (int y = 0; y < h; ++y)
        memcpy((unsigned char *)base->pixels + (size_t)y * base->pitch,
               (const unsigned char *)src->pixels + (size_t)y * src->pitch, (size_t)w * 4u);
    if (dilate_alpha) {
        /* 3 passes of neighbour RGB bleed into alpha==0 cutout texels. */
        for (int pass = 0; pass < 3; ++pass) {
            unsigned char *buf = malloc((size_t)w * h * 4u);
            if (!buf) break;
            for (int y = 0; y < h; ++y) {
                const unsigned char *srow = (const unsigned char *)base->pixels + (size_t)y * base->pitch;
                unsigned char *drow = buf + (size_t)y * w * 4u;
                for (int x = 0; x < w; ++x) {
                    const unsigned char *p = srow + x * 4;
                    if (p[3] > 0) {
                        memcpy(drow + x * 4, p, 4);
                        continue;
                    }
                    int r = 0, g = 0, b = 0, n = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        int ny = y + dy;
                        if (ny < 0 || ny >= h) continue;
                        const unsigned char *nr = (const unsigned char *)base->pixels + (size_t)ny * base->pitch;
                        for (int dx = -1; dx <= 1; ++dx) {
                            int nx = x + dx;
                            if (nx < 0 || nx >= w) continue;
                            const unsigned char *np = nr + nx * 4;
                            if (np[3] > 0) { r += np[0]; g += np[1]; b += np[2]; ++n; }
                        }
                    }
                    if (n > 0) {
                        drow[x * 4 + 0] = (unsigned char)(r / n);
                        drow[x * 4 + 1] = (unsigned char)(g / n);
                        drow[x * 4 + 2] = (unsigned char)(b / n);
                        drow[x * 4 + 3] = 255;
                    } else {
                        memcpy(drow + x * 4, p, 4);
                    }
                }
            }
            for (int y = 0; y < h; ++y)
                memcpy((unsigned char *)base->pixels + (size_t)y * base->pitch,
                       buf + (size_t)y * w * 4u, (size_t)w * 4u);
            free(buf);
        }
    }
    /* Mirror-pad (reflect) rather than clamp-to-edge so SPAN's receptive field
       sees real 2D surface grain instead of 1D streaked borders. */
    for (int y = 0; y < h + pad * 2; ++y) {
        int sy = y - pad;
        while (sy < 0 || sy >= h) {
            if (sy < 0) sy = -sy - 1;
            if (sy >= h) sy = 2 * h - 1 - sy;
        }
        const unsigned char *srow = (const unsigned char *)base->pixels + (size_t)sy * base->pitch;
        unsigned char *drow = (unsigned char *)dst->pixels
            + (size_t)(origin_y + y) * dst->pitch + (size_t)origin_x * 4u;
        for (int x = 0; x < w + pad * 2; ++x) {
            int sx = x - pad;
            while (sx < 0 || sx >= w) {
                if (sx < 0) sx = -sx - 1;
                if (sx >= w) sx = 2 * w - 1 - sx;
            }
            memcpy(drow + x * 4, srow + sx * 4, 4);
        }
    }
    SDL_DestroySurface(base);
    return 1;
}

static SDL_Surface *pad_model_surface(const SDL_Surface *src, int pad, int dilate_alpha)
{
    SDL_Surface *padded = SDL_CreateSurface(src->w + pad * 2, src->h + pad * 2,
                                            SDL_PIXELFORMAT_RGBA32);
    if (!padded) return NULL;
    if (!pad_model_surface_into(padded, 0, 0, src, pad, dilate_alpha)) {
        SDL_DestroySurface(padded);
        return NULL;
    }
    return padded;
}

static SDL_GPUTexture *load_or_gen_model_pbr(SDL_Renderer *renderer, TvPoolEntry *entry,
                                             int cell, int masked,
                                             SDL_Surface **albedo_surf,
                                             const TvBc7Image *albedo_bc7,
                                             TvAiPbrMap map, SDL_GPUDevice **out_device)
{
    const char *pbr_env = getenv("TV_AI_PBR");
    if (pbr_env && !strcmp(pbr_env, "0")) return NULL;
    const int mips = tv_bc7_mip_count(cell, cell);
    TvBc7Image img = {0};
    int have = tv_pool_get(entry, 1 + map, &img);
    if (!have) {
        tv_bc7_free(&img);
        if (!tv_ai_pbr_available(map)) return NULL;
        if (!*albedo_surf && albedo_bc7 && albedo_bc7->blocks)
            *albedo_surf = tv_bc7_decode_surface(albedo_bc7);
        if (!*albedo_surf) return NULL;
        const int pad = 32;
        SDL_Surface *padded = pad_model_surface(*albedo_surf, pad, masked);
        SDL_Surface *gen = padded ? tv_ai_pbr_generate(padded, map) : NULL;
        SDL_Surface *cropped = gen ? SDL_CreateSurface(cell, cell, SDL_PIXELFORMAT_RGBA32) : NULL;
        int ok = 0;
        if (gen && cropped) {
            int scale = gen->w / padded->w;
            SDL_Rect src = {pad * scale, pad * scale, cell * scale, cell * scale};
            SDL_Rect dst = {0, 0, cell, cell};
            SDL_SetSurfaceBlendMode(gen, SDL_BLENDMODE_NONE);
            ok = scale == 1
                ? (SDL_BlitSurface(gen, &src, cropped, &dst) ? 1 : 0)
                : (SDL_BlitSurfaceScaled(gen, &src, cropped, &dst, SDL_SCALEMODE_LINEAR) ? 1 : 0);
            if (ok) {
                ok = (map == TV_AI_PBR_NORMAL)
                    ? tv_bc7_encode_surface_normal_mips(cropped, &img)
                    : tv_bc7_encode_surface_linear_mips(cropped, &img);
            }
            if (ok) tv_pool_put(entry, 1 + map, &img);
        }
        SDL_DestroySurface(cropped);
        SDL_DestroySurface(gen);
        SDL_DestroySurface(padded);
        if (!ok) { tv_bc7_free(&img); return NULL; }
    }
    if (!renderer) { tv_bc7_free(&img); return NULL; }
    SDL_GPUTexture *gpu = tv_gpu_texture_from_bc7_2d(renderer, cell, cell, mips,
                                                     img.blocks, img.size, out_device);
    tv_bc7_free(&img);
    return gpu;
}

static SDL_Texture *build_model_texture(SDL_Renderer *renderer, const char *resource, int preset,
                                        const unsigned char *pixels, int side,
                                        const unsigned char palette[768], int masked)
{
    if (renderer && (!tv_gpu_scene_get(renderer) || !tv_gpu_supports_bc7(renderer))) return NULL;
    int use_proc = (preset > 0 && (side == 64 || side == 256) && tv_proc_synth_enabled());
    int ai_mode = use_proc ? preset : (side == 64 ? preset : 0);
    int cell = ai_mode >= 2 ? 512 : ai_mode == 1 ? 256 : side;
    int mips = tv_bc7_mip_count(cell, cell);
    TvPoolEntry *entry = tv_pool_open(resource, ai_mode, masked ? TV_MASKED : TV_MODEL,
                                      pixels, side * side, palette, cell);
    if (!renderer && !tv_pool_first_visit(entry)) { tv_pool_close(entry); return NULL; }
    SDL_Texture *texture = tv_pool_texture(entry, renderer);
    if (texture) { tv_pool_close(entry); return texture; }
    TvBc7Image albedo_bc7 = {0};
    SDL_Surface *albedo_surf = NULL;
    int cached;
prepare_model:
    cached = tv_pool_get(entry, 0, &albedo_bc7);
    if (!cached && !use_proc && ai_mode && !tv_ai_scale_level_4x_available()) {
        tv_pool_close(entry);
        return build_model_texture(renderer, resource, 0, pixels, side, palette, masked);
    }
    if (!cached) {
        tv_bc7_free(&albedo_bc7);
        if (use_proc) {
            unsigned char *rgba = (unsigned char *)malloc((size_t)side * side * 4);
            if (!rgba) { tv_pool_close(entry); return NULL; }
            for (int p = 0; p < side * side; ++p) {
                unsigned index = pixels[p];
                rgba[p * 4 + 0] = palette[index * 3 + 0];
                rgba[p * 4 + 1] = palette[index * 3 + 1];
                rgba[p * 4 + 2] = palette[index * 3 + 2];
                rgba[p * 4 + 3] = masked && index == 0 ? 0 : 255;
            }
            TvProcSynthResult res = {0};
            int ok = tv_proc_synth_model_tile(rgba, side, resource, cell, masked, &res);
            free(rgba);
            if (!ok) { tv_pool_close(entry); return NULL; }
            TvBc7Image nrm_bc7 = {0}, rgh_bc7 = {0}, hgt_bc7 = {0};
            ok = tv_bc7_encode_surface_mips(res.albedo, &albedo_bc7)
              && tv_bc7_encode_surface_normal_mips(res.normal, &nrm_bc7)
              && tv_bc7_encode_surface_linear_mips(res.roughness, &rgh_bc7)
              && tv_bc7_encode_surface_linear_mips(res.height, &hgt_bc7);
            tv_proc_synth_free(&res);
            if (!ok) {
                tv_bc7_free(&albedo_bc7);
                tv_bc7_free(&nrm_bc7);
                tv_bc7_free(&rgh_bc7);
                tv_bc7_free(&hgt_bc7);
                tv_pool_close(entry);
                return NULL;
            }
            /* Store albedo (slot 0) first, then PBR maps 1..3 so tv_pool_put commits cleanly. */
            tv_pool_put(entry, 0, &albedo_bc7);
            tv_pool_put(entry, 1 + TV_AI_PBR_NORMAL, &nrm_bc7);
            tv_pool_put(entry, 1 + TV_AI_PBR_ROUGHNESS, &rgh_bc7);
            tv_pool_put(entry, 1 + TV_AI_PBR_HEIGHT, &hgt_bc7);
            tv_bc7_free(&nrm_bc7);
            tv_bc7_free(&rgh_bc7);
            tv_bc7_free(&hgt_bc7);
        } else {
            SDL_Surface *raw = SDL_CreateSurface(side, side, SDL_PIXELFORMAT_RGBA32);
            if (!raw) { tv_pool_close(entry); return NULL; }
            for (int y = 0; y < side; ++y) {
                unsigned char *row = (unsigned char *)raw->pixels + (size_t)y * raw->pitch;
                for (int x = 0; x < side; ++x) {
                    unsigned index = pixels[y * side + x];
                    memcpy(row + x * 4, palette + index * 3, 3);
                    row[x * 4 + 3] = masked && index == 0 ? 0 : 255;
                }
            }
            if (ai_mode > 0) {
                const int pad = 32;
                SDL_Surface *padded = pad_model_surface(raw, pad, 0);
                SDL_Surface *up = padded ? tv_ai_scale_level_4x(padded) : NULL;
                SDL_DestroySurface(padded);
                if (up) {
                    SDL_Surface *p1 = SDL_CreateSurface(256, 256, SDL_PIXELFORMAT_RGBA32);
                    SDL_Rect src = {pad * 4, pad * 4, 256, 256};
                    SDL_Rect dst = {0, 0, 256, 256};
                    SDL_SetSurfaceBlendMode(up, SDL_BLENDMODE_NONE);
                    if (p1 && !SDL_BlitSurface(up, &src, p1, &dst)) {
                        SDL_DestroySurface(p1);
                        p1 = NULL;
                    }
                    SDL_DestroySurface(up);
                    if (ai_mode >= 2 && p1) {
                        SDL_Surface *p2_in = pad_model_surface(p1, pad, 0);
                        SDL_Surface *p2_up = p2_in ? tv_ai_scale_level_4x(p2_in) : NULL;
                        SDL_DestroySurface(p2_in);
                        SDL_DestroySurface(p1);
                        if (p2_up) {
                            SDL_Surface *raw_1024 = SDL_CreateSurface(1024, 1024, SDL_PIXELFORMAT_RGBA32);
                            SDL_Rect s2 = {pad * 4, pad * 4, 1024, 1024};
                            SDL_Rect d2 = {0, 0, 1024, 1024};
                            SDL_SetSurfaceBlendMode(p2_up, SDL_BLENDMODE_NONE);
                            if (raw_1024 && SDL_BlitSurface(p2_up, &s2, raw_1024, &d2))
                                albedo_surf = tv_ai_scale_downsample_half(raw_1024);
                            SDL_DestroySurface(raw_1024);
                            SDL_DestroySurface(p2_up);
                        }
                    } else {
                        albedo_surf = p1;
                    }
                }
                if (!albedo_surf) {
                    ai_mode = 0;
                    cell = side;
                    mips = tv_bc7_mip_count(cell, cell);
                    tv_pool_close(entry);
                    entry = tv_pool_open(resource, 0, masked ? TV_MASKED : TV_MODEL,
                                         pixels, side * side, palette, side);
                    albedo_surf = raw;
                    raw = NULL;
                }
            } else {
                albedo_surf = raw;
                raw = NULL;
            }
            SDL_DestroySurface(raw);
            if (!tv_bc7_encode_surface_mips(albedo_surf, &albedo_bc7)) {
                SDL_DestroySurface(albedo_surf);
                tv_pool_close(entry);
                return NULL;
            }
            tv_pool_put(entry, 0, &albedo_bc7);
        }
    }

    if (renderer)
        texture = tv_gpu_sdl_texture_from_bc7(renderer, cell, cell, mips,
                                               albedo_bc7.blocks, albedo_bc7.size);
    if (texture) {
        if (!SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)
            || !SDL_SetTextureBlendMode(texture, masked ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE)) {
            SDL_DestroyTexture(texture);
            texture = NULL;
        }
    }
    if (renderer && !texture && cached && tv_pool_reject_upload(entry)) {
        tv_bc7_free(&albedo_bc7);
        goto prepare_model;
    }
    if (texture || !renderer) {
        const char *pbr_env = getenv("TV_AI_PBR");
        if (!(pbr_env && !strcmp(pbr_env, "0"))) {
            SDL_GPUDevice *dev = NULL, *tmp_dev = NULL;
            SDL_GPUTexture *n_tex = load_or_gen_model_pbr(renderer, entry, cell, masked,
                                                          &albedo_surf, &albedo_bc7, TV_AI_PBR_NORMAL, &tmp_dev);
            if (tmp_dev) dev = tmp_dev;
            SDL_GPUTexture *r_tex = load_or_gen_model_pbr(renderer, entry, cell, masked,
                                                          &albedo_surf, &albedo_bc7, TV_AI_PBR_ROUGHNESS, &tmp_dev);
            if (tmp_dev) dev = tmp_dev;
            SDL_GPUTexture *h_tex = load_or_gen_model_pbr(renderer, entry, cell, masked,
                                                          &albedo_surf, &albedo_bc7, TV_AI_PBR_HEIGHT, &tmp_dev);
            if (tmp_dev) dev = tmp_dev;
            if (dev && (n_tex || r_tex || h_tex))
                tv_gpu_texture_attach_pbr(texture, dev, n_tex, r_tex, h_tex);
            if (n_tex && r_tex && h_tex) tv_pool_register(entry, renderer, texture);
        }
    }
    tv_pool_close(entry);
    SDL_DestroySurface(albedo_surf);
    tv_bc7_free(&albedo_bc7);
    return texture;
}

SDL_Texture *tv_model_build_pbr_texture(SDL_Renderer *renderer, const char *resource,
                                        const unsigned char *pixels, int side,
                                        const unsigned char palette[768], int masked)
{
    return build_model_texture(renderer, resource, model_cache_ai, pixels, side, palette, masked);
}

static SDL_Texture *get_texture(TvModelScene *scene, const char *path, const TvPod *pod,
                                SDL_Renderer *renderer, const TvTerrain *terrain,
                                const char *name, int masked)
{
    char resource[33];
    const TvPodEntry *entry;
    unsigned char *pixels;
    SDL_Texture *texture;
    ModelTexture *new_textures;
    size_t i;
    int side;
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
    texture = tv_model_build_pbr_texture(renderer, resource, pixels, side, terrain->palette, masked);
    if (!texture)
        texture = tv_texture_indexed(renderer, pixels, side, side, terrain->palette, masked, 1);
    free(pixels);
    if (!texture) {
        fprintf(stderr, "Cannot create model texture: %s\n", SDL_GetError());
        return NULL;
    }
    new_textures = realloc(scene->textures, (scene->texture_count + 1) * sizeof(*new_textures));
    if (!new_textures) {
        fprintf(stderr, "Cannot allocate model texture list\n");
        tv_texture_destroy(texture);
        return NULL;
    }
    scene->textures = new_textures;
    strcpy(scene->textures[scene->texture_count].name, resource);
    scene->textures[scene->texture_count].masked = masked;
    scene->textures[scene->texture_count++].texture = texture;
    return texture;
}

typedef struct {
    char resource[33];
    int masked, side, ai_mode, cell, mips;
    TvPoolEntry *entry;
    int reused;
    unsigned char *pixels;
    TvBc7Image albedo_bc7;
    SDL_Surface *albedo_surf;
    SDL_Texture *texture;
    SDL_GPUTexture *pbr_tex[TV_AI_PBR_COUNT];
    SDL_GPUDevice *pbr_dev;
    int registered;
} PendingModelTex;

typedef struct {
    PendingModelTex *items;
    size_t count, capacity;
} PendingModelList;

static void free_pending_model_list(PendingModelList *list)
{
    if (!list) return;
    for (size_t i = 0; i < list->count; ++i) {
        PendingModelTex *it = &list->items[i];
        tv_pool_close(it->entry);
        free(it->pixels);
        SDL_DestroySurface(it->albedo_surf);
        tv_bc7_free(&it->albedo_bc7);
        if (!it->registered) {
            if (it->pbr_dev) {
                for (int m = 0; m < TV_AI_PBR_COUNT; ++m)
                    if (it->pbr_tex[m]) SDL_ReleaseGPUTexture(it->pbr_dev, it->pbr_tex[m]);
            }
            if (it->texture) tv_texture_destroy(it->texture);
        }
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static int collect_model_texture(TvModelScene *scene, PendingModelList *list,
                                 const char *path, const TvPod *pod,
                                 const char *name, int masked)
{
    char resource[33];
    const TvPodEntry *entry;
    unsigned char *pixels;
    if (!tv_resource_name(resource, "ART\\", name)) return 0;
    for (size_t i = 0; i < scene->texture_count; ++i)
        if (strcmp(scene->textures[i].name, resource) == 0 && scene->textures[i].masked == masked)
            return 1;
    for (size_t i = 0; i < list->count; ++i)
        if (strcmp(list->items[i].resource, resource) == 0 && list->items[i].masked == masked)
            return 1;
    entry = tv_pod_find(pod, resource);
    if (!entry || (entry->size != 4096 && entry->size != 65536)) {
        fprintf(stderr, "Missing or unsupported model texture: %s\n", resource);
        return 0;
    }
    pixels = malloc(entry->size);
    if (!pixels) { fprintf(stderr, "Cannot allocate model texture\n"); return 0; }
    if (!tv_pod_read_entry(path, entry, pixels, entry->size)) {
        fprintf(stderr, "Cannot read model texture: %s\n", resource);
        free(pixels);
        return 0;
    }
    if (list->count == list->capacity) {
        size_t next_cap = list->capacity ? list->capacity * 2 : 32;
        PendingModelTex *grown = realloc(list->items, next_cap * sizeof(*grown));
        if (!grown) {
            fprintf(stderr, "Cannot allocate pending model texture list\n");
            free(pixels);
            return 0;
        }
        list->items = grown;
        list->capacity = next_cap;
    }
    PendingModelTex *item = &list->items[list->count++];
    memset(item, 0, sizeof(*item));
    strcpy(item->resource, resource);
    item->masked = masked;
    item->side = entry->size == 4096 ? 64 : 256;
    item->pixels = pixels;
    return 1;
}

static int collect_model_textures(TvModelScene *scene, PendingModelList *list,
                                  const char *path, const TvPod *pod,
                                  const TvModel *model)
{
    int key, count = model->key_count ? model->key_count : 1;
    for (key = 0; key < count; ++key) {
        const TvModel *part = key ? &model->keys[key - 1] : model;
        for (size_t j = 0; j < part->face_count; ++j) {
            const TvModelFace *face = &part->faces[j];
            if (!face->textured) continue;
            if (face->animation > 0 && (size_t)face->animation <= part->animation_count) {
                const TvModelAnimation *anim = &part->animations[face->animation - 1];
                for (size_t f = 0; f < anim->frame_count; ++f)
                    if (!collect_model_texture(scene, list, path, pod, anim->frames[f], face->masked))
                        return 0;
            } else if (!collect_model_texture(scene, list, path, pod, face->texture, face->masked)) {
                return 0;
            }
        }
    }
    return 1;
}

static SDL_Surface *indexed_model_surface(const unsigned char *pixels, int side,
                                          const unsigned char palette[768], int masked)
{
    SDL_Surface *raw = SDL_CreateSurface(side, side, SDL_PIXELFORMAT_RGBA32);
    if (!raw) return NULL;
    for (int y = 0; y < side; ++y) {
        unsigned char *row = (unsigned char *)raw->pixels + (size_t)y * raw->pitch;
        for (int x = 0; x < side; ++x) {
            unsigned index = pixels[y * side + x];
            memcpy(row + x * 4, palette + index * 3, 3);
            row[x * 4 + 3] = masked && index == 0 ? 0 : 255;
        }
    }
    return raw;
}

static int register_scene_texture(TvModelScene *scene, const char *resource,
                                  int masked, SDL_Texture *texture)
{
    ModelTexture *new_textures = realloc(scene->textures,
                                         (scene->texture_count + 1) * sizeof(*new_textures));
    if (!new_textures) {
        fprintf(stderr, "Cannot allocate model texture list\n");
        tv_texture_destroy(texture);
        return 0;
    }
    scene->textures = new_textures;
    strcpy(scene->textures[scene->texture_count].name, resource);
    scene->textures[scene->texture_count].masked = masked;
    scene->textures[scene->texture_count++].texture = texture;
    return 1;
}

static TvModelProgressFn model_progress_fn;
static void *model_progress_userdata;

typedef struct {
    PendingModelList *list;
    const size_t *up_idx;
    size_t offset;
    unsigned in_batch;
    unsigned cols;
    int pad;
    int p1_stride;
    int p2_stride;
    int ultra;
    const unsigned char *palette;
    SDL_Surface *upscaled;
    SDL_Surface *pass2_out;
    int ok;
} ModelAlbedoEncodeJob;

static int SDLCALL model_albedo_encode_worker(void *data)
{
    ModelAlbedoEncodeJob *job = (ModelAlbedoEncodeJob *)data;
    job->ok = 1;
    if (job->pass2_out) SDL_SetSurfaceBlendMode(job->pass2_out, SDL_BLENDMODE_NONE);
    if (job->upscaled) SDL_SetSurfaceBlendMode(job->upscaled, SDL_BLENDMODE_NONE);
    for (unsigned c = 0; c < job->in_batch; ++c) {
        PendingModelTex *it = &job->list->items[job->up_idx[job->offset + c]];
        int col = (int)(c % job->cols), row = (int)(c / job->cols);
        if (job->ultra && job->pass2_out) {
            SDL_Surface *raw_1024 = SDL_CreateSurface(1024, 1024, SDL_PIXELFORMAT_RGBA32);
            SDL_Rect s2 = {(col * job->p2_stride + job->pad) * 4,
                           (row * job->p2_stride + job->pad) * 4, 1024, 1024};
            SDL_Rect d2 = {0, 0, 1024, 1024};
            if (raw_1024 && SDL_BlitSurface(job->pass2_out, &s2, raw_1024, &d2))
                it->albedo_surf = tv_ai_scale_downsample_half(raw_1024);
            SDL_DestroySurface(raw_1024);
        } else if (!job->ultra && job->upscaled) {
            SDL_Surface *p1 = SDL_CreateSurface(256, 256, SDL_PIXELFORMAT_RGBA32);
            SDL_Rect s1 = {(col * job->p1_stride + job->pad) * 4,
                           (row * job->p1_stride + job->pad) * 4, 256, 256};
            SDL_Rect d1 = {0, 0, 256, 256};
            if (p1 && SDL_BlitSurface(job->upscaled, &s1, p1, &d1))
                it->albedo_surf = p1;
            else
                SDL_DestroySurface(p1);
        }
        if (!it->albedo_surf) {
            it->ai_mode = 0;
            it->cell = it->side;
            it->mips = tv_bc7_mip_count(it->cell, it->cell);
            tv_pool_close(it->entry);
            it->entry = NULL; /* Never persist a fallback under the requested tier. */
            it->albedo_surf = indexed_model_surface(it->pixels, it->side,
                                                    job->palette, it->masked);
        }
        if (!it->albedo_surf || !tv_bc7_encode_surface_mips(it->albedo_surf, &it->albedo_bc7)) {
            job->ok = 0;
            break;
        }
        tv_pool_put(it->entry, 0, &it->albedo_bc7);
    }
    SDL_DestroySurface(job->pass2_out);
    SDL_DestroySurface(job->upscaled);
    job->pass2_out = NULL;
    job->upscaled = NULL;
    return job->ok ? 0 : 1;
}

typedef struct {
    PendingModelList *list;
    const size_t *group;
    size_t offset;
    unsigned in_batch;
    unsigned cols;
    int cell;
    int pad;
    int stride;
    int scale;
    TvAiPbrMap map;
    SDL_Surface *gen;
    TvBc7Image imgs[24];
    int img_ok[24];
} ModelPbrEncodeJob;

static int SDLCALL model_pbr_encode_worker(void *data)
{
    ModelPbrEncodeJob *job = (ModelPbrEncodeJob *)data;
    if (job->gen) SDL_SetSurfaceBlendMode(job->gen, SDL_BLENDMODE_NONE);
    for (unsigned c = 0; c < job->in_batch; ++c) {
        PendingModelTex *it = &job->list->items[job->group[job->offset + c]];
        int col = (int)(c % job->cols), row = (int)(c / job->cols);
        SDL_Surface *cropped = SDL_CreateSurface(job->cell, job->cell, SDL_PIXELFORMAT_RGBA32);
        int ok = 0;
        memset(&job->imgs[c], 0, sizeof(job->imgs[c]));
        if (cropped) {
            SDL_Rect src = {(col * job->stride + job->pad) * job->scale,
                            (row * job->stride + job->pad) * job->scale,
                            job->cell * job->scale, job->cell * job->scale};
            SDL_Rect dst = {0, 0, job->cell, job->cell};
            ok = job->scale == 1
                ? (SDL_BlitSurface(job->gen, &src, cropped, &dst) ? 1 : 0)
                : (SDL_BlitSurfaceScaled(job->gen, &src, cropped, &dst,
                                         SDL_SCALEMODE_LINEAR) ? 1 : 0);
            if (ok) {
                ok = (job->map == TV_AI_PBR_NORMAL)
                    ? tv_bc7_encode_surface_normal_mips(cropped, &job->imgs[c])
                    : tv_bc7_encode_surface_linear_mips(cropped, &job->imgs[c]);
            }
            SDL_DestroySurface(cropped);
        }
        if (ok) tv_pool_put(it->entry, 1 + job->map, &job->imgs[c]);
        job->img_ok[c] = ok;
    }
    SDL_DestroySurface(job->gen);
    job->gen = NULL;
    return 0;
}

static void finish_pbr_encode_job(ModelPbrEncodeJob *job, SDL_Renderer *renderer)
{
    for (unsigned c = 0; c < job->in_batch; ++c) {
        if (job->img_ok[c]) {
            PendingModelTex *it = &job->list->items[job->group[job->offset + c]];
            SDL_GPUDevice *dev = NULL;
            it->pbr_tex[job->map] = tv_gpu_texture_from_bc7_2d(
                renderer, job->cell, job->cell, it->mips,
                job->imgs[c].blocks, job->imgs[c].size, &dev);
            if (dev) it->pbr_dev = dev;
        }
        tv_bc7_free(&job->imgs[c]);
    }
}

typedef struct {
    PendingModelTex *items;
    const size_t *up_idx;
    size_t up_count;
    const unsigned char *palette;
    SDL_AtomicInt *next_index;
    TvBc7Image *albedo_out;
    TvBc7Image *normal_out;
    TvBc7Image *roughness_out;
    TvBc7Image *height_out;
    int ok;
} ProcModelBatchWorker;

static int SDLCALL proc_model_batch_worker(void *data)
{
    ProcModelBatchWorker *w = (ProcModelBatchWorker *)data;
    w->ok = 1;
    for (;;) {
        int slot = SDL_AddAtomicInt(w->next_index, 1);
        if (slot < 0 || (size_t)slot >= w->up_count) break;
        PendingModelTex *it = &w->items[w->up_idx[slot]];
        int side = it->side;
        unsigned char *rgba = (unsigned char *)malloc((size_t)side * side * 4);
        if (!rgba) { w->ok = 0; break; }
        for (int p = 0; p < side * side; ++p) {
            unsigned ci = it->pixels[p];
            rgba[p * 4 + 0] = w->palette[ci * 3 + 0];
            rgba[p * 4 + 1] = w->palette[ci * 3 + 1];
            rgba[p * 4 + 2] = w->palette[ci * 3 + 2];
            rgba[p * 4 + 3] = (it->masked && ci == 0) ? 0 : 255;
        }
        TvProcSynthResult res = {0};
        int ok = tv_proc_synth_model_tile(rgba, side, it->resource, it->cell, it->masked, &res);
        free(rgba);
        if (!ok) { w->ok = 0; break; }
        ok = tv_bc7_encode_surface_mips(res.albedo, &w->albedo_out[slot])
          && tv_bc7_encode_surface_normal_mips(res.normal, &w->normal_out[slot])
          && tv_bc7_encode_surface_linear_mips(res.roughness, &w->roughness_out[slot])
          && tv_bc7_encode_surface_linear_mips(res.height, &w->height_out[slot]);
        tv_proc_synth_free(&res);
        if (!ok) { w->ok = 0; break; }
    }
    return w->ok ? 0 : 1;
}

static int build_pending_model_textures(TvModelScene *scene, PendingModelList *list,
                                        SDL_Renderer *renderer, const TvTerrain *terrain)
{
    if (!list->count) return 1;
    if (!tv_gpu_scene_get(renderer) || !tv_gpu_supports_bc7(renderer)) {
        for (size_t i = 0; i < list->count; ++i) {
            PendingModelTex *it = &list->items[i];
            SDL_Texture *tex = tv_texture_indexed(renderer, it->pixels, it->side, it->side,
                                                  terrain->palette, it->masked, 1);
            if (!tex) {
                fprintf(stderr, "Cannot create model texture: %s\n", SDL_GetError());
                return 0;
            }
            if (!register_scene_texture(scene, it->resource, it->masked, tex)) return 0;
        }
        return 1;
    }

    int ai_4x = model_cache_ai;
    int use_proc_models = (ai_4x > 0 && tv_proc_synth_enabled());
    size_t *up_idx = malloc(list->count * sizeof(*up_idx));
    size_t up_count = 0;
    if (!up_idx) return 0;

    for (size_t i = 0; i < list->count; ++i) {
        PendingModelTex *it = &list->items[i];
        it->ai_mode = (use_proc_models && (it->side == 64 || it->side == 256))
                    ? ai_4x : ((it->side == 64) ? ai_4x : 0);
lookup_model:
        it->cell = it->ai_mode >= 2 ? 512 : it->ai_mode == 1 ? 256 : it->side;
        it->mips = tv_bc7_mip_count(it->cell, it->cell);
        it->entry = tv_pool_open(it->resource, it->ai_mode, it->masked ? TV_MASKED : TV_MODEL,
                                 it->pixels, it->side * it->side, terrain->palette, it->cell);
        it->texture = tv_pool_texture(it->entry, renderer);
        if (it->texture) { it->reused = 1; continue; }
        int cached = tv_pool_get(it->entry, 0, &it->albedo_bc7);
        if (!cached && !use_proc_models && it->ai_mode && !tv_ai_scale_level_4x_available()) {
            tv_pool_close(it->entry);
            it->ai_mode = 0;
            goto lookup_model;
        }
        if (!cached) {
            tv_bc7_free(&it->albedo_bc7);
            if (it->ai_mode > 0)
                up_idx[up_count++] = i;
            else {
                it->albedo_surf = indexed_model_surface(it->pixels, it->side,
                                                        terrain->palette, it->masked);
                if (!it->albedo_surf) { free(up_idx); return 0; }
            }
        }
    }

    if (up_count > 0 && use_proc_models) {
        TvBc7Image *alb_out = calloc(up_count, sizeof(*alb_out));
        TvBc7Image *nrm_out = calloc(up_count, sizeof(*nrm_out));
        TvBc7Image *rgh_out = calloc(up_count, sizeof(*rgh_out));
        TvBc7Image *hgt_out = calloc(up_count, sizeof(*hgt_out));
        if (!alb_out || !nrm_out || !rgh_out || !hgt_out) {
            free(alb_out); free(nrm_out); free(rgh_out); free(hgt_out);
            free(up_idx);
            return 0;
        }
        int cpus = SDL_GetNumLogicalCPUCores();
        int nthreads = cpus > 2 ? cpus - 1 : 1;
        if (nthreads > 8) nthreads = 8;
        if ((size_t)nthreads > up_count) nthreads = (int)up_count;
        SDL_AtomicInt next_index;
        SDL_SetAtomicInt(&next_index, 0);
        if (model_progress_fn)
            model_progress_fn("SYNTHESIZING MODEL TEXTURES", 0, (int)up_count,
                              model_progress_userdata);
        ProcModelBatchWorker workers[8];
        SDL_Thread *threads[8] = {0};
        for (int t = 0; t < nthreads; ++t) {
            workers[t] = (ProcModelBatchWorker){
                .items = list->items,
                .up_idx = up_idx,
                .up_count = up_count,
                .palette = terrain->palette,
                .next_index = &next_index,
                .albedo_out = alb_out,
                .normal_out = nrm_out,
                .roughness_out = rgh_out,
                .height_out = hgt_out,
                .ok = 0
            };
            if (t > 0) threads[t] = SDL_CreateThread(proc_model_batch_worker, "proc_model", &workers[t]);
        }
        proc_model_batch_worker(&workers[0]);
        int all_ok = workers[0].ok;
        for (int t = 1; t < nthreads; ++t) {
            if (threads[t]) {
                SDL_WaitThread(threads[t], NULL);
                if (!workers[t].ok) all_ok = 0;
            }
        }
        if (model_progress_fn)
            model_progress_fn("SYNTHESIZING MODEL TEXTURES", (int)up_count, (int)up_count,
                              model_progress_userdata);
        if (all_ok) {
            for (size_t s = 0; s < up_count; ++s) {
                PendingModelTex *it = &list->items[up_idx[s]];
                it->albedo_bc7 = alb_out[s];
                alb_out[s] = (TvBc7Image){0};
                tv_pool_put(it->entry, 0, &it->albedo_bc7);
                tv_pool_put(it->entry, 1 + TV_AI_PBR_NORMAL, &nrm_out[s]);
                tv_pool_put(it->entry, 1 + TV_AI_PBR_ROUGHNESS, &rgh_out[s]);
                tv_pool_put(it->entry, 1 + TV_AI_PBR_HEIGHT, &hgt_out[s]);
            }
        }
        for (size_t s = 0; s < up_count; ++s) {
            tv_bc7_free(&alb_out[s]);
            tv_bc7_free(&nrm_out[s]);
            tv_bc7_free(&rgh_out[s]);
            tv_bc7_free(&hgt_out[s]);
        }
        free(alb_out); free(nrm_out); free(rgh_out); free(hgt_out);
        if (!all_ok) { free(up_idx); return 0; }
        up_count = 0;
    }

    /* Batch-upscale missing 64x64 model textures in 2D grids on the GPU,
       pipelined with CPU BC7 compression on a worker thread. */
    if (up_count > 0) {
        const int pad = 32;
        const int p1_stride = 64 + pad * 2;
        const int p2_stride = 256 + pad * 2;
        const int ultra = ai_4x >= 2;
        const unsigned max_cols = ultra ? 4u : 6u;
        const unsigned max_rows = 4u;
        const unsigned batch_cap = max_cols * max_rows;
        size_t offset = 0;
        ModelAlbedoEncodeJob jobs[2] = {{0}, {0}};
        int job_idx = 0;
        SDL_Thread *encode_thread = NULL;
        size_t prev_done = 0;
        if (model_progress_fn)
            model_progress_fn("UPSCALING MODEL TEXTURES", 0, (int)up_count,
                              model_progress_userdata);
        while (offset < up_count) {
            unsigned in_batch = batch_cap;
            if ((size_t)in_batch > up_count - offset)
                in_batch = (unsigned)(up_count - offset);
            unsigned cols = in_batch < max_cols ? in_batch : max_cols;
            unsigned rows = (in_batch + cols - 1u) / cols;
            SDL_Surface *grid = SDL_CreateSurface((int)cols * p1_stride, (int)rows * p1_stride,
                                                  SDL_PIXELFORMAT_RGBA32);
            SDL_Surface *upscaled = NULL;
            SDL_Surface *pass2_out = NULL;
            if (grid) {
                int ok = 1;
                for (unsigned c = 0; c < in_batch; ++c) {
                    PendingModelTex *it = &list->items[up_idx[offset + c]];
                    SDL_Surface *raw = indexed_model_surface(it->pixels, it->side,
                                                             terrain->palette, it->masked);
                    if (!raw || !pad_model_surface_into(grid, (int)(c % cols) * p1_stride,
                                                        (int)(c / cols) * p1_stride, raw, pad, 0))
                        ok = 0;
                    SDL_DestroySurface(raw);
                    if (!ok) break;
                }
                if (ok) upscaled = tv_ai_scale_level_4x(grid);
                SDL_DestroySurface(grid);
            }
            if (ultra && upscaled) {
                SDL_Surface *p2_grid = SDL_CreateSurface((int)cols * p2_stride,
                                                         (int)rows * p2_stride,
                                                         SDL_PIXELFORMAT_RGBA32);
                SDL_Surface *p1_tile = SDL_CreateSurface(256, 256, SDL_PIXELFORMAT_RGBA32);
                if (p2_grid && p1_tile) {
                    SDL_SetSurfaceBlendMode(upscaled, SDL_BLENDMODE_NONE);
                    for (unsigned c = 0; c < in_batch; ++c) {
                        int col = (int)(c % cols), row = (int)(c / cols);
                        SDL_Rect src = {(col * p1_stride + pad) * 4, (row * p1_stride + pad) * 4, 256, 256};
                        SDL_Rect dst = {0, 0, 256, 256};
                        if (SDL_BlitSurface(upscaled, &src, p1_tile, &dst))
                            pad_model_surface_into(p2_grid, col * p2_stride, row * p2_stride,
                                                   p1_tile, pad, 0);
                    }
                    pass2_out = tv_ai_scale_level_4x(p2_grid);
                }
                SDL_DestroySurface(p1_tile);
                SDL_DestroySurface(p2_grid);
            }
            if (encode_thread) {
                SDL_WaitThread(encode_thread, NULL);
                encode_thread = NULL;
                ModelAlbedoEncodeJob *prev = &jobs[job_idx ^ 1];
                if (!prev->ok) {
                    SDL_DestroySurface(pass2_out);
                    SDL_DestroySurface(upscaled);
                    free(up_idx);
                    return 0;
                }
                if (model_progress_fn)
                    model_progress_fn("UPSCALING MODEL TEXTURES", (int)prev_done, (int)up_count,
                                      model_progress_userdata);
            }
            ModelAlbedoEncodeJob *curr = &jobs[job_idx];
            *curr = (ModelAlbedoEncodeJob){
                .list = list,
                .up_idx = up_idx,
                .offset = offset,
                .in_batch = in_batch,
                .cols = cols,
                .pad = pad,
                .p1_stride = p1_stride,
                .p2_stride = p2_stride,
                .ultra = ultra,
                .palette = terrain->palette,
                .upscaled = upscaled,
                .pass2_out = pass2_out,
                .ok = 0
            };
            prev_done = offset + in_batch;
            encode_thread = SDL_CreateThread(model_albedo_encode_worker, "model_alb_bc7", curr);
            if (!encode_thread) {
                model_albedo_encode_worker(curr);
                if (!curr->ok) {
                    free(up_idx);
                    return 0;
                }
                if (model_progress_fn)
                    model_progress_fn("UPSCALING MODEL TEXTURES", (int)prev_done, (int)up_count,
                                      model_progress_userdata);
            }
            job_idx ^= 1;
            offset += in_batch;
        }
        if (encode_thread) {
            SDL_WaitThread(encode_thread, NULL);
            ModelAlbedoEncodeJob *last = &jobs[job_idx ^ 1];
            if (!last->ok) {
                free(up_idx);
                return 0;
            }
            if (model_progress_fn)
                model_progress_fn("UPSCALING MODEL TEXTURES", (int)prev_done, (int)up_count,
                                  model_progress_userdata);
        }
    }
    free(up_idx);

    for (size_t i = 0; i < list->count; ++i) {
        PendingModelTex *it = &list->items[i];
        if (it->reused) continue;
        if (!it->albedo_bc7.blocks) {
            if (model_progress_fn)
                model_progress_fn("ENCODING MODEL TEXTURES", (int)(i + 1), (int)list->count,
                                  model_progress_userdata);
            if (!it->albedo_surf || !tv_bc7_encode_surface_mips(it->albedo_surf, &it->albedo_bc7))
                return 0;
            tv_pool_put(it->entry, 0, &it->albedo_bc7);
        }
        it->texture = tv_gpu_sdl_texture_from_bc7(renderer, it->cell, it->cell, it->mips,
                                                   it->albedo_bc7.blocks, it->albedo_bc7.size);
        if (it->texture) {
            if (!SDL_SetTextureScaleMode(it->texture, SDL_SCALEMODE_NEAREST)
                || !SDL_SetTextureBlendMode(it->texture, it->masked ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE)) {
                SDL_DestroyTexture(it->texture);
                it->texture = NULL;
            }
        }
        if (!it->texture && tv_pool_reject_upload(it->entry)) {
            it->texture = build_model_texture(renderer, it->resource, it->ai_mode, it->pixels,
                                               it->side, terrain->palette, it->masked);
            it->reused = it->texture != NULL;
        }
        if (!it->texture) {
            it->texture = tv_texture_indexed(renderer, it->pixels, it->side, it->side,
                                             terrain->palette, it->masked, 1);
            if (!it->texture) {
                fprintf(stderr, "Cannot create model texture: %s\n", SDL_GetError());
                return 0;
            }
        }
    }

    const char *pbr_env = getenv("TV_AI_PBR");
    if (!(pbr_env && !strcmp(pbr_env, "0"))) {
        static const char *const kModelPbrStageNames[TV_AI_PBR_COUNT] = {
            "GENERATING MODEL NORMAL MAPS",
            "GENERATING MODEL ROUGHNESS MAPS",
            "GENERATING MODEL HEIGHT MAPS"
        };
        size_t *miss = malloc(list->count * sizeof(*miss));
        if (!miss) return 0;
        for (int map = 0; map < TV_AI_PBR_COUNT; ++map) {
            size_t miss_count = 0;
            for (size_t i = 0; i < list->count; ++i) {
                PendingModelTex *it = &list->items[i];
                TvBc7Image img = {0};
                if (it->reused) continue;
                if (tv_pool_get(it->entry, 1 + map, &img)) {
                    SDL_GPUDevice *dev = NULL;
                    it->pbr_tex[map] = tv_gpu_texture_from_bc7_2d(renderer, it->cell, it->cell,
                                                                  it->mips, img.blocks, img.size, &dev);
                    if (dev) it->pbr_dev = dev;
                    tv_bc7_free(&img);
                } else {
                    tv_bc7_free(&img);
                    if (tv_ai_pbr_available((TvAiPbrMap)map))
                        miss[miss_count++] = i;
                }
            }
            if (miss_count > 0) {
                size_t pbr_done = 0;
                if (model_progress_fn)
                    model_progress_fn(kModelPbrStageNames[map], 0, (int)miss_count,
                                      model_progress_userdata);
                /* Group misses by cell size so each 2D grid has uniform cell dimensions. */
                for (size_t start = 0; start < miss_count; ++start) {
                    if (miss[start] == SIZE_MAX) continue;
                    int cell = list->items[miss[start]].cell;
                    size_t group_count = 0;
                    for (size_t j = start; j < miss_count; ++j)
                        if (miss[j] != SIZE_MAX && list->items[miss[j]].cell == cell)
                            ++group_count;
                    size_t *group = malloc(group_count * sizeof(*group));
                    if (!group) break;
                    size_t gi = 0;
                    for (size_t j = start; j < miss_count; ++j) {
                        if (miss[j] != SIZE_MAX && list->items[miss[j]].cell == cell) {
                            group[gi++] = miss[j];
                            miss[j] = SIZE_MAX;
                        }
                    }
                    const int pad = 32;
                    const int stride = cell + pad * 2;
                    unsigned max_cols = (unsigned)(TV_AI_MAX_INPUT_SIDE / stride);
                    if (max_cols < 1) max_cols = 1;
                    if (max_cols > 6) max_cols = 6;
                    unsigned max_rows = max_cols > 4 ? 4 : max_cols;
                    unsigned batch_cap = max_cols * max_rows;
                    if (batch_cap > 24) batch_cap = 24;
                    size_t offset = 0;
                    ModelPbrEncodeJob jobs[2] = {{0}, {0}};
                    int job_idx = 0;
                    SDL_Thread *encode_thread = NULL;
                    while (offset < group_count) {
                        unsigned in_batch = batch_cap;
                        if ((size_t)in_batch > group_count - offset)
                            in_batch = (unsigned)(group_count - offset);
                        unsigned cols = in_batch < max_cols ? in_batch : max_cols;
                        unsigned rows = (in_batch + cols - 1u) / cols;
                        SDL_Surface *grid = SDL_CreateSurface((int)cols * stride,
                                                              (int)rows * stride,
                                                              SDL_PIXELFORMAT_RGBA32);
                        SDL_Surface *gen = NULL;
                        if (grid) {
                            int ok = 1;
                            for (unsigned c = 0; c < in_batch; ++c) {
                                PendingModelTex *it = &list->items[group[offset + c]];
                                if (!it->albedo_surf)
                                    it->albedo_surf = tv_bc7_decode_surface(&it->albedo_bc7);
                                if (!it->albedo_surf
                                    || !pad_model_surface_into(grid, (int)(c % cols) * stride,
                                                               (int)(c / cols) * stride,
                                                               it->albedo_surf, pad, it->masked)) {
                                    ok = 0;
                                    break;
                                }
                            }
                            if (ok) gen = tv_ai_pbr_generate(grid, (TvAiPbrMap)map);
                            SDL_DestroySurface(grid);
                        }
                        if (encode_thread) {
                            SDL_WaitThread(encode_thread, NULL);
                            encode_thread = NULL;
                            ModelPbrEncodeJob *prev = &jobs[job_idx ^ 1];
                            finish_pbr_encode_job(prev, renderer);
                            pbr_done += prev->in_batch;
                            if (model_progress_fn)
                                model_progress_fn(kModelPbrStageNames[map], (int)pbr_done,
                                                  (int)miss_count, model_progress_userdata);
                        }
                        if (gen) {
                            int scale = gen->w / ((int)cols * stride);
                            if (scale < 1) scale = 1;
                            ModelPbrEncodeJob *curr = &jobs[job_idx];
                            memset(curr, 0, sizeof(*curr));
                            curr->list = list;
                            curr->group = group;
                            curr->offset = offset;
                            curr->in_batch = in_batch;
                            curr->cols = cols;
                            curr->cell = cell;
                            curr->pad = pad;
                            curr->stride = stride;
                            curr->scale = scale;
                            curr->map = (TvAiPbrMap)map;
                            curr->gen = gen;
                            encode_thread = SDL_CreateThread(model_pbr_encode_worker,
                                                             "model_pbr_bc7", curr);
                            if (!encode_thread) {
                                model_pbr_encode_worker(curr);
                                finish_pbr_encode_job(curr, renderer);
                                pbr_done += in_batch;
                                if (model_progress_fn)
                                    model_progress_fn(kModelPbrStageNames[map], (int)pbr_done,
                                                      (int)miss_count, model_progress_userdata);
                            } else {
                                job_idx ^= 1;
                            }
                        } else {
                            pbr_done += in_batch;
                            if (model_progress_fn)
                                model_progress_fn(kModelPbrStageNames[map], (int)pbr_done,
                                                  (int)miss_count, model_progress_userdata);
                        }
                        offset += in_batch;
                    }
                    if (encode_thread) {
                        SDL_WaitThread(encode_thread, NULL);
                        ModelPbrEncodeJob *last = &jobs[job_idx ^ 1];
                        finish_pbr_encode_job(last, renderer);
                        pbr_done += last->in_batch;
                        if (model_progress_fn)
                            model_progress_fn(kModelPbrStageNames[map], (int)pbr_done,
                                              (int)miss_count, model_progress_userdata);
                    }
                    free(group);
                }
            }
        }
        free(miss);
        for (size_t i = 0; i < list->count; ++i) {
            PendingModelTex *it = &list->items[i];
            if (it->pbr_dev && (it->pbr_tex[0] || it->pbr_tex[1] || it->pbr_tex[2])) {
                tv_gpu_texture_attach_pbr(it->texture, it->pbr_dev,
                                          it->pbr_tex[0], it->pbr_tex[1], it->pbr_tex[2]);
                if (it->pbr_tex[0] && it->pbr_tex[1] && it->pbr_tex[2])
                    tv_pool_register(it->entry, renderer, it->texture);
                it->pbr_tex[0] = it->pbr_tex[1] = it->pbr_tex[2] = NULL;
            }
        }
    }

    for (size_t i = 0; i < list->count; ++i) {
        PendingModelTex *it = &list->items[i];
        if (!register_scene_texture(scene, it->resource, it->masked, it->texture))
            return 0;
        it->registered = 1;
    }
    return 1;
}

static int preload_model_textures(TvModelScene *scene, const char *path, const TvPod *pod,
                                  SDL_Renderer *renderer, const TvTerrain *terrain,
                                  const TvModel *model)
{
    int key, count = model->key_count ? model->key_count : 1;
    for (key = 0; key < count; ++key) {
        const TvModel *part = key ? &model->keys[key - 1] : model;
        size_t j;
        for (j = 0; j < part->face_count; ++j) {
            const TvModelFace *face = &part->faces[j];
            if (!face->textured) continue;
            if (face->animation > 0 && (size_t)face->animation <= part->animation_count) {
                const TvModelAnimation *anim = &part->animations[face->animation - 1];
                size_t f;
                for (f = 0; f < anim->frame_count; ++f)
                    if (!get_texture(scene, path, pod, renderer, terrain, anim->frames[f], face->masked))
                        return 0;
            } else if (!get_texture(scene, path, pod, renderer, terrain, face->texture, face->masked)) {
                return 0;
            }
        }
    }
    return 1;
}

void tv_model_scene_set_time(TvModelScene *scene, double time)
{
    size_t i;
    if (!scene) return;
    scene->animation_time = time;
    if (!scene->morphed) return;
    for (i = 0; i < scene->model_count; ++i)
        if (scene->morphed[i].vertices)
            tv_model_morph_eval(&scene->models[i], time, scene->morphed[i].vertices);
}

void tv_model_scene_set_progress(TvModelProgressFn fn, void *userdata)
{
    model_progress_fn = fn;
    model_progress_userdata = userdata;
}

TvModelScene *tv_model_scene_create(const char *path, SDL_Renderer *renderer,
                                    const TvTerrain *terrain, const TvObjects *objects)
{
    TvPod pod = {0};
    TvModelScene *scene = calloc(1, sizeof(*scene));
    PendingModelList pending = {0};
    size_t i;
    if (!scene) { fprintf(stderr, "Cannot allocate model scene\n"); return NULL; }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open model archive: %s\n", path);
        goto fail;
    }
    scene->model_count = objects->definition_count;
    scene->models = calloc(scene->model_count, sizeof(*scene->models));
    scene->morphed = calloc(scene->model_count, sizeof(*scene->morphed));
    scene->wrecks = calloc(scene->model_count, sizeof(*scene->wrecks));
    scene->radii = calloc(scene->model_count, sizeof(*scene->radii));
    scene->wreck_radii = calloc(scene->model_count, sizeof(*scene->wreck_radii));
    if (scene->model_count && (!scene->models || !scene->morphed || !scene->wrecks
                               || !scene->radii || !scene->wreck_radii)) {
        fprintf(stderr, "Cannot allocate model list\n");
        goto fail;
    }
    for (i = 0; i < scene->model_count; ++i) {
        TvModel *model = &scene->models[i];
        size_t used;
        if (model_progress_fn)
            model_progress_fn("LOADING 3D MODELS", (int)(i + 1), (int)scene->model_count,
                              model_progress_userdata);
        if (!model_load_all) {
            for (used = 0; used < objects->object_count; ++used)
                if ((size_t)objects->objects[used].definition == i) break;
            if (used == objects->object_count) continue;
        }
        if (!tv_model_load(path, &pod, objects->definitions[i].model, model)) goto fail;
        scene->radii[i] = model_radius(model);
        model->object_logic = objects->definitions[i].logic;
        if (model->key_count > 1 && model->key_ticks > 0 && model->vertex_count) {
            TvModel *pose = &scene->morphed[i];
            pose->vertices = malloc(model->vertex_count * sizeof(*pose->vertices));
            if (!pose->vertices) {
                fprintf(stderr, "Cannot allocate morph vertex buffer\n");
                goto fail;
            }
            pose->scale = model->scale;
            pose->object_logic = model->object_logic;
            pose->vertex_count = model->vertex_count;
            pose->faces = model->faces;
            pose->face_count = model->face_count;
            pose->animations = model->animations;
            pose->animation_count = model->animation_count;
            tv_model_morph_eval(model, scene->animation_time, pose->vertices);
            for (int k = 1; k < model->key_count; ++k)
                scene->radii[i] = fmax(scene->radii[i], model_radius(&model->keys[k - 1]));
        }
        if (!collect_model_textures(scene, &pending, path, &pod, model)) goto fail;
        if (objects->definitions[i].logic == 9) {
            TvModel *wreck = &scene->wrecks[i];
            if (!tv_model_load(path, &pod, objects->definitions[i].destroyed_model, wreck)) goto fail;
            scene->wreck_radii[i] = model_radius(wreck);
            if (!collect_model_textures(scene, &pending, path, &pod, wreck)) goto fail;
        }
    }
    if (!build_pending_model_textures(scene, &pending, renderer, terrain)) goto fail;
    free_pending_model_list(&pending);
    printf("Loaded %zu object models and %zu model textures\n", scene->model_count,
           scene->texture_count);
    tv_pod_free(&pod);
    return scene;
fail:
    free_pending_model_list(&pending);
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
    int ok = 0;
    if (*loaded) return 1;
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open flight model archive: %s\n", path);
        return 0;
    }
    if (!tv_model_load(path, &pod, name, model)) goto done;
    if (!preload_model_textures(scene, path, &pod, renderer, terrain, model)) goto done;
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
    static const char *const shield_frames[4] = {
        "SHEILD0.RAW", "SHEILD1.RAW", "SHEILD2.RAW", "SHEILD3.RAW"
    };
    TvPod pod = {0};
    int ok = load_flight_model(scene, path, renderer, terrain, "SHIP.BIN",
                               &scene->player, &scene->player_loaded);
    if (!ok) return 0;
    scene->player_shield_elapsed = -1.0;
    if (!scene->shield_loaded && tv_pod_read(path, &pod)) {
        int loaded = 1;
        for (int i = 0; i < 4; ++i) {
            char res[33];
            if (!tv_resource_name(res, "ART\\", shield_frames[i]) || !tv_pod_find(&pod, res)
                || !get_texture(scene, path, &pod, renderer, terrain, shield_frames[i], 1)) {
                loaded = 0;
                break;
            }
        }
        scene->shield_loaded = loaded;
        tv_pod_free(&pod);
    }
    return 1;
}

void tv_model_scene_set_player_shield(TvModelScene *scene, double elapsed)
{
    if (scene) scene->player_shield_elapsed = elapsed;
}

typedef struct {
    TvModelScene *scene;
    const TvModel *model;
    const TvTerrain *terrain;
    const TvFlightCamera *camera;
    TvFlightBatch batch;
    double x, y, z, cy, sy, cp, sp, cr, sr;
    TvFlightVertex eye;
} ModelDraw;

static int draw_bsp(const BspNode *node, ModelDraw *draw)
{
    int front;
    if (!node) return 1;
    front = plane_distance(node, draw->eye) >= 0;
    if (!draw_bsp(front ? node->back : node->front, draw)) return 0;
    for (const BspTriangle *triangle = node->triangles; triangle; triangle = triangle->next) {
        const TvModelFace *face = &draw->model->faces[triangle->face];
        TvFlightVertex points[3];
        SDL_Texture *texture = NULL;
        SDL_Color color = {255, 255, 255, 255};
        if (face->textured) {
            const char *tex = tv_model_face_texture(draw->model, face, draw->scene->animation_time);
            texture = lookup_texture(draw->scene, tex, face->masked);
            if (!texture) return 0;
        } else {
            int index = face->color < 0 ? (int)(-(int64_t)face->color & 255) : 16;
            color.r = draw->terrain->palette[index * 3];
            color.g = draw->terrain->palette[index * 3 + 1];
            color.b = draw->terrain->palette[index * 3 + 2];
        }
        for (size_t k = 0; k < 3; ++k) {
            TvFlightVertex p = triangle->vertices[k];
            double rx = p.x * draw->cr - p.y * draw->sr, ry = p.x * draw->sr + p.y * draw->cr;
            double y = ry * draw->cp + p.z * draw->sp, z = p.z * draw->cp - ry * draw->sp;
            points[k] = (TvFlightVertex){draw->x + rx * draw->cy + z * draw->sy, draw->y + y,
                draw->z - rx * draw->sy + z * draw->cy, p.u, p.v};
        }
        TvFlightCamera camera = *draw->camera;
        if (face->unlit) camera.light = NULL;
        color = tv_flight_light_color(camera.light, points, color, 0);
        if (!tv_flight_perspective_polygon_batch(&draw->batch, texture, &camera, points, 3, color))
            return 0;
    }
    return draw_bsp(front ? node->front : node->back, draw);
}

typedef struct {
    TvFlightVertex points[3];
    size_t face;
    double dist2;
} MorphTriangle;

static int compare_morph_triangle(const void *a, const void *b)
{
    const MorphTriangle *left = a, *right = b;
    return (left->dist2 < right->dist2) - (left->dist2 > right->dist2);
}

static int draw_morphed_model(ModelDraw *draw)
{
    const TvModel *model = draw->model;
    double inv = 1.0 / (model->scale * 16.0);
    size_t j, k, tri_count = 0, cap = 0;
    MorphTriangle *tris = NULL;
    if (!draw->camera->gpu) {
        for (j = 0; j < model->face_count; ++j)
            if (model->faces[j].corner_count >= 3)
                cap += model->faces[j].corner_count - 2;
        if (cap && !(tris = malloc(cap * sizeof(*tris)))) {
            fprintf(stderr, "Cannot allocate morph triangle sort buffer\n");
            return 0;
        }
    }
    const char *cached_tex_name = NULL;
    int cached_masked = -1;
    SDL_Texture *cached_texture = NULL;
    for (j = 0; j < model->face_count; ++j) {
        const TvModelFace *face = &model->faces[j];
        TvFlightVertex corners[8];
        SDL_Texture *texture = NULL;
        SDL_Color color = {255, 255, 255, 255};
        if (face->corner_count < 3) continue;
        if (draw->camera->gpu) {
            if (face->textured) {
                const char *tex = tv_model_face_texture(model, face, draw->scene->animation_time);
                if (cached_tex_name && cached_masked == face->masked
                    && strcmp(cached_tex_name, tex) == 0) {
                    texture = cached_texture;
                } else {
                    texture = lookup_texture(draw->scene, tex, face->masked);
                    if (!texture) return 0;
                    cached_tex_name = tex;
                    cached_masked = face->masked;
                    cached_texture = texture;
                }
            } else {
                int index = face->color < 0 ? (int)(-(int64_t)face->color & 255) : 16;
                color.r = draw->terrain->palette[index * 3];
                color.g = draw->terrain->palette[index * 3 + 1];
                color.b = draw->terrain->palette[index * 3 + 2];
            }
        }
        for (k = 0; k < face->corner_count; ++k) {
            const TvModelVertex *v = &model->vertices[face->corners[k].vertex];
            double px = v->x * inv, py = v->y * inv, pz = v->z * inv;
            double rx = px * draw->cr - py * draw->sr, ry = px * draw->sr + py * draw->cr;
            double y = ry * draw->cp + pz * draw->sp, z = pz * draw->cp - ry * draw->sp;
            corners[k] = (TvFlightVertex){
                draw->x + rx * draw->cy + z * draw->sy,
                draw->y + y,
                draw->z - rx * draw->sy + z * draw->cy,
                face->corners[k].u / 16777216.0f,
                face->corners[k].v / 16777216.0f
            };
        }
        for (k = 1; k + 1 < face->corner_count; ++k) {
            TvFlightVertex pts[3] = {corners[0], corners[k], corners[k + 1]};
            if (draw->camera->gpu) {
                TvFlightCamera camera = *draw->camera;
                SDL_Color lit;
                if (face->unlit) camera.light = NULL;
                lit = tv_flight_light_color(camera.light, pts, color, 0);
                if (!tv_flight_perspective_polygon_batch(&draw->batch, texture, &camera, pts, 3, lit))
                    return 0;
            } else {
                double cx = (pts[0].x + pts[1].x + pts[2].x) / 3.0 - draw->camera->x;
                double cy = (pts[0].y + pts[1].y + pts[2].y) / 3.0 - draw->camera->y;
                double cz = (pts[0].z + pts[1].z + pts[2].z) / 3.0 - draw->camera->z;
                tris[tri_count++] = (MorphTriangle){
                    .points = {pts[0], pts[1], pts[2]},
                    .face = j,
                    .dist2 = cx * cx + cy * cy + cz * cz
                };
            }
        }
    }
    if (tris) {
        qsort(tris, tri_count, sizeof(*tris), compare_morph_triangle);
        for (j = 0; j < tri_count; ++j) {
            const TvModelFace *face = &model->faces[tris[j].face];
            SDL_Texture *texture = NULL;
            SDL_Color color = {255, 255, 255, 255};
            TvFlightCamera camera = *draw->camera;
            if (face->textured) {
                const char *tex = tv_model_face_texture(model, face, draw->scene->animation_time);
                texture = lookup_texture(draw->scene, tex, face->masked);
                if (!texture) { free(tris); return 0; }
            } else {
                int index = face->color < 0 ? (int)(-(int64_t)face->color & 255) : 16;
                color.r = draw->terrain->palette[index * 3];
                color.g = draw->terrain->palette[index * 3 + 1];
                color.b = draw->terrain->palette[index * 3 + 2];
            }
            if (face->unlit) camera.light = NULL;
            color = tv_flight_light_color(camera.light, tris[j].points, color, 0);
            if (!tv_flight_perspective_polygon_batch(&draw->batch, texture, &camera,
                                                     tris[j].points, 3, color)) {
                free(tris);
                return 0;
            }
        }
        free(tris);
    }
    return 1;
}

static int draw_flight_model(TvModelScene *scene, SDL_Renderer *renderer,
                             const TvTerrain *terrain, const TvModel *model, int is_morphed,
                             const TvFlightCamera *camera, double x, double h, double z,
                             double angle, double pitch, double roll)
{
    ModelDraw draw = {.scene = scene, .model = model, .terrain = terrain, .camera = camera,
        .batch = {.renderer = renderer}, .x = x, .y = h, .z = z, .cy = cos(angle), .sy = sin(angle),
        .cp = cos(pitch), .sp = sin(pitch), .cr = cos(roll), .sr = sin(roll)};
    double dx = camera->x - x, dy = camera->y - h, dz = camera->z - z;
    double rx = dx * draw.cy - dz * draw.sy, rz = dx * draw.sy + dz * draw.cy;
    double ry = dy * draw.cp - rz * draw.sp;
    draw.eye = (TvFlightVertex){rx * draw.cr + ry * draw.sr, ry * draw.cr - rx * draw.sr,
        dy * draw.sp + rz * draw.cp, 0, 0};
    if (is_morphed || camera->gpu) {
        if (!is_morphed) {
            model = tv_model_morph_key(model, scene->animation_time);
            draw.model = model;
        }
        return draw_morphed_model(&draw) && tv_flight_batch_flush(&draw.batch);
    }
    model = tv_model_morph_key(model, scene->animation_time);
    draw.model = model;
    ModelBsp *geometry = model_geometry(scene, model);
    if (!geometry) return 0;
    return draw_bsp(geometry->root, &draw) && tv_flight_batch_flush(&draw.batch);
}

int tv_model_scene_load_briefing(TvModelScene *scene, const char *path, const char *texture_path, SDL_Renderer *renderer,
                                 const TvTerrain *terrain, const char *name, const char *texture)
{
    TvPod pod = {0}, texture_pod = {0};
    ModelBsp **geometry = &scene->geometry;
    size_t i;
    int ok = 0;
    while (*geometry && (*geometry)->model != &scene->briefing) geometry = &(*geometry)->next;
    if (*geometry) {
        ModelBsp *old = *geometry;
        *geometry = old->next;
        bsp_free(old->root);
        free(old);
    }
    tv_model_free(&scene->briefing);
    char resource[33];
    if (!tv_pod_read(path, &pod) || !tv_pod_read(texture_path, &texture_pod)
        || !tv_resource_name(resource, "MODELS\\", name)) {
        fprintf(stderr, "Cannot load briefing archives: %s\n", name); goto done;
    }
    const TvPod *model_pod = tv_pod_find(&pod, resource) ? &pod : &texture_pod;
    const char *model_path = model_pod == &pod ? path : texture_path;
    if (!tv_model_load(model_path, model_pod, name, &scene->briefing)) {
        fprintf(stderr, "Cannot load briefing model: %s\n", name); goto done;
    }
    /* Replace globe.bin's split-hemisphere UVs with seamless spherical UVs
       (mirrored longitude |atan2|/pi stays in [0, 1] with zero vertical or
       equator seam even under CLAMP_TO_EDGE sampling). */
    if (SDL_strcasecmp(name, "globe.bin") == 0) {
        const double pi = 3.14159265358979323846;
        for (i = 0; i < scene->briefing.face_count; ++i) {
            TvModelFace *face = &scene->briefing.faces[i];
            if (!face->textured || face->corner_count == 0) continue;
            for (size_t k = 0; k < face->corner_count; ++k) {
                const TvModelVertex *v = &scene->briefing.vertices[face->corners[k].vertex];
                double r = sqrt((double)v->x * v->x + (double)v->y * v->y + (double)v->z * v->z);
                double ny = r > 1e-6 ? (double)v->y / r : 0.0;
                double u, tv;
                if (ny < -1.0) ny = -1.0;
                if (ny > 1.0) ny = 1.0;
                u = fabs(atan2((double)v->x, (double)v->z)) / pi;
                tv = 0.5 - asin(ny) / pi;
                face->corners[k].u = (int32_t)llround(u * 16777216.0);
                face->corners[k].v = (int32_t)llround(tv * 16777216.0);
            }
        }
    }
    for (i = 0; i < scene->briefing.face_count; ++i) {
        TvModelFace *face = &scene->briefing.faces[i];
        if (!face->textured) continue;
        if (face->animation > 0 && (size_t)face->animation <= scene->briefing.animation_count) {
            const TvModelAnimation *anim = &scene->briefing.animations[face->animation - 1];
            for (size_t f = 0; f < anim->frame_count; ++f) {
                if (!tv_resource_name(resource, "ART\\", anim->frames[f])) goto done;
                const TvPod *source = tv_pod_find(&texture_pod, resource) ? &texture_pod : &pod;
                const char *source_path = source == &texture_pod ? texture_path : path;
                if (!get_texture(scene, source_path, source, renderer, terrain, anim->frames[f], face->masked))
                    goto done;
            }
            continue;
        }
        if (!face->texture[0]) {
            if (strlen(texture) >= sizeof(face->texture)) {
                fprintf(stderr, "Briefing texture name is too long\n"); goto done;
            }
            strcpy(face->texture, texture);
        }
        if (!tv_resource_name(resource, "ART\\", face->texture)) goto done;
        const TvPod *source = tv_pod_find(&texture_pod, resource) ? &texture_pod : &pod;
        const char *source_path = source == &texture_pod ? texture_path : path;
        if (!get_texture(scene, source_path, source, renderer, terrain, face->texture, face->masked)) goto done;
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
    /* Fill more of the BRIEF.RAW upper monitor, matching the large rotating
       planet in the original mission briefing screen. */
    TvFlightCamera eye = {.x = -1.7 * radius * sin(yaw), .z = -1.7 * radius * cos(yaw),
        .yaw = yaw, .width = width, .height = height, .near_clip = .002};
    if (!scene->briefing.vertex_count) {
        fprintf(stderr, "Briefing model has not been loaded\n");
        return 0;
    }
    return draw_flight_model(scene, renderer, terrain, &scene->briefing, 0, &eye, 0, 0, 0, 0, 0, 0);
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
    return draw_flight_model(scene, renderer, terrain, &scene->departure, 0, camera,
        camera->x + nearest_delta(x - camera->x), tv_terrain_height(terrain, x, z),
        camera->z + nearest_delta(z - camera->z), 0, 0, 0);
}

int tv_model_scene_draw_player(TvModelScene *scene, SDL_Renderer *renderer,
                               const TvTerrain *terrain, const TvFlightCamera *player,
                               const TvFlightCamera *camera)
{
    static const char *const shield_frames[4] = {
        "SHEILD0.RAW", "SHEILD1.RAW", "SHEILD2.RAW", "SHEILD3.RAW"
    };
    double sx, sy, sz;
    if (!scene->player_loaded) {
        fprintf(stderr, "Player model has not been loaded\n");
        return 0;
    }
    sx = camera->x + nearest_delta(player->x - camera->x);
    sy = player->y;
    sz = camera->z + nearest_delta(player->z - camera->z);
    if (!draw_flight_model(scene, renderer, terrain, &scene->player, 0, camera,
                           sx, sy, sz, player->yaw, player->pitch, player->roll))
        return 0;
    /* Original 3rd-person shield hit ripple (GAME.EXE 0x12dd0: SHEILD0..3.RAW
       at 16 fps = 0.25s total). */
    if (scene->shield_loaded && scene->player_shield_elapsed >= 0.0
        && scene->player_shield_elapsed < 0.25) {
        int frame = (int)(scene->player_shield_elapsed * 16.0);
        SDL_Texture *tex;
        if (frame < 0) frame = 0;
        if (frame > 3) frame = 3;
        tex = lookup_texture(scene, shield_frames[frame], 1);
        if (tex) {
            double cy = cos(camera->yaw), sya = sin(camera->yaw);
            double cp = cos(camera->pitch), sp = sin(camera->pitch);
            double r = 0.08;
            double rx = cy * r, rz = -sya * r;
            double ux = -sya * sp * r, uy = cp * r, uz = -cy * sp * r;
            /* Offset slightly toward camera so the ripple surrounds the ship. */
            double fx = sx - sya * cp * 0.03, fy = sy - sp * 0.03, fz = sz - cy * cp * 0.03;
            TvFlightVertex c[4] = {
                {fx - rx + ux, fy + uy, fz - rz + uz, 0, 0},
                {fx + rx + ux, fy + uy, fz + rz + uz, 1, 0},
                {fx + rx - ux, fy - uy, fz + rz - uz, 1, 1},
                {fx - rx - ux, fy - uy, fz - rz - uz, 0, 1}
            };
            TvFlightVertex t0[3] = {c[0], c[1], c[2]};
            TvFlightVertex t1[3] = {c[0], c[2], c[3]};
            TvFlightBatch batch = {.renderer = renderer};
            TvFlightCamera unlit = *camera;
            SDL_Color white = {255, 255, 255, 255};
            unlit.light = NULL;
            if (!tv_flight_perspective_polygon_batch(&batch, tex, &unlit, t0, 3, white)
                || !tv_flight_perspective_polygon_batch(&batch, tex, &unlit, t1, 3, white)
                || !tv_flight_batch_flush(&batch))
                return 0;
        }
    }
    return 1;
}

int tv_model_scene_draw_player_shadow(const TvModelScene *scene,
                                      const TvFlightCamera *player,
                                      const TvFlightCamera *camera,
                                      const float sun_world[3], double scale)
{
    if (!scene || !scene->player_loaded || !player || !camera || !camera->gpu) return 1;
    const TvModel *model = &scene->player;
    if (model->scale <= 0 || scale <= 0.0) return 1;

    /* Offset along -sun_world so the projected orthographic ground shadow lands at
       the exact same world spot while sitting strictly behind the visible 3rd-person
       ship from the sun's perspective (zero false self-shadowing). */
    const double sun_off = 0.16;
    double sx = camera->x + nearest_delta(player->x - camera->x) - (double)sun_world[0] * sun_off;
    double sy = player->y - (double)sun_world[1] * sun_off;
    double sz = camera->z + nearest_delta(player->z - camera->z) - (double)sun_world[2] * sun_off;

    double cy = cos(player->yaw), sy_a = sin(player->yaw);
    double cp = cos(player->pitch), sp = sin(player->pitch);
    double cr = cos(player->roll), sr = sin(player->roll);

    double cam_cy = cos(camera->yaw), cam_sy = sin(camera->yaw);
    double cam_cp = cos(camera->pitch), cam_sp = sin(camera->pitch);
    double cam_cr = cos(camera->roll), cam_sr = sin(camera->roll);

    double inv = scale / (model->scale * 16.0);
    for (size_t j = 0; j < model->face_count; ++j) {
        const TvModelFace *face = &model->faces[j];
        TvGpuVertex verts[8];
        if (face->corner_count < 3 || face->corner_count > 8) continue;
        for (size_t k = 0; k < face->corner_count; ++k) {
            const TvModelVertex *mv = &model->vertices[face->corners[k].vertex];
            double px = mv->x * inv, py = mv->y * inv, pz = mv->z * inv;
            double rx = px * cr - py * sr, ry = px * sr + py * cr;
            double wy = ry * cp + pz * sp, wz = pz * cp - ry * sp;
            double dx = (sx + rx * cy + wz * sy_a) - camera->x;
            double dy = (sy + wy) - camera->y;
            double dz = (sz - rx * sy_a + wz * cy) - camera->z;
            double fwd = dx * cam_sy + dz * cam_cy;
            double rgt = dx * cam_cy - dz * cam_sy;
            double up  = dy * cam_cp - fwd * cam_sp;
            verts[k] = (TvGpuVertex){
                .position = {0.f, 0.f, 0.f, 1.f},
                .uv = {0.f, 0.f, 0.f},
                .color = {1.f, 1.f, 1.f, 1.f},
                .depth_plane = {0.f, 0.f, 0.f},
                .view_position = {
                    (float)(rgt * cam_cr + up * cam_sr),
                    (float)(up * cam_cr - rgt * cam_sr),
                    (float)(dy * cam_sp + fwd * cam_cp),
                    1.0f
                }
            };
        }
        if (!tv_gpu_scene_shadow_polygon(camera->gpu, NULL, verts, face->corner_count))
            return 0;
    }
    return 1;
}

int tv_model_scene_load_projectiles(TvModelScene *scene, const char *path, SDL_Renderer *renderer,
                                    const TvTerrain *terrain, const char *const *names, size_t count)
{
    TvPod pod = {0};
    size_t i;
    int ok = 0;
    if (!names || !count || scene->projectiles) {
        fprintf(stderr, "Invalid or duplicate projectile model load\n");
        return 0;
    }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open projectile model archive: %s\n", path);
        return 0;
    }
    scene->projectiles = calloc(count, sizeof(*scene->projectiles));
    if (!scene->projectiles) {
        fprintf(stderr, "Cannot allocate projectile models\n");
        goto done;
    }
    for (i = 0; i < count; ++i) {
        TvModel *model = &scene->projectiles[i];
        if (!names[i] || !names[i][0]) {
            fprintf(stderr, "Invalid projectile model name at index %zu\n", i);
            goto done;
        }
        if (!tv_model_load(path, &pod, names[i], model)) goto done;
        if (!preload_model_textures(scene, path, &pod, renderer, terrain, model)) goto done;
    }
    scene->projectile_count = count;
    ok = 1;
done:
    if (!ok && scene->projectiles) {
        for (i = 0; i < count; ++i) tv_model_free(&scene->projectiles[i]);
        free(scene->projectiles);
        scene->projectiles = NULL;
    }
    tv_pod_free(&pod);
    return ok;
}

size_t tv_model_scene_projectile_count(const TvModelScene *scene)
{
    return scene ? scene->projectile_count : 0;
}

int tv_model_scene_draw_projectile(TvModelScene *scene, SDL_Renderer *renderer,
                                   const TvTerrain *terrain, const TvFlightCamera *camera,
                                   size_t index, double x, double y, double z,
                                   double yaw, double pitch, double roll)
{
    if (index >= scene->projectile_count) {
        fprintf(stderr, "Projectile model %zu has not been loaded\n", index);
        return 0;
    }
    return draw_flight_model(scene, renderer, terrain, &scene->projectiles[index], 0,
                             camera, camera->x + nearest_delta(x - camera->x), y,
                             camera->z + nearest_delta(z - camera->z), yaw, pitch, roll);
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
    double pitch = 0, roll = 0;
    if (fighter && fighter->enabled) {
        x = camera->x + nearest_delta(fighter->x - camera->x);
        z = camera->z + nearest_delta(fighter->z - camera->z);
        h = fighter->y;
        angle = fighter->yaw;
        pitch = fighter->pitch;
        roll = fighter->roll;
    }
    return (TvFlightCamera){.x = x, .y = h, .z = z, .yaw = angle, .pitch = pitch, .roll = roll};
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
    int morphed = !obj->destroyed && scene->morphed && scene->morphed[obj->definition].vertices != NULL;
    const TvModel *model = obj->destroyed ? &scene->wrecks[obj->definition]
                         : morphed ? &scene->morphed[obj->definition]
                         : &scene->models[obj->definition];
    TvFlightCamera pose = object_pose(terrain, objects, object_index, camera, fighter);
    return draw_flight_model(scene, renderer, terrain, model, morphed, camera,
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
        const TvModel *model = tv_model_scene_current(scene, obj->definition);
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
                const char *tex = tv_model_face_texture(model, face, scene->animation_time);
                texture = lookup_texture(scene, tex, face->masked);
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
                corners[k].color = (SDL_FColor){color.r / 255.f, color.g / 255.f,
                                                color.b / 255.f, color.a / 255.f};
                corners[k].tex_coord.x = face->corners[k].u / 16777216.0f;
                corners[k].tex_coord.y = face->corners[k].v / 16777216.0f;
            }
            for (k = 1; k + 1 < face->corner_count; ++k) {
                vertices[n++] = corners[0];
                vertices[n++] = corners[k];
                vertices[n++] = corners[k + 1];
            }
            if (!SDL_RenderGeometry(renderer, texture, vertices, n, NULL, 0)) {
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
    while (scene->geometry) {
        ModelBsp *next = scene->geometry->next;
        bsp_free(scene->geometry->root);
        free(scene->geometry);
        scene->geometry = next;
    }
    tv_model_free(&scene->player);
    for (i = 0; i < scene->projectile_count; ++i) tv_model_free(&scene->projectiles[i]);
    free(scene->projectiles);
    tv_model_free(&scene->departure);
    tv_model_free(&scene->briefing);
    if (scene->morphed)
        for (i = 0; i < scene->model_count; ++i) free(scene->morphed[i].vertices);
    if (scene->models)
        for (i = 0; i < scene->model_count; ++i) tv_model_free(&scene->models[i]);
    if (scene->wrecks)
        for (i = 0; i < scene->model_count; ++i) tv_model_free(&scene->wrecks[i]);
    for (i = 0; i < scene->texture_count; ++i) tv_texture_destroy(scene->textures[i].texture);
    free(scene->morphed);
    free(scene->models);
    free(scene->wrecks);
    free(scene->radii);
    free(scene->wreck_radii);
    free(scene->textures);
    free(scene);
}

void tv_warm_models(const TvTerrain *terrain, const TvObjects *objects, TvWarmup *job)
{
    TvPod pod = {0};
    PendingModelList list = {0};
    TvModelScene empty = {0};
    if (!tv_pod_read(job->path, &pod)) return;
    for (size_t i = 0; i < objects->definition_count && tv_warm_next(job); ++i) {
        size_t used = 0;
        while (used < objects->object_count && (size_t)objects->objects[used].definition != i)
            ++used;
        if (used == objects->object_count) continue;
        const char *names[] = {objects->definitions[i].model, objects->definitions[i].destroyed_model};
        int count = objects->definitions[i].logic == 9 ? 2 : 1;
        for (int j = 0; j < count; ++j) {
            TvModel model = {0};
            if (tv_model_load(job->path, &pod, names[j], &model))
                collect_model_textures(&empty, &list, job->path, &pod, &model);
            tv_model_free(&model);
        }
    }
    for (size_t i = 0; i < list.count && tv_warm_next(job); ++i) {
        PendingModelTex *it = &list.items[i];
        build_model_texture(NULL, it->resource, job->preset, it->pixels, it->side,
                            terrain->palette, it->masked);
    }
    free_pending_model_list(&list);
    tv_pod_free(&pod);
}

int tv_warm_model_resource(TvWarmup *job, const TvPod *pod, const char *name,
                           const unsigned char *palette, int masked)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    if (!entry || (entry->size != 4096 && entry->size != 65536)) return 0;
    unsigned char *data = malloc(entry->size);
    if (!data) return 0;
    int ok = tv_pod_read_entry(job->path, entry, data, entry->size);
    if (ok) build_model_texture(NULL, name, job->preset, data, entry->size == 4096 ? 64 : 256,
                                palette, masked);
    free(data);
    return ok;
}
