/* A minimal ISO9660 reader for the install flow (bug list feature 2): the
   primary volume descriptor at sector 16 gives the root directory record,
   and the directory records chain from there. Only what the retail discs
   need is implemented: plain 8.3 names, the d flag, little-endian sizes. */
#include "iso9660.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The standard volume descriptors sit at 32KB in; the primary one starts
   with "CD001" at byte offset 1. */
#define ISO_PVD_SECTOR 16
#define ISO_SECTOR_SIZE 2048

typedef struct {
    Uint32 lba, size;   /* little-endian; big-endian duplicates follow both */
} IsoExtent;

TvIso *tv_iso_open(const char *path)
{
    TvIso *iso = SDL_calloc(1, sizeof(*iso));
    unsigned char pvd[ISO_SECTOR_SIZE];
    IsoExtent root;
    if (!iso) return NULL;
    iso->io = SDL_IOFromFile(path, "rb");
    if (!iso->io) {
        fprintf(stderr, "Cannot open disc image %s: %s\n", path, SDL_GetError());
        SDL_free(iso);
        return NULL;
    }
    if (SDL_SeekIO(iso->io, ISO_PVD_SECTOR * ISO_SECTOR_SIZE, SDL_IO_SEEK_SET)
        != ISO_PVD_SECTOR * ISO_SECTOR_SIZE
        || SDL_ReadIO(iso->io, pvd, ISO_SECTOR_SIZE) != ISO_SECTOR_SIZE) {
        fprintf(stderr, "Cannot read the volume descriptor of %s: %s\n", path, SDL_GetError());
        goto fail;
    }
    if (memcmp(pvd + 1, "CD001", 5) || pvd[0] != 1) {
        fprintf(stderr, "%s is not an ISO9660 image\n", path);
        goto fail;
    }
    /* The root directory record sits at PVD offset 156: extent (2), size (4),
       flags (4)... */
    {
        unsigned char *record = pvd + 156;
        if (record[0] != 0x22 /* 34, the root record length */) {
            fprintf(stderr, "%s has an unexpected root directory record\n", path);
            goto fail;
        }
        root.lba = (Uint32)record[2] | (Uint32)record[3] << 8 | (Uint32)record[4] << 16 | (Uint32)record[5] << 24;
        root.size = (Uint32)record[10] | (Uint32)record[11] << 8 | (Uint32)record[12] << 16 | (Uint32)record[13] << 24;
    }
    iso->block_size = ISO_SECTOR_SIZE;
    iso->root_extent = root.lba;
    /* The root record carries the directory size in bytes; the reader
       works in whole blocks. */
    iso->root_blocks = (root.size + ISO_SECTOR_SIZE - 1) / ISO_SECTOR_SIZE;
    return iso;
fail:
    SDL_CloseIO(iso->io);
    SDL_free(iso);
    return NULL;
}

void tv_iso_close(TvIso *iso)
{
    if (!iso) return;
    SDL_CloseIO(iso->io);
    SDL_free(iso);
}

/* The on-disc name, without the ";1" version suffix; the padding spaces
   become '_' so a name is never empty. */
static void entry_name(char out[33], const unsigned char *name, unsigned length)
{
    unsigned i, out_length = 0;
    if (length > 31) length = 31;
    for (i = 0; i < length && name[i] != ';'; ++i) {
        char c = (char)name[i];
        out[out_length++] = c == ' ' ? '_' : c;
    }
    out[out_length] = 0;
}

/* Reads the directory records at `extent` (up to `blocks` blocks) into the
   growing list. Subdirectories recurse one level: their flags mark them,
   and their extents chain the same way. */
