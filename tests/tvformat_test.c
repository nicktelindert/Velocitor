#include "tv_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void u32(unsigned char *p, uint32_t n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static int synthetic_pod(void)
{
    unsigned char data[167] = {0}, out[3];
    char path[] = "/tmp/velocitor-pod-XXXXXX";
    int fd = mkstemp(path);
    FILE *file;
    TvPod pod = {0};
    const TvPodEntry *entry;
    CHECK(fd >= 0);
    file = fdopen(fd, "wb");
    CHECK(file != NULL);
    u32(data, 2);
    memcpy(data + 4, "Fixture", 7);
    memcpy(data + 84, "ONE.TXT", 7);
    u32(data + 116, 2);
    u32(data + 120, 164);
    memcpy(data + 124, "TWO.TXT", 7);
    u32(data + 156, 1);
    u32(data + 160, 166);
    memcpy(data + 164, "abc", 3);
    CHECK(fwrite(data, 1, sizeof(data), file) == sizeof(data));
    CHECK(fclose(file) == 0);
    CHECK(tv_pod_read(path, &pod));
    CHECK(pod.entry_count == 2);
    CHECK(strcmp(pod.title, "Fixture") == 0);
    entry = tv_pod_find(&pod, "TWO.TXT");
    CHECK(entry && entry->size == 1 && entry->offset == 166);
    CHECK(tv_pod_read_entry(path, entry, out, sizeof(out)) && out[0] == 'c');
    CHECK(!tv_pod_read_entry(path, &pod.entries[0], out, 1));
    CHECK(tv_pod_find(&pod, "MISSING") == NULL);
    tv_pod_free(&pod);

    file = fopen(path, "wb");
    CHECK(file != NULL);
    u32(data + 160, 167);
    CHECK(fwrite(data, 1, sizeof(data), file) == sizeof(data));
    CHECK(fclose(file) == 0);
    CHECK(!tv_pod_read(path, &pod));
    CHECK(pod.entries == NULL);
    file = fopen(path, "wb");
    CHECK(file != NULL);
    CHECK(fwrite(data, 1, 100, file) == 100);
    CHECK(fclose(file) == 0);
    CHECK(!tv_pod_read(path, &pod));
    CHECK(pod.entries == NULL);
    CHECK(unlink(path) == 0);
    return 0;
}

static int real_data(void)
{
    TvPod pod = {0};
    TvVox vox = {0};
    const TvPodEntry *entry;
    unsigned char level[291];
    unsigned char heightmap[256 * 256];
    CHECK(tv_vox_read("TV/GEIGER.VOX", &vox));
    CHECK(vox.entry_count == 1 && strcmp(vox.title, "Hidden Mission") == 0);
    CHECK(strcmp(vox.entries[0].level_name, "geiger.lvl") == 0);
    tv_vox_free(&vox);
    CHECK(tv_vox_read("TV/SHARE.VOX", &vox));
    CHECK(vox.entry_count == 9 && strcmp(vox.entries[0].level_name, "artic.lvl") == 0);
    CHECK(vox.entries[8].episode == 3 && vox.entries[8].sector == 3);
    CHECK(strcmp(vox.entries[8].level_name, "alien6.lvl") == 0);
    tv_vox_free(&vox);
    CHECK(tv_pod_read("TV/CDROM.POD", &pod));
    CHECK(pod.entry_count == 2349);
    CHECK(strcmp(pod.entries[0].name, "ART\\1.RAW") == 0);
    CHECK(pod.entries[0].size == 4096 && pod.entries[0].offset == 94044);
    entry = tv_pod_find(&pod, "LEVELS\\ARTIC.LVL");
    CHECK(entry && entry->size == sizeof(level) && entry->offset == 27079406);
    CHECK(tv_pod_read_entry("TV/CDROM.POD", entry, level, sizeof(level)));
    CHECK(memcmp(level, "4\r\nartic.txt\r\nartic.raw\r\n", 25) == 0);
    entry = tv_pod_find(&pod, "DATA\\ARTIC.RAW");
    CHECK(entry && entry->size == 65536 && entry->offset == 19348365);
    CHECK(tv_pod_read_entry("TV/CDROM.POD", entry, heightmap, sizeof(heightmap)));
    CHECK(heightmap[0] == 0x55 && heightmap[1] == 0x54);
    CHECK(heightmap[113 * 256 + 113] == 255);
    tv_pod_free(&pod);
    CHECK(tv_pod_read("TV/STARTUP.POD", &pod));
    CHECK(pod.entry_count == 340);
    CHECK(strcmp(pod.entries[0].name, "ART\\ALSHPTXT.RAW") == 0);
    CHECK(pod.entries[0].size == 4096 && pod.entries[0].offset == 13684);
    tv_pod_free(&pod);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--real-data") == 0) return real_data();
    return synthetic_pod();
}
