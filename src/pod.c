#include "tv_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t read_u32_le(const unsigned char *data)
{
    return (uint32_t)data[0]
        | ((uint32_t)data[1] << 8)
        | ((uint32_t)data[2] << 16)
        | ((uint32_t)data[3] << 24);
}

static void copy_c_name(char output[64], const unsigned char *input)
{
    size_t length = 0;
    while (length < 63 && input[length] != '\0') {
        output[length] = (char)input[length];
        ++length;
    }
    output[length] = '\0';
}

static void copy_header_title(char output[64], const unsigned char *input)
{
    size_t length = 0;
    while (length < 63 && input[length] != '\0') {
        output[length] = (char)input[length];
        ++length;
    }
    output[length] = '\0';
}

int tv_pod_read(const char *path, TvPod *pod)
{
    FILE *file;
    unsigned char *data;
    long length;
    uint32_t count;
    size_t entry_start;

    if (pod == NULL || path == NULL) {
        return 0;
    }
    memset(pod, 0, sizeof(*pod));

    file = fopen(path, "rb");
    if (file == NULL) {
        return 0;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return 0;
    }
    length = ftell(file);
    if (length < 4 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return 0;
    }

    data = (unsigned char *)malloc((size_t)length);
    if (data == NULL) {
        fclose(file);
        return 0;
    }
    if (fread(data, 1, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return 0;
    }
    fclose(file);

    count = read_u32_le(data);
    for (entry_start = 84; entry_start < (size_t)length; entry_start += 36) {
        if (entry_start + 36 <= (size_t)length
            && data[entry_start] != '\0'
            && memchr(data + entry_start, '\\', 12) != NULL) {
            break;
        }
    }

    if (count == 0 || entry_start + (size_t)count * 36 > (size_t)length) {
        free(data);
        return 0;
    }

    pod->entries = (TvPodEntry *)calloc(count, sizeof(*pod->entries));
    if (pod->entries == NULL) {
        free(data);
        return 0;
    }

    copy_header_title(pod->title, data + 4);
    pod->entry_count = count;

    for (uint32_t i = 0; i < count; ++i) {
        const unsigned char *record = data + entry_start + (size_t)i * 36;
        TvPodEntry *entry = &pod->entries[i];
        const unsigned char *left_end = (const unsigned char *)memchr(record, '\0', 32);
        const unsigned char *right = left_end != NULL ? left_end + 1 : record + 32;
        const unsigned char *record_end = record + 28;

        copy_c_name(entry->left.name, record);
        if (right < record_end) {
            copy_c_name(entry->right.name, right);
        }
        entry->first = read_u32_le(record + 28);
        entry->second = read_u32_le(record + 32);
    }

    free(data);
    return 1;
}

void tv_pod_free(TvPod *pod)
{
    if (pod != NULL) {
        free(pod->entries);
        memset(pod, 0, sizeof(*pod));
    }
}
