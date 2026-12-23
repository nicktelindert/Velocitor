#include "model.h"
#include "text_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t read32(const unsigned char *data)
{
    return (uint32_t)data[0] | (uint32_t)data[1] << 8
        | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
}

static int32_t signed32(const unsigned char *data)
{
    uint32_t value = read32(data);
    return value <= INT32_MAX ? (int32_t)value : -1 - (int32_t)(UINT32_MAX - value);
}

static int take(size_t *pos, size_t size, size_t amount)
{
    if (*pos > size || amount > size - *pos) return 0;
    *pos += amount;
    return 1;
}

int tv_model_parse(const unsigned char *data, size_t size, TvModel *model)
{
    size_t pos = 0, i, face_capacity = 0;
    int32_t *slot_uv = NULL;
    uint32_t *slot_colors = NULL;
    unsigned char *slot_uv_set = NULL;
    unsigned char *slot_colors_set = NULL;
    unsigned char *commands = NULL;
    int32_t first, color = 0, animation = 0;
    char texture[17] = {0};
    int ended = 0;
    if (!data || !model) return 0;
    memset(model, 0, sizeof(*model));
    if (size < 20 || read32(data) != 0x14 || read32(data + 8) != 2) goto invalid;
    model->scale = signed32(data + 4);
    first = signed32(data + 12);
    model->vertex_count = read32(data + 16);
    if (model->scale <= 0 || model->vertex_count == 0
        || model->vertex_count > (size - 20) / 12) goto invalid;
    model->vertices = calloc(model->vertex_count, sizeof(*model->vertices));
    slot_uv = calloc(model->vertex_count, 2 * sizeof(*slot_uv));
    slot_uv_set = calloc(model->vertex_count, sizeof(*slot_uv_set));
    slot_colors = calloc(model->vertex_count, sizeof(*slot_colors));
    slot_colors_set = calloc(model->vertex_count, sizeof(*slot_colors_set));
    commands = calloc(size / 4 + 1, 1);
    if (!model->vertices || !slot_uv || !slot_uv_set || !slot_colors || !slot_colors_set || !commands) {
        fprintf(stderr, "Cannot allocate model vertices\n");
        goto fail;
    }
    for (i = 0; i < model->vertex_count; ++i) {
        model->vertices[i].x = signed32(data + 20 + i * 12);
        model->vertices[i].y = signed32(data + 24 + i * 12);
        model->vertices[i].z = signed32(data + 28 + i * 12);
    }
    pos = 20 + model->vertex_count * 12;
    while (take(&pos, size, 4)) {
        commands[(pos - 4) / 4] = 1;
        uint32_t op = read32(data + pos - 4);
        ended = op == 0;
        if (ended) continue;
        if (op == 0x04) {
            int32_t start;
            uint32_t count;
            size_t j;
            if (!take(&pos, size, 8)) goto invalid;
            start = signed32(data + pos - 8);
            count = read32(data + pos - 4);
            if ((int64_t)start - first < 0
                || (uint64_t)((int64_t)start - first) + count > model->vertex_count
                || count > (size - pos) / 8) goto invalid;
            for (j = 0; j < count; ++j) {
                size_t index = (size_t)((int64_t)start - first) + j;
                slot_uv[index * 2] = signed32(data + pos);
                slot_uv[index * 2 + 1] = signed32(data + pos + 4);
                slot_uv_set[index] = 1;
                pos += 8;
            }
        } else if (op == 0x1f) {
            int32_t start;
            uint32_t count;
            size_t j;
            if (!take(&pos, size, 8)) goto invalid;
            start = signed32(data + pos - 8);
            count = read32(data + pos - 4);
            if ((int64_t)start - first < 0
                || (uint64_t)((int64_t)start - first) + count > model->vertex_count
                || count > (size - pos) / 4) goto invalid;
            for (j = 0; j < count; ++j) {
                size_t index = (size_t)((int64_t)start - first) + j;
                slot_colors[index] = read32(data + pos);
                slot_colors_set[index] = 1;
                pos += 4;
            }
        } else if (op == 0x17) {
            if (!take(&pos, size, 8)) goto invalid;
        } else if (op == 0x12 || op == 0x0c) {
            size_t start = pos - 4;
            size_t payload = op == 0x12 ? 4 : 24;
            if (!take(&pos, size, payload)) goto invalid;
            /* Flatten the stored BSP: rendering rebuilds its own ordering from all faces. */
            for (size_t field = op == 0x12 ? 0 : 16; field < payload; field += 4) {
                int64_t destination = (int64_t)start + signed32(data + start + 4 + field);
                if (destination < 20 || destination > (int64_t)size - 4 || destination % 4) goto invalid;
            }
        } else if (op == 0x0d) {
            if (!take(&pos, size, 20)) goto invalid;
            memcpy(texture, data + pos - 16, 16);
            texture[16] = '\0';
            if (!texture[0]) goto invalid;
            animation = 0;
        } else if (op == 0x1d) {
            uint32_t count, delay;
            size_t j;
            TvModelAnimation *grown, *anim;
            if (!take(&pos, size, 24)) goto invalid;
            count = read32(data + pos - 20);
            delay = read32(data + pos - 12);
            if (count == 0 || count > (size - pos) / 32) goto invalid;
            grown = realloc(model->animations, (model->animation_count + 1) * sizeof(*grown));
            if (!grown) {
                fprintf(stderr, "Cannot allocate model texture animation\n");
                goto fail;
            }
            model->animations = grown;
            anim = &model->animations[model->animation_count++];
            *anim = (TvModelAnimation){.frame_delay = delay / 65536.0, .frame_count = count};
            anim->frames = calloc(count, sizeof(*anim->frames));
            if (!anim->frames) {
                fprintf(stderr, "Cannot allocate model texture animation frames\n");
                goto fail;
            }
            for (j = 0; j < count; ++j) {
                memcpy(anim->frames[j], data + pos + j * 32, 16);
                anim->frames[j][16] = '\0';
                if (!anim->frames[j][0]) goto invalid;
            }
            memcpy(texture, anim->frames[0], sizeof(texture));
            animation = (int32_t)model->animation_count;
            if (!take(&pos, size, (size_t)count * 32)) goto invalid;
        } else if (op == 0x0a) {
            if (!take(&pos, size, 4)) goto invalid;
            color = signed32(data + pos - 4);
        } else if (op == 0x18 || op == 0x0e || op == 0x0f || op == 0x19 || op == 0x05
                   || op == 0x11 || op == 0x15 || op == 0x1e || op == 0x06) {
            TvModelFace *face;
            uint32_t count;
            size_t stride = (op == 0x19 || op == 0x05 || op == 0x0f || op == 0x06) ? 4 : 12;
            if (!take(&pos, size, 20)) goto invalid;
            count = read32(data + pos - 20);
            if (count < 3 || count > 8 || count > (size - pos) / stride) goto invalid;
            if (face_capacity == model->face_count) {
                TvModelFace *grown;
                size_t next = face_capacity ? face_capacity * 2 : 64;
                grown = realloc(model->faces, next * sizeof(*model->faces));
                if (!grown) {
                    fprintf(stderr, "Cannot allocate model faces\n");
                    goto fail;
                }
                model->faces = grown;
                face_capacity = next;
            }
            face = &model->faces[model->face_count++];
            memset(face, 0, sizeof(*face));
            face->corner_count = count;
            face->textured = op != 0x19 && op != 0x05 && op != 0x06;
            face->masked = op == 0x0f || op == 0x11;
            face->unlit = op == 0x11;
            face->color = color;
            memcpy(face->texture, texture, sizeof(texture));
            face->animation = face->textured ? animation : 0;
            for (i = 0; i < count; ++i) {
                int64_t index = (int64_t)signed32(data + pos) - first;
                if (index < 0 || (uint64_t)index >= model->vertex_count) goto invalid;
                face->corners[i].vertex = (uint32_t)index;
                if (op == 0x06 && i == 0) {
                    if (!slot_colors_set[index]) goto invalid;
                    face->color = -(int32_t)(256 + (slot_colors[index] & 255));
                }
                if (op == 0x0f) {
                    if (!slot_uv_set[index]) goto invalid;
                    face->corners[i].u = slot_uv[index * 2];
                    face->corners[i].v = slot_uv[index * 2 + 1];
                } else if (face->textured) {
                    face->corners[i].u = signed32(data + pos + 4);
                    face->corners[i].v = signed32(data + pos + 8);
                }
                pos += stride;
            }
        } else {
            fprintf(stderr, "Unsupported model command 0x%x at byte %zu\n", op, pos - 4);
            goto fail;
        }
    }
    if (!ended || pos != size || !model->face_count) goto invalid;
    for (size_t start = 0; start + 4 <= pos; start += 4) {
        if (!commands[start / 4]) continue;
        uint32_t op = read32(data + start);
        if (op != 0x12 && op != 0x0c) continue;
        for (size_t field = op == 0x12 ? 0 : 16; field < (op == 0x12 ? 4u : 24u); field += 4) {
            size_t destination = (size_t)((int64_t)start + signed32(data + start + 4 + field));
            if (!commands[destination / 4]) goto invalid;
        }
    }
    free(slot_uv);
    free(slot_uv_set);
    free(slot_colors);
    free(slot_colors_set);
    free(commands);
    return 1;
invalid:
    fprintf(stderr, "Invalid or truncated model data at byte %zu\n", pos);
fail:
    free(slot_uv);
    free(slot_uv_set);
    free(slot_colors);
    free(slot_colors_set);
    free(commands);
    tv_model_free(model);
    return 0;
}

