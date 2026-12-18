#include "tv_data.h"
#include "text_resource.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim_crlf(char *line)
{
    size_t length = strlen(line);
    while (length > 0 && (line[length - 1] == '\r'
        || line[length - 1] == '\n')) {
        line[--length] = '\0';
    }
    return line;
}

static int parse_vox_line(const char *src, size_t len, size_t *cursor, char *line, size_t cap)
{
    size_t pos = 0;
    if (*cursor >= len) return 0;
    while (*cursor < len && pos + 1 < cap) {
        char c = src[(*cursor)++];
        if (c == '\n') break;
        line[pos++] = c;
    }
    while (*cursor < len && src[*cursor - 1] != '\n') {
        if (src[(*cursor)++] == '\n') break;
    }
    line[pos] = '\0';
    trim_crlf(line);
    return 1;
}

int tv_vox_read_buffer(const char *data, size_t size, TvVox *vox)
{
    char line[256];
    char *end;
    unsigned long count;
    size_t cursor = 0, index = 0;

    if (vox == NULL || data == NULL) return 0;
    memset(vox, 0, sizeof(*vox));

    if (!parse_vox_line(data, size, &cursor, line, sizeof(line))) return 0;
    count = strtoul(line, &end, 10);
    if (*end != '\0' || count > 65535) return 0;

    if (!parse_vox_line(data, size, &cursor, vox->title, sizeof(vox->title))) return 0;

    vox->entries = (TvVoxEntry *)calloc(count, sizeof(*vox->entries));
    if (vox->entries == NULL) return 0;

    while (index < count && parse_vox_line(data, size, &cursor, line, sizeof(line))) {
        unsigned int episode, sector;
        char level[64];
        if (line[0] == '\0') continue;
        if (sscanf(line, "%u,%u,%63[^,\r\n]", &episode, &sector, level) != 3) {
            tv_vox_free(vox);
            return 0;
        }
        vox->entries[index].episode = (uint32_t)episode;
        vox->entries[index].sector = (uint32_t)sector;
        snprintf(vox->entries[index].level_name,
                 sizeof(vox->entries[index].level_name), "%s", level);
        ++index;
    }
    if (index != count) {
        tv_vox_free(vox);
        return 0;
    }
    vox->entry_count = count;
    return 1;
}

int tv_vox_read(const char *path, TvVox *vox)
{
    FILE *file;
    char line[256];
    char *end;
    unsigned long count;
    size_t index = 0;

    if (vox == NULL || path == NULL) {
        return 0;
    }
    memset(vox, 0, sizeof(*vox));

    file = tv_open_file(path, "rb");
    if (file == NULL) {
        return 0;
    }

    if (fgets(line, sizeof(line), file) == NULL) {
        fclose(file);
        return 0;
    }
    count = strtoul(trim_crlf(line), &end, 10);
    if (*end != '\0' || count > 65535) {
        fclose(file);
        return 0;
    }

    if (fgets(vox->title, sizeof(vox->title), file) == NULL) {
        fclose(file);
        return 0;
    }
    trim_crlf(vox->title);

    vox->entries = (TvVoxEntry *)calloc(count, sizeof(*vox->entries));
    if (vox->entries == NULL) {
        fclose(file);
        return 0;
    }

    while (index < count && fgets(line, sizeof(line), file) != NULL) {
        unsigned int episode;
        unsigned int sector;
        char level[64];
        int fields;

        trim_crlf(line);
        if (line[0] == '\0') {
            continue;
        }

        fields = sscanf(line, "%u,%u,%63[^,\r\n]", &episode, &sector, level);
        if (fields != 3) {
            tv_vox_free(vox);
            fclose(file);
            return 0;
        }

        vox->entries[index].episode = (uint32_t)episode;
        vox->entries[index].sector = (uint32_t)sector;
        snprintf(vox->entries[index].level_name,
            sizeof(vox->entries[index].level_name), "%s", level);
        ++index;
    }

    fclose(file);
    if (index != count) {
        tv_vox_free(vox);
        return 0;
    }
    vox->entry_count = count;
    return 1;
}

void tv_vox_free(TvVox *vox)
{
    if (vox != NULL) {
        free(vox->entries);
        memset(vox, 0, sizeof(*vox));
    }
}
