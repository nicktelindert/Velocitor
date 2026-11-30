#include "text_resource.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