/* Rescales a morph key to the first key's scale, as the original does before
   blending (FUN_00040f70). */
static void rescale_key(TvModel *key, int32_t scale)
{
    size_t v;
    if (!scale || key->scale == scale) return;
    for (v = 0; v < key->vertex_count; ++v) {
        key->vertices[v].x = (int32_t)((int64_t)key->vertices[v].x * scale / key->scale);
        key->vertices[v].y = (int32_t)((int64_t)key->vertices[v].y * scale / key->scale);
        key->vertices[v].z = (int32_t)((int64_t)key->vertices[v].z * scale / key->scale);
    }
    key->scale = scale;
}

const TvModel *tv_model_morph_key(const TvModel *model, double time)
{
    int key;
    if (!model || !model->key_count || model->key_ticks <= 0) return model;
    key = (int)floor(time / (model->key_ticks / 65536.0)) % model->key_count;
    if (key < 0) key += model->key_count;
    return key ? &model->keys[key - 1] : model;
}

static const TvModel *morph_key_at(const TvModel *model, int index)
{
    return index ? &model->keys[index - 1] : model;
}

int tv_model_morph_eval(const TvModel *model, double time, TvModelVertex *out)
{
    double period, pos, t, t2, t3, w0, w1, w2, w3;
    int count, k0, k1, k2, k3;
    const TvModel *m0, *m1, *m2, *m3;
    size_t i;
    if (!model || !out || !model->vertex_count) return 0;
    if (model->key_count <= 1 || model->key_ticks <= 0) {
        memcpy(out, model->vertices, model->vertex_count * sizeof(*out));
        return 0;
    }
    count = model->key_count;
    for (int k = 1; k < count; ++k) {
        if (model->keys[k - 1].vertex_count != model->vertex_count) {
            const TvModel *key = tv_model_morph_key(model, time);
            if (key->vertex_count == model->vertex_count)
                memcpy(out, key->vertices, model->vertex_count * sizeof(*out));
            else
                memcpy(out, model->vertices, model->vertex_count * sizeof(*out));
            return 0;
        }
    }
    period = model->key_ticks / 65536.0;
    pos = time / period;
    k1 = (int)floor(pos);
    t = pos - (double)k1;
    k1 %= count;
    if (k1 < 0) k1 += count;
    k0 = (k1 - 1 + count) % count;
    k2 = (k1 + 1) % count;
    k3 = (k1 + 2) % count;
    m0 = morph_key_at(model, k0);
    m1 = morph_key_at(model, k1);
    m2 = morph_key_at(model, k2);
    m3 = morph_key_at(model, k3);
    /* Catmull-Rom cubic spline weights matching GAME.EXE FUN_00040f70. */
    t2 = t * t;
    t3 = t2 * t;
    w0 = -0.5 * t3 + t2 - 0.5 * t;
    w1 = 1.5 * t3 - 2.5 * t2 + 1.0;
    w2 = -1.5 * t3 + 2.0 * t2 + 0.5 * t;
    w3 = 0.5 * t3 - 0.5 * t2;
    for (i = 0; i < model->vertex_count; ++i) {
        const TvModelVertex *v0 = &m0->vertices[i];
        const TvModelVertex *v1 = &m1->vertices[i];
        const TvModelVertex *v2 = &m2->vertices[i];
        const TvModelVertex *v3 = &m3->vertices[i];
        out[i].x = (int32_t)llround(w0 * v0->x + w1 * v1->x + w2 * v2->x + w3 * v3->x);
        out[i].y = (int32_t)llround(w0 * v0->y + w1 * v1->y + w2 * v2->y + w3 * v3->y);
        out[i].z = (int32_t)llround(w0 * v0->z + w1 * v1->z + w2 * v2->z + w3 * v3->z);
    }
    return 1;
}

