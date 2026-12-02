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

typedef struct {
    int32_t scale;
    int32_t object_logic;
    TvModelVertex *vertices;
    size_t vertex_count;
    TvModelFace *faces;
    size_t face_count;
} TvModel;

int tv_model_parse(const unsigned char *data, size_t size, TvModel *model);
int tv_model_load(const char *path, const TvPod *pod, const char *name, TvModel *model);
void tv_model_free(TvModel *model);

#endif
