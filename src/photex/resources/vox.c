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