const char *tv_model_face_texture(const TvModel *model, const TvModelFace *face, double time)
{
    const TvModelAnimation *anim;
    long long count, frame;
    if (!face) return "";
    if (!model || face->animation <= 0 || (size_t)face->animation > model->animation_count)
        return face->texture;
    anim = &model->animations[face->animation - 1];
    if (!anim->frame_count) return face->texture;
    if (anim->frame_delay <= 0) return anim->frames[0];
    count = (long long)anim->frame_count;
    frame = (long long)floor(time / anim->frame_delay) % count;
    if (frame < 0) frame += count;
    return anim->frames[frame];
}

static int fir_name_matches(const char *name, const char *target);
static void upgrade_arctic_fir_model(TvModel *model, uint32_t seed);

int tv_model_load(const char *path, const TvPod *pod, const char *name, TvModel *model)
{
    char resource[33];
    const TvPodEntry *entry;
    unsigned char *data = NULL;
    int ok = 0;
    if (!path || !pod || !name || !model) return 0;
    memset(model, 0, sizeof(*model));
    if (!tv_resource_name(resource, "MODELS\\", name)) return 0;
    for (;;) {
        entry = tv_pod_find(pod, resource);
        if (!entry || entry->size < 20 || entry->size > 4 * 1024 * 1024) {
            fprintf(stderr, "Missing or invalid model: %s\n", resource);
            goto done;
        }
        data = malloc(entry->size);
        if (!data) { fprintf(stderr, "Cannot allocate model: %s\n", resource); goto done; }
        if (!tv_pod_read_entry(path, entry, data, entry->size)) {
            fprintf(stderr, "Cannot read model: %s\n", resource);
            goto done;
        }
        if (read32(data) != 0x20) {
            ok = tv_model_parse(data, entry->size, model);
            if (!ok) fprintf(stderr, "Failed to parse model: %s\n", resource);
            goto done;
        }
        /* The morph animation record: key count and 16.16 ticks per key at
           +8/+12, then the key model names (FUN_00040f70 cycles them). The
           names copy out first so the record buffer can go; the morph fields
           land on the model only after the first key parse filled it. */
        {
            int count = (int)read32(data + 8), key;
            size_t names = 24 + (size_t)count * 16;
            char (*frames)[16];
            TvModel *keys;
            double ticks = read32(data + 12);
            if (count <= 0 || count > 16 || entry->size < names) {
                fprintf(stderr, "Invalid model animation: %s\n", resource);
                goto done;
            }
            frames = malloc((size_t)count * sizeof(*frames));
            keys = calloc((size_t)count - 1, sizeof(*keys));
            if (!frames || (!keys && count > 1)) {
                fprintf(stderr, "Cannot allocate model animation\n");
                free(frames); free(keys); goto done;
            }
            memcpy(frames, data + 24, (size_t)count * sizeof(*frames));
            free(data);
            data = NULL;
            for (key = 0; key < count; ++key) {
                char frame[17];
                TvModel *target = key ? &keys[key - 1] : model;
                memcpy(frame, frames[key], 16);
                frame[16] = '\0';
                if (!tv_resource_name(resource, "MODELS\\", frame)) { free(frames); free(keys); goto done; }
                entry = tv_pod_find(pod, resource);
                if (!entry || entry->size < 20 || entry->size > 4 * 1024 * 1024) {
                    fprintf(stderr, "Missing or invalid model: %s\n", resource);
                    free(frames); free(keys); goto done;
                }
                data = malloc(entry->size);
                if (!data) {
                    fprintf(stderr, "Cannot allocate model: %s\n", resource);
                    free(frames); free(keys); goto done;
                }
                if (!tv_pod_read_entry(path, entry, data, entry->size)
                    || !tv_model_parse(data, entry->size, target)) {
                    fprintf(stderr, "Failed to parse model: %s\n", resource);
                    free(frames); free(keys); goto done;
                }
                free(data);
                data = NULL;
            }
            free(frames);
            for (key = 1; key < count; ++key) rescale_key(&keys[key - 1], model->scale);
            model->key_count = count;
            model->key_ticks = ticks;
            model->keys = keys;
            ok = 1;
            goto done;
        }
    }
done:
    if (ok && model->key_count <= 1) {
        if (fir_name_matches(name, "FIRSMALL.BIN"))
            upgrade_arctic_fir_model(model, 1u);
        else if (fir_name_matches(name, "FIRLARGE.BIN"))
            upgrade_arctic_fir_model(model, 2u);
    }
    free(data);
    return ok;
}

