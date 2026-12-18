#ifndef TV_MODS_H
#define TV_MODS_H

#include "tv_data.h"
#include <stddef.h>

typedef struct {
    char path[512];
    char filename[128];
    char title[128];
    TvVox vox;
} TvModEpisode;

typedef struct {
    TvModEpisode *items;
    size_t count;
} TvModList;

/* Resolves `<save_dir>/mods` into `out` and creates the directory if needed. */
int tv_mods_dir_path(const char *save_dir, char *out, size_t out_size);

/* Scans `mods_dir` for `.pod` archives containing a `DATA\*.VOX` manifest. */
int tv_mods_scan(const char *mods_dir, TvModList *list);

void tv_mods_free(TvModList *list);

#endif
