#include "text_resource.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

/* Case-insensitive game data paths: the original files use upper-case names,
   but a copied TV folder may carry any case. When the exact path is missing,
   every component is matched against its directory listing. */
typedef struct {
    const char *want;
    size_t length;
    char *match;
} NameMatch;

static SDL_EnumerationResult SDLCALL match_name(void *userdata, const char *dirname, const char *fname)
{
    NameMatch *match = userdata;
    (void)dirname;
    if (match->match) return SDL_ENUM_CONTINUE;
    if (strlen(fname) == match->length && SDL_strncasecmp(fname, match->want, match->length) == 0) {
        match->match = SDL_strdup(fname);
        return SDL_ENUM_SUCCESS;
    }
    return SDL_ENUM_CONTINUE;
}

static int path_exists(const char *path)
{
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) != 0;
}

/* Resolves every component case-insensitively; NULL when nothing matches.
   A one-slot cache absorbs the per-entry reopens of the archive readers. */
static char *resolve_path(const char *path)
{
    static struct { char *from, *to; } cache;
    size_t length = strlen(path), prefix = 0, start = 0;
    char *resolved;
    if (!length) return NULL;
    if (cache.from && !strcmp(cache.from, path)) return SDL_strdup(cache.to);
    resolved = malloc(length + 1);
    if (!resolved) return NULL;
    if (path[0] == '/' || path[0] == '\\') {
        resolved[prefix++] = path[0];
        start = 1;
    }
#ifdef _WIN32
    else if (length >= 2 && path[1] == ':') {
        resolved[prefix++] = path[0];
        resolved[prefix++] = ':';
        if (length >= 3 && (path[2] == '/' || path[2] == '\\')) resolved[prefix++] = path[2];
        start = prefix;
    }
#endif
    while (start < length) {
        size_t end = start, component, dir_end = prefix, found;
        NameMatch match;
        char *directory;
        while (end < length && path[end] != '/' && path[end] != '\\') ++end;
        component = end - start;
        if (!component) break;
        if (prefix && resolved[prefix - 1] != '/' && resolved[prefix - 1] != '\\') {
            resolved[prefix++] = '/';
            dir_end = prefix;
        }
        memcpy(resolved + prefix, path + start, component);
        prefix += component;
        resolved[prefix] = '\0';
        if (path_exists(resolved)) { start = end + 1; continue; }
        match.want = path + start;
        match.length = component;
        match.match = NULL;
        directory = malloc(dir_end + 1);
        if (!directory) { free(resolved); return NULL; }
        memcpy(directory, resolved, dir_end);
        directory[dir_end] = '\0';
        SDL_EnumerateDirectory(dir_end ? directory : ".", match_name, &match);
        free(directory);
        if (!match.match) { free(resolved); return NULL; }
        found = strlen(match.match);
        memcpy(resolved + prefix - component, match.match, found);
        prefix = prefix - component + found;
        resolved[prefix] = '\0';
        free(match.match);
        start = end + 1;
    }
    free(cache.from);
    free(cache.to);
    cache.from = SDL_strdup(path);
    cache.to = SDL_strdup(resolved);
    if (!cache.from || !cache.to) { free(cache.from); free(cache.to); cache.from = cache.to = NULL; }
    return resolved;
}

FILE *tv_open_file(const char *path, const char *mode)
{
    FILE *file = fopen(path, mode);
    char *resolved;
    if (file) return file;
    resolved = resolve_path(path);
    if (!resolved) return NULL;
    file = fopen(resolved, mode);
    free(resolved);
    return file;
}

int tv_parse_int32(const char *s, int32_t *value)
{
    char *end;
    long n;
    errno = 0;
    n = strtol(s, &end, 10);
    if (s == end || *end != '\0' || errno == ERANGE || n < INT32_MIN || n > INT32_MAX)
        return 0;
    *value = (int32_t)n;
    return 1;
}

int tv_read_text(const char *path, const TvPod *pod, const char *name, TextFile *text)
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

int tv_next_line(TextFile *text, char *out, size_t capacity)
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

int tv_resource_name(char out[33], const char *directory, const char *filename)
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
