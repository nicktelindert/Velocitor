#ifndef TV_MODEL_H
#define TV_MODEL_H

#include "tv_data.h"

typedef struct { int32_t x, y, z; } TvModelVertex;
typedef struct { uint32_t vertex; int32_t u, v; } TvModelCorner;
typedef struct {
    size_t corner_count;
    TvModelCorner corners[8];
    /* Empty for faces inheriting the caller's texture (e.g. tunnel obstacles). */
    char texture[17];
    int32_t color;
    int textured;
    int masked;
    int unlit;
} TvModelFace;

typedef struct TvModel {
    int32_t scale;
    int32_t object_logic;
    TvModelVertex *vertices;
    size_t vertex_count;
    TvModelFace *faces;
    size_t face_count;
    /* The morph animation record (header 0x20): the base model carries the
       first key's geometry and keys[] the remaining ones; the original
       cycles the keys every key_ticks 16.16 game seconds (FUN_00040f70). */
    int key_count;
    double key_ticks;
    struct TvModel *keys;
} TvModel;

/* The morph key showing at `time` (game seconds): the model itself for key
   0, or one of the additional keys. Plain models return themselves. */
const TvModel *tv_model_morph_key(const TvModel *model, double time);

int tv_model_parse(const unsigned char *data, size_t size, TvModel *model);
int tv_model_load(const char *path, const TvPod *pod, const char *name, TvModel *model);
void tv_model_free(TvModel *model);

#endif