static int read_directory(TvIso *iso, Uint32 extent, Uint32 blocks,
                          TvIsoEntry **entries, size_t *count, size_t *capacity,
                          int depth)
{
    size_t size = (size_t)blocks * ISO_SECTOR_SIZE;
    unsigned char *data = SDL_malloc(size), *p;
    if (!data) {
        fprintf(stderr, "Cannot allocate directory records\n");
        return 0;
    }
    if (SDL_SeekIO(iso->io, (Sint64)extent * ISO_SECTOR_SIZE, SDL_IO_SEEK_SET)
        != (Sint64)extent * ISO_SECTOR_SIZE
        || SDL_ReadIO(iso->io, data, size) != size) {
        fprintf(stderr, "Cannot read the directory records: %s\n", SDL_GetError());
        SDL_free(data);
        return 0;
    }
    for (p = data; p < data + size && *p; p += *p) {
        unsigned name_length = p[32];
        unsigned flags = p[25];
        int directory = (flags & 2) != 0;
        char name[33];
        if (name_length <= 1) continue;             /* the "." and ".." records */
        entry_name(name, p + 33, name_length);
        if (depth && (name_length <= 1)) continue;
        if (*count == *capacity) {
            size_t next = *capacity ? *capacity * 2 : 16;
            TvIsoEntry *grown = SDL_realloc(*entries, next * sizeof(**entries));
            if (!grown) { fprintf(stderr, "Cannot allocate the directory list\n"); SDL_free(data); return 0; }
            *entries = grown; *capacity = next;
        }
        (*entries)[*count] = (TvIsoEntry){0};
        SDL_strlcpy((*entries)[*count].name, name, sizeof((*entries)[*count].name));
        (*entries)[*count].extent = (Uint32)p[2] | (Uint32)p[3] << 8 | (Uint32)p[4] << 16 | (Uint32)p[5] << 24;
        (*entries)[*count].blocks = (Uint32)p[10] | (Uint32)p[11] << 8 | (Uint32)p[12] << 16 | (Uint32)p[13] << 24;
        (*entries)[*count].size = (size_t)((Uint32)p[10] | (Uint32)p[11] << 8 | (Uint32)p[12] << 16 | (Uint32)p[13] << 24);
        (*entries)[*count].directory = directory;
        ++*count;
    }
    SDL_free(data);
    return 1;
}

int tv_iso_read_directory(TvIso *iso, const char *path, TvIsoDirectory *directory)
{
    size_t count = 0, capacity = 0;
    TvIsoEntry *entries = NULL;
    Uint32 extent = iso->root_extent, blocks = iso->root_blocks;
    char segment[33];
    const char *p = path;
    *directory = (TvIsoDirectory){0};
    if (path && *path) {
        /* Walk the path components through the records, matching
           case-insensitively; the on-disc names are uppercase. */
        while (*p) {
            const char *slash = strchr(p, '/');
            unsigned length = slash ? (unsigned)(slash - p) : (unsigned)strlen(p);
            unsigned i;
            int found = 0;
            if (length > 32) return 0;
            SDL_memcpy(segment, p, length);
            segment[length] = 0;
            SDL_free(entries);
            entries = NULL; count = capacity = 0;
            if (!read_directory(iso, extent, blocks ? blocks : 1, &entries, &count, &capacity, 1))
                return 0;
            for (i = 0; i < count; ++i)
                if (!SDL_strcasecmp(entries[i].name, segment) && entries[i].directory) {
                    extent = entries[i].extent;
                    blocks = (Uint32)((entries[i].size + ISO_SECTOR_SIZE - 1) / ISO_SECTOR_SIZE);
                    found = 1;
                    break;
                }
            if (!found) {
                fprintf(stderr, "The disc image has no directory %s\n", segment);
                SDL_free(entries);
                return 0;
            }
            p += length;
            if (*p) ++p;
        }
    }
    SDL_free(entries);
    entries = NULL; count = capacity = 0;
    if (!read_directory(iso, extent, blocks ? blocks : 1, &entries, &count, &capacity, 0)) {
        *directory = (TvIsoDirectory){0};
        return 0;
    }
    directory->entries = entries;
    directory->count = count;
    return 1;
}

void tv_iso_directory_free(TvIsoDirectory *directory)
{
    SDL_free(directory->entries);
    *directory = (TvIsoDirectory){0};
}

void *tv_iso_read_file(TvIso *iso, const TvIsoEntry *entry, size_t *size)
{
    void *data = SDL_malloc(entry->size ? entry->size : 1);
    if (!data) return NULL;
    if (SDL_SeekIO(iso->io, (Sint64)entry->extent * ISO_SECTOR_SIZE, SDL_IO_SEEK_SET)
        != (Sint64)entry->extent * ISO_SECTOR_SIZE
        || SDL_ReadIO(iso->io, data, entry->size) != entry->size) {
        fprintf(stderr, "Cannot read %s from the disc image: %s\n", entry->name, SDL_GetError());
        SDL_free(data);
        return NULL;
    }
    if (size) *size = entry->size;
    return data;
}