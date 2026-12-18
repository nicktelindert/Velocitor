#include "tv_data.h"
#include "text_resource.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define POD_HEADER_SIZE 84
#define POD_RECORD_SIZE 40

static char pod_overlay_path[512];
/* A background episode preview must never switch the active game VFS. */
static _Thread_local const char *thread_overlay;
void tv_pod_thread_overlay(const char *path) { thread_overlay = path; }

static int ascii_strcasecmp(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
        if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
        if (ca != cb) return (int)ca - (int)cb;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int tv_pod_set_overlay(const char *path)
{
    if (!path || !path[0]) {
        pod_overlay_path[0] = '\0';
        return 1;
    }
    if (strlen(path) >= sizeof(pod_overlay_path)) return 0;
    snprintf(pod_overlay_path, sizeof(pod_overlay_path), "%s", path);
    return 1;
}

const char *tv_pod_get_overlay(void)
{
    return pod_overlay_path[0] ? pod_overlay_path : NULL;
}

static uint32_t read_u32_le(const unsigned char *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8)
        | ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

int tv_pod_read_raw(const char *path, TvPod *pod)
{
    unsigned char header[POD_HEADER_SIZE], record[POD_RECORD_SIZE];
    FILE *file;
    long file_size;
    uint32_t count;
    size_t i;

    if (path == NULL || pod == NULL) return 0;
    memset(pod, 0, sizeof(*pod));
    file = tv_open_file(path, "rb");
    if (file == NULL) return 0;
    if (fseek(file, 0, SEEK_END) != 0 || (file_size = ftell(file)) < POD_HEADER_SIZE
        || fseek(file, 0, SEEK_SET) != 0
        || fread(header, 1, sizeof(header), file) != sizeof(header)) goto fail;

    count = read_u32_le(header);
    if ((uint64_t)POD_HEADER_SIZE + (uint64_t)count * POD_RECORD_SIZE > (uint64_t)file_size)
        goto fail;
    if (count != 0) {
        pod->entries = calloc(count, sizeof(*pod->entries));
        if (pod->entries == NULL) goto fail;
    }
    memcpy(pod->title, header + 4, sizeof(pod->title) - 1);
    pod->title[sizeof(pod->title) - 1] = '\0';
    pod->entry_count = count;

    for (i = 0; i < count; ++i) {
        TvPodEntry *entry = &pod->entries[i];
        if (fread(record, 1, sizeof(record), file) != sizeof(record)) goto fail;
        if (memchr(record, '\0', 32) == NULL || record[0] == '\0') goto fail;
        memcpy(entry->name, record, 32);
        entry->name[32] = '\0';
        entry->size = read_u32_le(record + 32);
        entry->offset = read_u32_le(record + 36);
        if ((uint64_t)entry->offset + entry->size > (uint64_t)file_size
            || entry->offset < (uint64_t)POD_HEADER_SIZE + (uint64_t)count * POD_RECORD_SIZE)
            goto fail;
    }
    fclose(file);
    return 1;

fail:
    fclose(file);
    tv_pod_free(pod);
    return 0;
}

/* Keep raw indexes intact for scanners. During a custom campaign both
   startup and world loaders see the same prioritized resource namespace. */
static int sibling_archive(const char *path, char sibling[1024])
{
    const char *name = path;
    for (const char *p = path; *p; ++p)
        if (*p == '/' || *p == '\\') name = p+1;
    int cd = !ascii_strcasecmp(name,"CDROM.POD");
    if ((!cd && ascii_strcasecmp(name,"STARTUP.POD")) || name-path > 1000) return 0;
    snprintf(sibling,1024,"%.*s%s",(int)(name-path),path,cd ? "STARTUP.POD" : "CDROM.POD");
    return cd ? 1 : 2;
}

static int entry_compare(const void *left, const void *right)
{
    const TvPodEntry *a = left, *b = right;
    return ascii_strcasecmp(a->name,b->name);
}

int tv_pod_read(const char *path, TvPod *pod)
{
    TvPod overlay = {0}, sibling = {0};
    const char *active = thread_overlay ? thread_overlay : pod_overlay_path;
    if (!tv_pod_read_raw(path, pod)) return 0;
    if (!active[0] || !strcmp(path,active) || !tv_pod_read_raw(active,&overlay)) return 1;
    char other[1024];
    int order = sibling_archive(path,other);
    if (order) tv_pod_read_raw(other,&sibling);
    const TvPod *layers[] = {&overlay,order==2 ? &sibling : pod,order==2 ? pod : &sibling};
    size_t count = 0, capacity = overlay.entry_count + pod->entry_count + sibling.entry_count;
    TvPodEntry *merged = calloc(capacity ? capacity : 1,sizeof(*merged));
    if (merged) {
        for (int i=0;i<3;++i) {
            const TvPod *layer=layers[i];
            size_t previous=count;
            for (size_t j=0;j<layer->entry_count;++j) {
                TvPodEntry entry=layer->entries[j];
                if (bsearch(&entry,merged,previous,sizeof entry,entry_compare)) continue;
                entry.source_index=layer==pod ? 0 : layer==&overlay ? 1 : 2;
                merged[count++]=entry;
            }
            if (i<2) qsort(merged,count,sizeof(*merged),entry_compare);
        }
    }
    tv_pod_free(&overlay);
    tv_pod_free(&sibling);
    free(pod->entries);
    pod->entries=merged;
    pod->entry_count=count;
    return merged!=NULL;
}

const TvPodEntry *tv_pod_find(const TvPod *pod, const char *name)
{
    size_t i;
    if (pod == NULL || name == NULL) return NULL;
    for (i = 0; i < pod->entry_count; ++i) {
        if (ascii_strcasecmp(pod->entries[i].name, name) == 0) return &pod->entries[i];
    }
    return NULL;
}

int tv_pod_read_entry(const char *path, const TvPodEntry *entry,
                      unsigned char *buffer, size_t buffer_size)
{
    const char *src_path = path;
    FILE *file;
    int ok;
    if (path == NULL || entry == NULL || buffer == NULL || buffer_size < entry->size)
        return 0;
    const char *active = thread_overlay ? thread_overlay : pod_overlay_path;
    char sibling[1024];
    if (entry->source_index == 1) {
        if (!active[0]) return 0;
        src_path = active;
    } else if (entry->source_index == 2) {
        if (!sibling_archive(path,sibling)) return 0;
        src_path = sibling;
    }
#if LONG_MAX < UINT32_MAX
    if (entry->offset > LONG_MAX) return 0;
#endif
    file = tv_open_file(src_path, "rb");
    if (file == NULL) return 0;
    ok = fseek(file, (long)entry->offset, SEEK_SET) == 0
        && fread(buffer, 1, entry->size, file) == entry->size;
    if (fclose(file) != 0) ok = 0;
    return ok;
}

void tv_pod_free(TvPod *pod)
{
    if (pod != NULL) {
        free(pod->entries);
        memset(pod, 0, sizeof(*pod));
    }
}
