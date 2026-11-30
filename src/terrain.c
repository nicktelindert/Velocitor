#include "terrain.h"
#include "tv_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned char *data;
    size_t size;
    size_t position;
} TextFile;

static int read_resource(const char *path, const TvPod *pod, const char *name,
                         unsigned char *out, size_t size)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    if (entry == NULL || entry->size != size) {
        fprintf(stderr, "Missing resource or invalid size: %s\n", name);
        return 0;
    }
    if (!tv_pod_read_entry(path, entry, out, size)) {
        fprintf(stderr, "Cannot read resource: %s\n", name);
        return 0;
    }
    return 1;
}

static int read_text(const char *path, const TvPod *pod, const char *name, TextFile *text)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    if (entry == NULL || entry->size == 0 || entry->size > 65536) {
        fprintf(stderr, "Missing or invalid text resource: %s\n", name);
        return 0;
    }
    text->data = malloc(entry->size);
    if (text->data == NULL) {
        fprintf(stderr, "Cannot allocate text resource: %s\n", name);
        return 0;
    }
    text->size = entry->size;
    text->position = 0;
    if (!tv_pod_read_entry(path, entry, text->data, text->size)) {
        fprintf(stderr, "Cannot read text resource: %s\n", name);
        free(text->data);
        text->data = NULL;
        return 0;
    }
    return 1;
}

static int read_texture(const char *path, const TvPod *pod, const char *name,
                        unsigned char *out)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    unsigned char *source;
    size_t x, y;
    if (entry == NULL || (entry->size != 4096 && entry->size != 65536)) {
        fprintf(stderr, "Missing texture or unsupported size: %s\n", name);
        return 0;
    }
    if (entry->size == 4096) return read_resource(path, pod, name, out, 4096);
    source = malloc(entry->size);
    if (source == NULL) {
        fprintf(stderr, "Cannot allocate texture: %s\n", name);
        return 0;
    }
    if (!tv_pod_read_entry(path, entry, source, entry->size)) {
        fprintf(stderr, "Cannot read texture: %s\n", name);
        free(source);
        return 0;
    }
    for (y = 0; y < TV_TILE_SIZE; ++y)
        for (x = 0; x < TV_TILE_SIZE; ++x)
            out[y * TV_TILE_SIZE + x] = source[(y * 4) * 256 + x * 4];
    free(source);
    return 1;
}

static int next_line(TextFile *text, char *out, size_t capacity)
{
    size_t length = 0;
    while (text->position < text->size) {
        unsigned char c = text->data[text->position++];
        if (c == '\n') {
            if (length && out[length - 1] == '\r') --length;
            out[length] = '\0';
            return 1;
        }
        if (c == '\0' || c == 0x1a || length + 1 >= capacity) return 0;
        out[length++] = (char)c;
    }
    return 0;
}

static int resource_name(char out[33], const char *directory, const char *filename)
{
    size_t n = strlen(directory);
    memcpy(out, directory, n);
    while (*filename) {
        unsigned char c = (unsigned char)*filename++;
        if (n >= 32 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                         || (c >= '0' && c <= '9') || c == '.' || c == '_'
                         || c == '-')) {
            fprintf(stderr, "Invalid resource filename\n");
            return 0;
        }
        out[n++] = (char)(c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c);
    }
    out[n] = '\0';
    if (n == strlen(directory)) {
        fprintf(stderr, "Empty resource filename\n");
        return 0;
    }
    return 1;
}

int tv_terrain_load(const char *path, TvTerrain *terrain)
{
    TvPod pod = {0};
    TextFile level = {0}, list = {0};
    char lines[6][64], name[33], *end;
    unsigned long count;
    size_t i;
    int ok = 0;

    if (path == NULL || terrain == NULL) return 0;
    memset(terrain, 0, sizeof(*terrain));
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot read POD index: %s\n", path);
        goto done;
    }
    if (!read_text(path, &pod, "LEVELS\\ARTIC.LVL", &level)) goto done;
    for (i = 0; i < 6; ++i) {
        if (!next_line(&level, lines[i], sizeof(lines[i]))) {
            fprintf(stderr, "Invalid Arctic level descriptor at line %zu\n", i + 1);
            goto done;
        }
    }
    if (!resource_name(name, "DATA\\", lines[2])
        || !read_resource(path, &pod, name, terrain->heights, sizeof(terrain->heights)))
        goto done;
    if (!resource_name(name, "DATA\\", lines[3])
        || !read_resource(path, &pod, name, terrain->tiles, sizeof(terrain->tiles)))
        goto done;
    if (!resource_name(name, "ART\\", lines[4])
        || !read_resource(path, &pod, name, terrain->palette, sizeof(terrain->palette)))
        goto done;
    if (!resource_name(name, "DATA\\", lines[5]) || !read_text(path, &pod, name, &list))
        goto done;
    if (!next_line(&list, lines[0], sizeof(lines[0])) || lines[0][0] < '0'
        || lines[0][0] > '9') {
        fprintf(stderr, "Invalid texture count\n");
        goto done;
    }
    count = strtoul(lines[0], &end, 10);
    if (*end != '\0' || count == 0 || count > TV_MAX_TEXTURES) {
        fprintf(stderr, "Invalid texture count: %s\n", lines[0]);
        goto done;
    }
    terrain->texture_count = count;
    terrain->textures = malloc(count * TV_TILE_SIZE * TV_TILE_SIZE);
    if (terrain->textures == NULL) {
        fprintf(stderr, "Cannot allocate terrain textures\n");
        goto done;
    }
    for (i = 0; i < count; ++i) {
        if (!next_line(&list, lines[0], sizeof(lines[0]))
            || !resource_name(name, "ART\\", lines[0])) {
            fprintf(stderr, "Invalid texture name at index %zu\n", i);
            goto done;
        }
        if (!read_texture(path, &pod, name,
                          terrain->textures + i * TV_TILE_SIZE * TV_TILE_SIZE)) goto done;
    }
    for (i = 0; i < sizeof(terrain->tiles); ++i) {
        if (terrain->tiles[i] >= terrain->texture_count) {
            fprintf(stderr, "Invalid tile texture index %u at cell %zu\n", terrain->tiles[i], i);
            goto done;
        }
    }
    ok = 1;
done:
    free(level.data);
    free(list.data);
    tv_pod_free(&pod);
    if (!ok) tv_terrain_free(terrain);
    return ok;
}

void tv_terrain_free(TvTerrain *terrain)
{
    if (terrain != NULL) {
        free(terrain->textures);
        memset(terrain, 0, sizeof(*terrain));
    }
}
