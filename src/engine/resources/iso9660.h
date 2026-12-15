#ifndef TV_ISO9660_H
#define TV_ISO9660_H

#include <SDL3/SDL.h>
#include <stddef.h>

/* A minimal ISO9660 reader (bug list feature 2): the install flow mounts a
   disc image and copies its TVINST directory into the local game data. Only
   the primary volume descriptor and the plain file names the original
   retail discs use are supported; Rock Ridge and Joliet are not needed. */

typedef struct {
    SDL_IOStream *io;
    /* The logical block size of the volume (almost always 2048) and the
       directory record location of the root. */
    Uint32 block_size;
    Uint32 root_extent, root_blocks;
} TvIso;

/* Opens `path` as an ISO9660 image; NULL (with a message) when the volume
   descriptor is missing or unsupported. */
TvIso *tv_iso_open(const char *path);
void tv_iso_close(TvIso *iso);

typedef struct {
    char name[33];          /* the plain file name, without the version */
    Uint32 extent, blocks;  /* the record's data location */
    size_t size;
    int directory;
} TvIsoEntry;

typedef struct {
    TvIsoEntry *entries;
    size_t count;
} TvIsoDirectory;

/* Reads the directory record list of `path` (the root when NULL). The names
   come back without the ";1" version suffixes, case-preserved. */
int tv_iso_read_directory(TvIso *iso, const char *path, TvIsoDirectory *directory);
void tv_iso_directory_free(TvIsoDirectory *directory);

/* Reads one file whole; the caller frees the result. */
void *tv_iso_read_file(TvIso *iso, const TvIsoEntry *entry, size_t *size);

#endif