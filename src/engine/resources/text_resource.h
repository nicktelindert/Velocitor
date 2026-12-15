#ifndef TV_TEXT_RESOURCE_H
#define TV_TEXT_RESOURCE_H

#include "tv_data.h"

#include <stdio.h>

typedef struct {
    unsigned char *data;
    size_t size;
    size_t position;
} TextFile;

int tv_read_text(const char *path, const TvPod *pod, const char *name, TextFile *text);
/* Opens a game data file; when the exact path is missing every component is
   matched case-insensitively, so lower-case copies of the original game
   data load unchanged. */
FILE *tv_open_file(const char *path, const char *mode);
int tv_next_line(TextFile *text, char *out, size_t capacity);
int tv_resource_name(char out[33], const char *directory, const char *filename);
int tv_parse_int32(const char *text, int32_t *value);

#endif