static uint32_t fir_hash(uint32_t a, uint32_t b, uint32_t seed)
{
    uint32_t h = a * 374761393u ^ b * 668265263u ^ seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static double fir_rand(uint32_t a, uint32_t b, uint32_t seed)
{
    return (double)(fir_hash(a, b, seed) & 0x00FFFFFFu) / 16777216.0;
}

static int fir_name_matches(const char *name, const char *target)
{
    const char *base = name;
    if (!name || !target) return 0;
    for (const char *p = name; *p; ++p)
        if (*p == '/' || *p == '\\') base = p + 1;
    while (*base && *target) {
        unsigned char a = (unsigned char)*base++;
        unsigned char b = (unsigned char)*target++;
        if (a >= 'a' && a <= 'z') a = (unsigned char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (unsigned char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return *base == '\0' && *target == '\0';
}

typedef struct {
    TvModelVertex *verts;
    size_t vcount, vcap;
    TvModelFace *faces;
    size_t fcount, fcap;
} FirBuilder;

static int fir_add_vert(FirBuilder *b, double x, double y, double z, uint32_t *out_idx)
{
    if (b->vcount == b->vcap) {
        size_t ncap = b->vcap ? b->vcap * 2 : 256;
        TvModelVertex *nv = realloc(b->verts, ncap * sizeof(*nv));
        if (!nv) return 0;
        b->verts = nv;
        b->vcap = ncap;
    }
    *out_idx = (uint32_t)b->vcount;
    b->verts[b->vcount].x = (int32_t)llround(x);
    b->verts[b->vcount].y = (int32_t)llround(y);
    b->verts[b->vcount].z = (int32_t)llround(z);
    ++b->vcount;
    return 1;
}

static int32_t fir_uv(double t)
{
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    return (int32_t)llround(t * 16711680.0);
}

static int fir_add_face(FirBuilder *b, size_t n, const uint32_t *v,
                        const double *u, const double *tv, const char *tex)
{
    if (b->fcount == b->fcap) {
        size_t ncap = b->fcap ? b->fcap * 2 : 256;
        TvModelFace *nf = realloc(b->faces, ncap * sizeof(*nf));
        if (!nf) return 0;
        b->faces = nf;
        b->fcap = ncap;
    }
    TvModelFace *f = &b->faces[b->fcount++];
    memset(f, 0, sizeof(*f));
    f->corner_count = n;
    for (size_t i = 0; i < n; ++i) {
        f->corners[i].vertex = v[i];
        f->corners[i].u = fir_uv(u[i]);
        f->corners[i].v = fir_uv(tv[i]);
    }
    strncpy(f->texture, tex, sizeof(f->texture) - 1);
    f->textured = 1;
    return 1;
}

/* Replaces the 1995 45-vertex low-poly Arctic fir pyramid (FIRSMALL/FIRLARGE)
   with a fuller multi-tiered 3D spruce keeping exact scale, bounding box
   (y: 0..16383, r ~ 4900), and original TREE.RAW / PINE.RAW textures. */
static void upgrade_arctic_fir_model(TvModel *model, uint32_t seed)
{
    static const double PI2 = 6.28318530717958647692;
    FirBuilder b = {0};

    /* 1. Tapered 6-sided trunk (TREE.RAW) with subtle root flare at y=0. */
    const int tseg = 6;
    const double trunk_y[3] = {0.0, 2900.0, 14200.0};
    const double trunk_r[3] = {860.0, 560.0, 140.0};
    uint32_t tring[3][6];
    for (int r = 0; r < 3; ++r) {
        for (int i = 0; i < tseg; ++i) {
            double ang = (double)i * PI2 / (double)tseg;
            double rad = trunk_r[r] * (r == 0 ? (0.90 + 0.22 * fir_rand(i, 1, seed)) : 1.0);
            if (!fir_add_vert(&b, sin(ang) * rad, trunk_y[r], cos(ang) * rad, &tring[r][i])) goto fail;
        }
    }
    for (int r = 0; r < 2; ++r) {
        double v0 = (r == 0) ? 1.0 : 0.60;
        double v1 = (r == 0) ? 0.60 : 0.0;
        for (int i = 0; i < tseg; ++i) {
            int j = (i + 1) % tseg;
            uint32_t qv[4] = {tring[r][i], tring[r][j], tring[r + 1][j], tring[r + 1][i]};
            double qu[4] = {(double)i / tseg, (double)(i + 1) / tseg, (double)(i + 1) / tseg, (double)i / tseg};
            double qtv[4] = {v0, v0, v1, v1};
            if (!fir_add_face(&b, 4, qv, qu, qtv, "TREE.RAW")) goto fail;
        }
    }

    /* 2. Five overlapping scalloped 3D branch whorls (PINE.RAW). */
    typedef struct {
        double y_base, y_top, outer_r, droop;
        int branches;
    } FirTier;
    static const FirTier tiers[5] = {
        { 2600.0,  6800.0, 4900.0, 1300.0, 8},
        { 5200.0,  9400.0, 4200.0, 1080.0, 8},
        { 7800.0, 11800.0, 3400.0,  820.0, 7},
        {10300.0, 13900.0, 2450.0,  560.0, 7},
        {12500.0, 15550.0, 1450.0,  280.0, 6}
    };

    for (int t = 0; t < 5; ++t) {
        const int br = tiers[t].branches;
        const int n = br * 2; /* alternating tip / valley around circumference */
        const double phase = (double)t * 2.39996322972865332 + (double)seed * 0.7;
        uint32_t inner[16], outer[16], under_hub;
        double r_inner = 220.0 + (4 - t) * 55.0;
        if (!fir_add_vert(&b, 0.0, tiers[t].y_base - tiers[t].droop * 0.20, 0.0, &under_hub)) goto fail;

        for (int i = 0; i < n; ++i) {
            int is_tip = (i & 1) == 0;
            double ang = phase + (double)i * PI2 / (double)n
                       + (fir_rand(t * 31u + i, 2, seed) - 0.5) * 0.10;
            double jitter_r = 0.88 + 0.24 * fir_rand(t * 31u + i, 3, seed);
            double jitter_y = (fir_rand(t * 31u + i, 4, seed) - 0.5) * 260.0;
            double r_out = tiers[t].outer_r * (is_tip ? jitter_r : (0.56 * jitter_r));
            double y_out = tiers[t].y_base - tiers[t].droop * (is_tip ? 1.0 : 0.30) + jitter_y;
            double sa = sin(ang), ca = cos(ang);

            if (!fir_add_vert(&b, sa * r_inner, tiers[t].y_top, ca * r_inner, &inner[i])) goto fail;
            if (!fir_add_vert(&b, sa * r_out, y_out, ca * r_out, &outer[i])) goto fail;
        }

        for (int i = 0; i < n; ++i) {
            int j = (i + 1) % n;
            double u0 = (i & 1) ? 0.50 : 0.05;
            double u1 = (i & 1) ? 0.95 : 0.50;
            /* Canopy quad: inner -> outer (outward normal points up & out). */
            uint32_t q[4] = {outer[i], outer[j], inner[j], inner[i]};
            double qu[4] = {u0, u1, 0.50, 0.50};
            double qv[4] = {0.98, 0.98, 0.05, 0.05};
            if (!fir_add_face(&b, 4, q, qu, qv, "PINE.RAW")) goto fail;

            /* Underside triangle: closes the bough skirt cleanly from below. */
            uint32_t tri[3] = {outer[j], outer[i], under_hub};
            double tu[3] = {u1, u0, 0.50};
            double tv[3] = {0.98, 0.98, 0.35};
            if (!fir_add_face(&b, 3, tri, tu, tv, "PINE.RAW")) goto fail;
        }
    }

    /* 3. Organic 6-sided spire tip reaching y = 16383 (PINE.RAW). */
    {
        const int n = 6;
        uint32_t base[6], apex;
        if (!fir_add_vert(&b, 0.0, 16383.0, 0.0, &apex)) goto fail;
        for (int i = 0; i < n; ++i) {
            double ang = (double)i * PI2 / (double)n + 0.4;
            double rad = 640.0 * (0.85 + 0.30 * fir_rand(i, 9, seed));
            if (!fir_add_vert(&b, sin(ang) * rad, 14450.0, cos(ang) * rad, &base[i])) goto fail;
        }
        for (int i = 0; i < n; ++i) {
            int j = (i + 1) % n;
            uint32_t tri[3] = {base[i], base[j], apex};
            double tu[3] = {0.10, 0.90, 0.50};
            double tv[3] = {0.95, 0.95, 0.05};
            if (!fir_add_face(&b, 3, tri, tu, tv, "PINE.RAW")) goto fail;
        }
    }

    free(model->vertices);
    free(model->faces);
    model->vertices = b.verts;
    model->vertex_count = b.vcount;
    model->faces = b.faces;
    model->face_count = b.fcount;
    return;

fail:
    free(b.verts);
    free(b.faces);
}

void tv_model_free(TvModel *model)
{
    size_t i;
    if (!model) return;
    for (i = 0; model->key_count > 1 && i < (size_t)model->key_count - 1; ++i)
        tv_model_free(&model->keys[i]);
    free(model->keys);
    for (i = 0; i < model->animation_count; ++i)
        free(model->animations[i].frames);
    free(model->animations);
    free(model->vertices);
    free(model->faces);
    memset(model, 0, sizeof(*model));
}
