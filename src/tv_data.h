#ifndef TV_DATA_H
#define TV_DATA_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char name[64];
} TvPodName;

typedef struct {
    TvPodName left;
    TvPodName right;
    uint32_t first;
    uint32_t second;
} TvPodEntry;

typedef struct {
    char title[64];
    size_t entry_count;
    TvPodEntry *entries;
} TvPod;

typedef struct {
    uint32_t episode;
    uint32_t sector;
    char level_name[64];
} TvVoxEntry;

typedef struct {
    char title[128];
    size_t entry_count;
    TvVoxEntry *entries;
} TvVox;

int tv_pod_read(const char *path, TvPod *pod);
int tv_vox_read(const char *path, TvVox *vox);
void tv_pod_free(TvPod *pod);
void tv_vox_free(TvVox *vox);

#endif
