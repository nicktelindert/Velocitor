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
    free(data);
    return ok;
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
