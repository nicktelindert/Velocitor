#include "terrain.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

typedef struct {
    const char *name;
    const unsigned char *data;
    size_t size;
} Resource;

static void u32(unsigned char *p, unsigned long n)
{
    p[0] = (unsigned char)n;
    p[1] = (unsigned char)(n >> 8);
    p[2] = (unsigned char)(n >> 16);
    p[3] = (unsigned char)(n >> 24);
}

static int write_pod(const char *path, const Resource *resources, size_t count)
{
    FILE *f = fopen(path, "wb");
    unsigned char header[84] = {0}, record[40];
    size_t i, offset = 84 + 40 * count;
    if (!f) return 0;
    u32(header, count);
    if (fwrite(header, 1, sizeof(header), f) != sizeof(header)) goto fail;
    for (i = 0; i < count; ++i) {
        memset(record, 0, sizeof(record));
        memcpy(record, resources[i].name, strlen(resources[i].name));
        u32(record + 32, resources[i].size);
        u32(record + 36, offset);
        offset += resources[i].size;
        if (fwrite(record, 1, sizeof(record), f) != sizeof(record)) goto fail;
    }
    for (i = 0; i < count; ++i)
        if (fwrite(resources[i].data, 1, resources[i].size, f) != resources[i].size) goto fail;
    return fclose(f) == 0;
fail:
    fclose(f);
    return 0;
}

int main(void)
{
    static const unsigned char level[] = "4\r\ninfo.txt\r\nmap.raw\r\nmap.clr\r\npal.act\r\nmap.tex\r\n";
    static const unsigned char list[] = "2\r\none.raw\r\ntwo.raw\r\n";
    unsigned char map[65536] = {0}, tiles[65536] = {0};
    unsigned char palette[768] = {0}, one[4096] = {0}, two[65536] = {0};
    Resource resources[] = {
        {"LEVELS\\ARTIC.LVL", level, sizeof(level) - 1},
        {"DATA\\MAP.RAW", map, sizeof(map)}, {"DATA\\MAP.CLR", tiles, sizeof(tiles)},
        {"ART\\PAL.ACT", palette, sizeof(palette)},
        {"DATA\\MAP.TEX", list, sizeof(list) - 1},
        {"ART\\ONE.RAW", one, sizeof(one)}, {"ART\\TWO.RAW", two, sizeof(two)}
    };
    char path[] = "/tmp/velocitor-terrain-test-XXXXXX";
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    int fd = mkstemp(path);
    CHECK(terrain != NULL && fd >= 0);
    CHECK(close(fd) == 0);
    map[123] = 77;
    tiles[123] = 1;
    palette[3] = 137;
    one[5] = 1;
    two[4 * 256 + 8] = 42;
    CHECK(write_pod(path, resources, sizeof(resources) / sizeof(resources[0])));
    CHECK(tv_terrain_load(path, terrain));
    CHECK(terrain->texture_count == 2 && terrain->heights[123] == 77);
    CHECK(terrain->tiles[123] == 1 && terrain->palette[3] == 137);
    CHECK(terrain->textures[5] == 1);
    CHECK(terrain->textures[4096 + 64 + 2] == 42);
    tv_terrain_free(terrain);

    tiles[123] = 2;
    CHECK(write_pod(path, resources, sizeof(resources) / sizeof(resources[0])));
    CHECK(!tv_terrain_load(path, terrain));
    CHECK(terrain->textures == NULL);
    tiles[123] = 1;
    resources[5].size = 32;
    CHECK(write_pod(path, resources, sizeof(resources) / sizeof(resources[0])));
    CHECK(!tv_terrain_load(path, terrain));
    CHECK(terrain->textures == NULL);
    CHECK(unlink(path) == 0);
    free(terrain);
    return 0;
}
