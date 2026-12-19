#ifndef TV_DATA_H
#define TV_DATA_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char name[33];
    uint32_t size;
    uint32_t offset;
    int source_index;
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

int tv_pod_set_overlay(const char *path);
void tv_pod_thread_overlay(const char *path);
const char *tv_pod_get_overlay(void);
int tv_pod_read(const char *path, TvPod *pod);
int tv_pod_read_raw(const char *path, TvPod *pod);
const TvPodEntry *tv_pod_find(const TvPod *pod, const char *name);
int tv_pod_read_entry(const char *path, const TvPodEntry *entry,
                      unsigned char *buffer, size_t buffer_size);
int tv_vox_read(const char *path, TvVox *vox);
int tv_vox_read_buffer(const char *data, size_t size, TvVox *vox);
void tv_pod_free(TvPod *pod);
void tv_vox_free(TvVox *vox);

#endif
