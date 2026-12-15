#include "terrain.h"
#include "mission.h"
#include "objects.h"
#include "tunnel.h"

#include <stdio.h>
#include <math.h>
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

static int test_natural_ground(const char *name)
{
    if (!strncmp(name, "ART\\", 4)) name += 4;
    return !strncmp(name, "MARK", 4);
}

int main(void)
{
    tv_terrain_set_ground_predicate(test_natural_ground);
    static const unsigned char level[] = "4\r\ninfo.txt\r\nmap.raw\r\nmap.clr\r\npal.act\r\nmap.tex\r\n";
    static const unsigned char list[] = "2\r\nmark0.raw\r\napanel1.raw\r\n";
    unsigned char map[65536] = {0}, tiles[65536] = {0};
    unsigned char palette[768] = {0}, one[4096] = {0}, two[65536] = {0};
    Resource resources[] = {
        {"LEVELS\\ARTIC.LVL", level, sizeof(level) - 1},
        {"DATA\\MAP.RAW", map, sizeof(map)}, {"DATA\\MAP.CLR", tiles, sizeof(tiles)},
        {"ART\\PAL.ACT", palette, sizeof(palette)},
        {"DATA\\MAP.TEX", list, sizeof(list) - 1},
        {"ART\\MARK0.RAW", one, sizeof(one)}, {"ART\\APANEL1.RAW", two, sizeof(two)}
    };
    static const unsigned char mission_level[] =
        "4\nbrief.txt\nmap.raw\nmap.clr\npal.act\nmap.tex\nqke\npup\nani\ntdf\n"
        "sky\nsky.act\nobjects.def\nroute.nav\n";
    static const unsigned char fog_level[] =
        "4\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\ncustom.fog\n";
    unsigned char fog[TV_FOG_LEVELS * TV_PALETTE_SIZE] = {0};
    Resource fog_resources[] = {
        {"LEVELS\\OTHER.LVL", fog_level, sizeof(fog_level) - 1},
        {"FOG\\CUSTOM.FOG", fog, sizeof(fog)}
    };
    static const unsigned char briefing[] = "globe.bin\r\npic.raw\r\nSynthetic briefing\r\n\x1a";
    static const unsigned char nav[] =
        "4\n6\n-1048576,0,2097152\nspawn\n0,0,8192\n"
        "0\n1,2,3\ntarget\n2\n7\n9\n"
        "1\n4,5,6\ntunnel\nnext.lvl\n;extra\n"
        "3\n7,8,9\ngoal\n";
    static const unsigned char bad_nav[] = "1\n5\n0,0,0\nboss\n";
    static const unsigned char portal_level[] = "4\nx\nx\nx\nx\nx\nx\nx\nx\nlinks.tdf\n";
    static const unsigned char tunnel_level[] = "1\nx\nhall.tnl\n";
    static const unsigned char links[] =
        "1\nhall.lvl\n1,2,-3\n4,5,6\n1\nwall.raw\nhole.raw\n"
        "0\nwall.raw\nhole.raw\n1\n";
    static const unsigned char hall[] =
        "1\n0,0,10,20,4\n0,65536,0\n8,9\n0,65536\n10,11\n"
        "100\n-1\n0\n2\n3\n1\n2\n3\n4\n5\n6\n7\n";
    static const unsigned char bad_hall[] =
        "1\n0,0,10,20,9\n";
    static const unsigned char bad_links[] = "1\nhall.lvl\n1,2,3,4\n";
    Resource tunnel_resources[] = {
        {"LEVELS\\ARTIC.LVL", portal_level, sizeof(portal_level) - 1},
        {"DATA\\LINKS.TDF", links, sizeof(links) - 1},
        {"LEVELS\\HALL.LVL", tunnel_level, sizeof(tunnel_level) - 1},
        {"DATA\\HALL.TNL", hall, sizeof(hall) - 1}
    };
#define DEF_PREFIX "1\n7,0,100,10,-20,30,base.bin,broke.bin\n"
#define DEF_REST \
        "1,2,-3,4\n2,10,11,0,0,0,0,0,0\n;NewHit\n" \
        "1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17\n" \
        "!NewAtakRet\n32,16,1,0\nSynthetic base\n" \
        "#New2ndweapon\n0,2,10,2000000\n%SFX\nshot.wav\nnull\n"
    static const unsigned char def[] = DEF_PREFIX
        "1000000,65536,32768,8192,6\n" DEF_REST
        "2\n0,100,1000,2000,-3000,0,1,2\n0,0,0,0,0,0,0,0\n";
    static const unsigned char bad_def[] = DEF_PREFIX
        "1000000,65536,32768,8192,6\n" DEF_REST
        "1\n7,100,1000,2000,-3000,0,1,2\n";
    static const unsigned char bad_short[] = DEF_PREFIX
        "1000000,65536,32768,8192\n" DEF_REST "0\n";
    static const unsigned char bad_extra[] = DEF_PREFIX
        "1000000,65536,32768,8192,6,7\n" DEF_REST "0\n";
    static const unsigned char bad_trailing_comma[] = DEF_PREFIX
        "1000000,65536,32768,8192,6,\n" DEF_REST "0\n";
    static const unsigned char bad_value[] = DEF_PREFIX
        "1000000,65536,not-a-number,8192,6\n" DEF_REST "0\n";
    static const unsigned char bad_overflow[] = DEF_PREFIX
        "2147483648,65536,32768,8192,6\n" DEF_REST "0\n";
#undef DEF_PREFIX
#undef DEF_REST
    Resource mission_resources[] = {
        {"LEVELS\\ARTIC.LVL", mission_level, sizeof(mission_level) - 1},
        {"DATA\\BRIEF.TXT", briefing, sizeof(briefing) - 1},
        {"DATA\\ROUTE.NAV", nav, sizeof(nav) - 1},
        {"DATA\\OBJECTS.DEF", def, sizeof(def) - 1}
    };
    TvMission mission = {0};
    TvObjects objects = {0};
    TvTunnelPortals portals = {0};
    TvTunnel tunnel = {0};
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
    CHECK(!terrain->texture_sources[0] && terrain->texture_sources[1]);
    CHECK(!strcmp(terrain->texture_names[0], "ART\\MARK0.RAW"));
    CHECK(!strcmp(terrain->texture_names[1], "ART\\APANEL1.RAW"));
    CHECK(!memcmp(terrain->texture_sources[1], two, sizeof(two)));
    {
        unsigned char sky_palette[768] = {0};
        size_t index;
        for (index = 0; index < 48; ++index) sky_palette[192 * 3 + index] = (unsigned char)(index + 1);
        tv_terrain_apply_sky_palette(terrain, sky_palette);
        CHECK(terrain->palette[3] == 137);
        CHECK(memcmp(terrain->palette + 240 * 3, sky_palette + 192 * 3, 48) == 0);
    }
    tv_terrain_free(terrain);
    CHECK(!terrain->texture_sources[1] && !terrain->textures && !terrain->texture_count);
    {
        double dx, dz, x = .375, z = .3125, epsilon = 1e-5;
        CHECK(tv_terrain_load(path, terrain));
        CHECK(terrain->heights[123] == 77 && terrain->tiles[123] == 1);
        terrain->heights[TV_MAP_SIZE + 1] = 128;
        /* Cell (123, 0) uses the constructed APANEL1 texture; give it uneven
           corners so its faceted surface differs from a rounded one. */
        terrain->heights[124] = 200;
        terrain->heights[TV_MAP_SIZE + 123] = 50;
        terrain->heights[TV_MAP_SIZE + 124] = 230;
        double old_center = tv_terrain_height(terrain, .5, .5);
        CHECK(tv_terrain_smooth(terrain));
        CHECK(tv_terrain_height(terrain, 1, 1) == 4);
        CHECK(tv_terrain_height(terrain, .5, .5) > old_center);
        {
            double rounded = tv_terrain_height(terrain, .5, .5);
            float *cache = terrain->smooth_heights;
            terrain->smooth_enabled = 0;
            CHECK(tv_terrain_height(terrain, .5, .5) == old_center);
            terrain->smooth_enabled = 1;
            CHECK(terrain->smooth_heights == cache);
            CHECK(tv_terrain_height(terrain, .5, .5) == rounded);
        }
        for (int j = 0; j <= 4; ++j) for (int i = 0; i <= 4; ++i) {
            double height = tv_terrain_height(terrain, i / 4.0, j / 4.0);
            CHECK(height >= 0 && height <= 4);
        }
        CHECK(fabs(tv_terrain_height(terrain, x, z)
                   - tv_terrain_height(terrain, x + TV_MAP_SIZE, z - TV_MAP_SIZE)) < 1e-8);
        {
            /* Constructed tiles keep the original two-triangle facet surface. */
            double plain;
            CHECK(tv_terrain_height(terrain, 123, 0) == 77 / 32.0);
            CHECK(tv_terrain_height(terrain, 123.5, 0.5) == 125 / 32.0);
            terrain->smooth_enabled = 0;
            plain = tv_terrain_height(terrain, 123.5, 0.5);
            terrain->smooth_enabled = 1;
            CHECK(plain == 125 / 32.0);
            CHECK(tv_terrain_height(terrain, 123.5, 0.5) == plain);
        }
        {
            size_t stride = TV_MAP_SIZE * TV_TERRAIN_SUBDIVISIONS;
            double a = terrain->smooth_heights[stride + 1];
            double b = terrain->smooth_heights[stride + 2];
            double c = terrain->smooth_heights[2 * stride + 1];
            CHECK(fabs(tv_terrain_height(terrain, x, z) - (a + .5 * (b - a) + .25 * (c - a))) < 1e-8);
        }
        tv_terrain_gradient(terrain, x, z, &dx, &dz);
        CHECK(fabs(dx - (tv_terrain_height(terrain, x + epsilon, z)
                         - tv_terrain_height(terrain, x - epsilon, z)) / (2 * epsilon)) < 1e-6);
        CHECK(fabs(dz - (tv_terrain_height(terrain, x, z + epsilon)
                         - tv_terrain_height(terrain, x, z - epsilon)) / (2 * epsilon)) < 1e-6);
        tv_terrain_free(terrain);
    }

    fog[256 + 42] = 123;
    CHECK(write_pod(path, fog_resources, sizeof(fog_resources) / sizeof(fog_resources[0])));
    CHECK(tv_terrain_load_fog(path, "other.lvl", terrain));
    CHECK(terrain->atmosphere.enabled);
    CHECK(terrain->fog[256 + 42] == 123);
    fog_resources[1].size--;
    CHECK(write_pod(path, fog_resources, sizeof(fog_resources) / sizeof(fog_resources[0])));
    CHECK(!tv_terrain_load_fog(path, "other.lvl", terrain));
    fog_resources[1].size++;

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
    CHECK(objects.definitions[0].logic == 7);
    CHECK(objects.definitions[0].motion_weapon.speed == 1000000);
    CHECK(objects.definitions[0].motion_weapon.turn == 65536);
    CHECK(objects.definitions[0].motion_weapon.fire_interval == 32768);
    CHECK(objects.definitions[0].motion_weapon.shot_damage == 8192);
    CHECK(objects.definitions[0].motion_weapon.shot_type == 6);
    CHECK(objects.definitions[0].attributes[2] == -3);
    CHECK(objects.definitions[0].firing_vertices[0] == 2);
    CHECK(objects.definitions[0].firing_vertices[2] == 11);
    CHECK(objects.definitions[0].hit_parameters[16] == 17);
    CHECK(objects.definitions[0].attack_retreat[0] == 32);
    CHECK(objects.definitions[0].attack_retreat[2] == 1);
    CHECK(objects.definitions[0].second_weapon[1] == 2);
    CHECK(objects.definitions[0].second_weapon[3] == 2000000);
    CHECK(strcmp(objects.definitions[0].sound_effects[0], "shot.wav") == 0);
    CHECK(strcmp(objects.definitions[0].sound_effects[1], "null") == 0);
    CHECK(strcmp(objects.definitions[0].model, "base.bin") == 0);
    CHECK(strcmp(objects.definitions[0].description, "Synthetic base") == 0);
    CHECK(objects.objects[0].x == 1000 && objects.objects[0].z == -3000);
    CHECK(!tv_objects_validate_targets(&objects, &mission));
    mission.waypoints[1].target_ids[0] = 0;
    mission.waypoints[1].target_ids[1] = 1;
    CHECK(tv_objects_validate_targets(&objects, &mission));
    {
        static const unsigned char boss_nav[] =
            "3\n5\n1,2,3\nboss\n0\nboss.mod\n;place4\n!NewH\n1\n1\n"
            "5\n4,5,6\nsecond\n1\nhit.mod\n;place4\n"
            "3\n7,8,9\ngoal\n";
        static const unsigned char invalid_boss_nav[] =
            "1\n5\n0,0,0\nboss\n0\nboss.mod\n;place4\n!NewH\n2\n1\n";
        mission_resources[2].data = boss_nav;
        mission_resources[2].size = sizeof(boss_nav) - 1;
        CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(*mission_resources)));
        TvMission boss_mission = {0};
        CHECK(tv_mission_load(path, "ARTIC.LVL", &boss_mission));
        CHECK(boss_mission.waypoint_count == 3 && boss_mission.waypoints[0].boss_id == 0);
        CHECK(!strcmp(boss_mission.waypoints[0].boss_music, "boss.mod"));
        CHECK(boss_mission.waypoints[0].target_count == 1 && boss_mission.waypoints[0].target_ids[0] == 1);
        CHECK(boss_mission.waypoints[1].type == 5 && boss_mission.waypoints[1].target_count == 0);
        CHECK(boss_mission.waypoints[2].type == 3);
        CHECK(tv_objects_validate_targets(&objects, &boss_mission));
        boss_mission.waypoints[0].boss_id = 2;
        CHECK(!tv_objects_validate_targets(&objects, &boss_mission));
        boss_mission.waypoints[0].boss_id = 0;
        boss_mission.waypoints[0].target_ids[0] = 2;
        CHECK(!tv_objects_validate_targets(&objects, &boss_mission));
        tv_mission_free(&boss_mission);
        mission_resources[2].data = invalid_boss_nav;
        mission_resources[2].size = sizeof(invalid_boss_nav) - 1;
        CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(*mission_resources)));
        CHECK(!tv_mission_load(path, "ARTIC.LVL", &boss_mission));
        mission_resources[2].data = nav;
        mission_resources[2].size = sizeof(nav) - 1;
    }
    tv_objects_free(&objects);
    {
        static const unsigned char legacy[] = "1\n7,0,100,10,-20,30,base.bin,broke.bin\n"
            "1000000,65536,32768,8192,6\n"
            "1,2,-3,4\n2,10,11,0,0\nLegacy base\n0\n";
        static const unsigned char middle[] = "1\n7,0,100,10,-20,30,base.bin,broke.bin\n"
            "1000000,65536,32768,8192,6\n"
            "1,2,-3,4\n2,10,11,0,0\n;NewHit\n1,10,65536,0,0,0,0,0,0\n"
            "!NewAtakRet\n40,20,0,0\nMiddle base\n#New2ndweapon\n0,1,2,3000000\n0\n";
        const Resource variants[] = {
            {"DATA\\OBJECTS.DEF", legacy, sizeof(legacy) - 1},
            {"DATA\\OBJECTS.DEF", middle, sizeof(middle) - 1}
        };
        for (size_t i = 0; i < sizeof(variants) / sizeof(*variants); ++i) {
            mission_resources[3] = variants[i];
            CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(*mission_resources)));
            CHECK(tv_objects_load(path, "ARTIC.LVL", &objects));
            CHECK(objects.definition_count == 1 && !objects.object_count);
            CHECK(objects.definitions[0].firing_vertices[2] == 11);
            CHECK(objects.definitions[0].firing_vertices[8] == 0);
            CHECK(objects.definitions[0].attack_retreat[0] == (i ? 40 : 32));
            CHECK(objects.definitions[0].second_weapon[3] == (i ? 3000000 : 2000000));
            CHECK(!strcmp(objects.definitions[0].sound_effects[0], "null"));
            CHECK(objects.definitions[0].hit_parameters[16] == 0);
            if (i) CHECK(objects.definitions[0].hit_parameters[2] == 65536);
            tv_objects_free(&objects);
            mission_resources[3].size -= 2;
            CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(*mission_resources)));
            CHECK(!tv_objects_load(path, "ARTIC.LVL", &objects));
            CHECK(!objects.definitions && !objects.objects);
        }
        mission_resources[3] = (Resource){"DATA\\OBJECTS.DEF", def, sizeof(def) - 1};
    }
    tv_mission_free(&mission);
    {
        unsigned char optional_briefing[sizeof(mission_level)];
        memcpy(optional_briefing, mission_level, sizeof(mission_level));
        memcpy(optional_briefing + 2, "NULL.TXT\n", 9);
        memmove(optional_briefing + 11, mission_level + 12, sizeof(mission_level) - 12);
        mission_resources[0].data = optional_briefing;
        mission_resources[0].size = sizeof(mission_level) - 2;
        CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(*mission_resources)));
        CHECK(tv_mission_load(path, "ARTIC.LVL", &mission));
        CHECK(mission.briefing && !mission.briefing[0] && mission.waypoint_count == 4);
        tv_mission_free(&mission);
        memcpy(optional_briefing, mission_level, sizeof(mission_level));
        memcpy(optional_briefing + 2, "other.txt", 9);
        mission_resources[0].size = sizeof(mission_level) - 1;
        CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(*mission_resources)));
        CHECK(!tv_mission_load(path, "ARTIC.LVL", &mission));
        CHECK(!mission.briefing && !mission.waypoints);
        mission_resources[0] = (Resource){"LEVELS\\ARTIC.LVL", mission_level, sizeof(mission_level) - 1};
    }
    mission_resources[3].data = bad_def;
    mission_resources[3].size = sizeof(bad_def) - 1;
    CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(mission_resources[0])));
    CHECK(!tv_objects_load(path, "ARTIC.LVL", &objects));
    CHECK(objects.objects == NULL && objects.definitions == NULL);
    {
        const Resource invalid[] = {
            {"DATA\\OBJECTS.DEF", bad_short, sizeof(bad_short) - 1},
            {"DATA\\OBJECTS.DEF", bad_extra, sizeof(bad_extra) - 1},
            {"DATA\\OBJECTS.DEF", bad_trailing_comma, sizeof(bad_trailing_comma) - 1},
            {"DATA\\OBJECTS.DEF", bad_value, sizeof(bad_value) - 1},
            {"DATA\\OBJECTS.DEF", bad_overflow, sizeof(bad_overflow) - 1}
        };
        size_t i;
        for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
            mission_resources[3] = invalid[i];
            CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(mission_resources[0])));
            CHECK(!tv_objects_load(path, "ARTIC.LVL", &objects));
            CHECK(objects.objects == NULL && objects.definitions == NULL);
        }
    }
    {
        const char *sections[] = {";NewHit\n", "!NewAtakRet\n", "#New2ndweapon\n"};
        unsigned char invalid_def[sizeof(def)];
        size_t i;
        mission_resources[3].data = invalid_def;
        mission_resources[3].size = sizeof(def) - 1;
        for (i = 0; i < sizeof(sections) / sizeof(sections[0]); ++i) {
            char *value;
            memcpy(invalid_def, def, sizeof(def));
            value = strstr((char *)invalid_def, sections[i]);
            CHECK(value != NULL);
            value[strlen(sections[i])] = 'x';
            CHECK(write_pod(path, mission_resources, sizeof(mission_resources) / sizeof(mission_resources[0])));
            CHECK(!tv_objects_load(path, "ARTIC.LVL", &objects));
            CHECK(objects.objects == NULL && objects.definitions == NULL);
        }
        mission_resources[3].data = def;
        mission_resources[3].size = sizeof(def) - 1;
    }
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
    CHECK(write_pod(path, tunnel_resources, sizeof(tunnel_resources) / sizeof(tunnel_resources[0])));
    CHECK(tv_tunnel_portals_load(path, "artic.lvl", &portals));
    CHECK(portals.count == 1 && portals.portals[0].entrance[2] == -3);
    CHECK(portals.portals[0].cave_flag == 1 && portals.portals[0].exit_mode == 0);
    CHECK(strcmp(portals.portals[0].level, "hall.lvl") == 0);
    CHECK(tv_tunnel_load(path, portals.portals[0].level, &tunnel));
    CHECK(tunnel.count == 1 && tunnel.segments[0].face_count == 4);
    CHECK(tunnel.segments[0].faces[3] == 4 && tunnel.segments[0].ambient == 7);
    tv_tunnel_free(&tunnel);
    tv_tunnel_portals_free(&portals);
    tunnel_resources[3].data = bad_hall; tunnel_resources[3].size = sizeof(bad_hall) - 1;
    CHECK(write_pod(path, tunnel_resources, sizeof(tunnel_resources) / sizeof(tunnel_resources[0])));
    CHECK(!tv_tunnel_load(path, "hall.lvl", &tunnel) && tunnel.segments == NULL);
    tunnel_resources[1].data = bad_links; tunnel_resources[1].size = sizeof(bad_links) - 1;
    CHECK(write_pod(path, tunnel_resources, sizeof(tunnel_resources) / sizeof(tunnel_resources[0])));
    CHECK(!tv_tunnel_portals_load(path, "artic.lvl", &portals) && portals.portals == NULL);
    CHECK(unlink(path) == 0);
    free(terrain);
    return 0;
}
