#include "terrain.h"
#include "mission.h"
#include "objects.h"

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
    static const unsigned char mission_level[] =
        "4\nbrief.txt\nmap.raw\nmap.clr\npal.act\nmap.tex\nqke\npup\nani\ntdf\n"
        "sky\nsky.act\nobjects.def\nroute.nav\n";
    static const unsigned char briefing[] = "globe.bin\r\npic.raw\r\nSynthetic briefing\r\n\x1a";
    static const unsigned char nav[] =
        "4\n6\n-1048576,0,2097152\nspawn\n0,0,8192\n"
        "0\n1,2,3\ntarget\n2\n7\n9\n"
        "1\n4,5,6\ntunnel\nnext.lvl\n;extra\n"
        "3\n7,8,9\ngoal\n";
    static const unsigned char bad_nav[] = "1\n5\n0,0,0\nboss\n";
    static const unsigned char def[] =
        "1\n9,0,100,10,-20,30,base.bin,broke.bin\n"
        "0,0,0\n0,0,0\n0,0,0\n;NewHit\n0\n!NewAtakRet\n0\n"
        "Synthetic base\n#New2ndweapon\n0\n%SFX\nnull\nnull\n"
        "2\n0,100,1000,2000,-3000,0,1,2\n0,0,0,0,0,0,0,0\n";
    static const unsigned char bad_def[] =
        "1\n9,0,100,10,-20,30,base.bin,broke.bin\n"
        "0\n0\n0\n;NewHit\n0\n!NewAtakRet\n0\n"
        "Synthetic base\n#New2ndweapon\n0\n%SFX\nnull\nnull\n"
        "1\n7,100,1000,2000,-3000,0,1,2\n";
    Resource mission_resources[] = {
        {"LEVELS\\ARTIC.LVL", mission_level, sizeof(mission_level) - 1},
        {"DATA\\BRIEF.TXT", briefing, sizeof(briefing) - 1},
        {"DATA\\ROUTE.NAV", nav, sizeof(nav) - 1},
        {"DATA\\OBJECTS.DEF", def, sizeof(def) - 1}
    };
    TvMission mission = {0};
    TvObjects objects = {0};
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
    CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(mission_resources[0])));
    CHECK(tv_mission_load(path, "artic.lvl", &mission));
    CHECK(strcmp(mission.briefing, "Synthetic briefing\n") == 0);
    CHECK(mission.waypoint_count == 4 && mission.waypoints[0].yaw == 8192);
    CHECK(mission.waypoints[1].target_count == 2 && mission.waypoints[1].target_ids[1] == 9);
    CHECK(strcmp(mission.waypoints[2].destination, "next.lvl") == 0);
    CHECK(mission.waypoints[3].type == 3);
    CHECK(tv_world_to_map(mission.waypoints[0].x) == 255.0f);
    CHECK(tv_world_to_map(mission.waypoints[0].z) == 2.0f);
    CHECK(tv_world_to_map(-1) < 256.0);
    CHECK(tv_world_offset_to_map(-1048576, 1048576) == 0.0);
    CHECK(tv_objects_load(path, "ARTIC.LVL", &objects));
    CHECK(objects.definition_count == 1 && objects.object_count == 2);
    CHECK(objects.definitions[0].offset_y == -20);
    CHECK(strcmp(objects.definitions[0].model, "base.bin") == 0);
    CHECK(strcmp(objects.definitions[0].description, "Synthetic base") == 0);
    CHECK(objects.objects[0].x == 1000 && objects.objects[0].z == -3000);
    CHECK(!tv_objects_validate_targets(&objects, &mission));
    mission.waypoints[1].target_ids[0] = 0;
    mission.waypoints[1].target_ids[1] = 1;
    CHECK(tv_objects_validate_targets(&objects, &mission));
    tv_objects_free(&objects);
    tv_mission_free(&mission);
    mission_resources[3].data = bad_def;
    mission_resources[3].size = sizeof(bad_def) - 1;
    CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(mission_resources[0])));
    CHECK(!tv_objects_load(path, "ARTIC.LVL", &objects));
    CHECK(objects.objects == NULL && objects.definitions == NULL);
    mission_resources[2].data = bad_nav;
    mission_resources[2].size = sizeof(bad_nav) - 1;
    CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(mission_resources[0])));
    CHECK(!tv_mission_load(path, "artic.lvl", &mission));
    CHECK(mission.waypoints == NULL && mission.briefing == NULL);
    tiles[123] = 1;
    resources[5].size = 32;
    CHECK(write_pod(path, resources, sizeof(resources) / sizeof(resources[0])));
    CHECK(!tv_terrain_load(path, terrain));
    CHECK(terrain->textures == NULL);
    CHECK(unlink(path) == 0);
    free(terrain);
    return 0;
}
