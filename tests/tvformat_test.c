#include "tv_data.h"
#include "mission.h"
#include "objects.h"
#include "model.h"
#include "tunnel.h"
#include "terrain.h"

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
    unsigned char sky_palette[256 * 3];
    TvMission mission = {0};
    TvObjects objects = {0};
    TvModel model = {0};
    TvTunnelPortals portals = {0};
    TvTunnel tunnel = {0};
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    size_t i;
    CHECK(terrain != NULL);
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
    entry = tv_pod_find(&pod, "ART\\SUNSET.ACT");
    CHECK(entry && entry->size == sizeof(sky_palette));
    CHECK(tv_pod_read_entry("TV/CDROM.POD", entry, sky_palette, sizeof(sky_palette)));
    CHECK(tv_model_load("TV/CDROM.POD", &pod, "icebasee.bin", &model));
    CHECK(model.vertex_count == 134 && model.face_count == 200 && model.scale == 2867);
    CHECK(strcmp(model.faces[0].texture, "GRATE2.RAW") == 0);
    tv_model_free(&model);
    CHECK(tv_model_load("TV/CDROM.POD", &pod, "commlowa.bin", &model));
    CHECK(model.vertex_count == 91 && model.face_count == 147);
    tv_model_free(&model);
    CHECK(tv_model_load("TV/CDROM.POD", &pod, "tank2.bin", &model));
    CHECK(model.vertex_count > 55 && model.scale > 0);
    CHECK(model.vertices[54].x != model.vertices[55].x
          || model.vertices[54].y != model.vertices[55].y
          || model.vertices[54].z != model.vertices[55].z);
    tv_model_free(&model);
    tv_pod_free(&pod);
    CHECK(tv_mission_load("TV/CDROM.POD", "artic.lvl", &mission));
    CHECK(tv_terrain_load_fog("TV/CDROM.POD", "artic.lvl", terrain));
    tv_terrain_apply_sky_palette(terrain, sky_palette);
    CHECK(terrain->palette[255 * 3] == 164 && terrain->palette[255 * 3 + 1] == 161
          && terrain->palette[255 * 3 + 2] == 160);
    for (i = 0; i < 256; ++i) {
        CHECK(terrain->fog[i] == i);
        CHECK(terrain->fog[15 * 256 + i] == 255);
    }
    free(terrain);
    CHECK(strstr(mission.briefing, "OBJECTIVE: Ymir") != NULL);
    CHECK(mission.waypoint_count == 9);
    CHECK(mission.waypoints[0].type == 6 && mission.waypoints[0].x == 6815744);
    CHECK(tv_world_to_map(mission.waypoints[0].z) == 248.5f);
    CHECK(mission.waypoints[1].type == 0 && mission.waypoints[1].target_ids[0] == 5);
    CHECK(mission.waypoints[3].type == 1
          && strcmp(mission.waypoints[3].destination, "artic-t1.lvl") == 0);
    CHECK(mission.waypoints[8].type == 3);
    CHECK(tv_objects_load("TV/CDROM.POD", "artic.lvl", &objects));
    CHECK(tv_tunnel_portals_load("TV/CDROM.POD", "artic.lvl", &portals));
    CHECK(portals.count == 1);
    CHECK(strcmp(portals.portals[0].level, "artic-t1.lvl") == 0);
    CHECK(portals.portals[0].entrance[0] == 28830976);
    CHECK(portals.portals[0].entrance[1] == 1486686);
    CHECK(portals.portals[0].exit[2] == 2659752);
    CHECK(portals.portals[0].entrance_mode == 1 && portals.portals[0].exit_mode == 1);
    CHECK(portals.portals[0].cave_flag == 0);
    CHECK(strcmp(portals.portals[0].entrance_mouth, "icehole.raw") == 0);
    CHECK(tv_tunnel_load("TV/CDROM.POD", portals.portals[0].level, &tunnel));
    CHECK(tunnel.count == 32);
    CHECK(tunnel.segments[0].x0 == 8192 && tunnel.segments[0].y0 == 4096);
    CHECK(tunnel.segments[0].x1 == 8448 && tunnel.segments[0].face_count == 6);
    CHECK(tunnel.segments[0].start_rx == 3072 && tunnel.segments[0].end_ry == 2368);
    CHECK(tunnel.segments[0].faces[0] == 3 && tunnel.segments[0].faces[3] == 2);
    CHECK(tunnel.segments[0].light_mode == 3 && tunnel.segments[0].ambient == 40960);
    CHECK(tunnel.segments[1].x0 == tunnel.segments[0].x1);
    tv_tunnel_free(&tunnel);
    tv_tunnel_portals_free(&portals);
    CHECK(objects.definition_count == 16 && objects.object_count == 476);
    CHECK(strcmp(objects.definitions[0].model, "snowftr.bin") == 0);
    CHECK(objects.definitions[0].logic == 7);
    CHECK(objects.definitions[0].motion_weapon.speed == 1000000);
    CHECK(objects.definitions[0].motion_weapon.turn == 65536);
    CHECK(objects.definitions[0].motion_weapon.fire_interval == 32768);
    CHECK(objects.definitions[0].motion_weapon.shot_damage == 8192);
    CHECK(objects.definitions[0].motion_weapon.shot_type == 6);
    CHECK(objects.definitions[0].attributes[1] == 1);
    CHECK(objects.definitions[0].firing_vertices[0] == 0);
    CHECK(objects.definitions[0].attack_retreat[0] == 32);
    CHECK(objects.definitions[0].attack_retreat[1] == 16);
    CHECK(objects.definitions[0].second_weapon[3] == 2000000);
    CHECK(strcmp(objects.definitions[1].model, "icebrd.bin") == 0);
    CHECK(objects.definitions[1].logic == 7);
    CHECK(objects.definitions[1].motion_weapon.speed == 1200000);
    CHECK(objects.definitions[1].motion_weapon.turn == 50000);
    CHECK(objects.definitions[1].motion_weapon.fire_interval == 32768);
    CHECK(objects.definitions[1].motion_weapon.shot_damage == 8192);
    CHECK(objects.definitions[1].motion_weapon.shot_type == 6);
    CHECK(objects.definitions[1].second_weapon[3] == 2400000);
    CHECK(objects.definitions[14].logic == 10);
    CHECK(strcmp(objects.definitions[14].model, "tank2.bin") == 0);
    CHECK(objects.definitions[14].motion_weapon.turn == 32768);
    CHECK(objects.definitions[14].motion_weapon.fire_interval == 65536);
    CHECK(objects.definitions[14].motion_weapon.shot_damage == 4096);
    CHECK(objects.definitions[14].motion_weapon.shot_type == 0);
    CHECK(objects.definitions[14].firing_vertices[0] == 2);
    CHECK(objects.definitions[14].firing_vertices[1] == 54);
    CHECK(objects.definitions[14].firing_vertices[2] == 55);
    CHECK(objects.definitions[14].second_weapon[3] == 2000000);
    CHECK(objects.definitions[14].second_weapon[1] == 2);
    CHECK(objects.definitions[14].second_weapon[2] == 10);
    CHECK(tv_objects_validate_targets(&objects, &mission));
    CHECK(objects.objects[5].definition == 6 && objects.objects[5].x == 8904312);
    CHECK(strcmp(objects.definitions[6].model, "icebasee.bin") == 0);
    CHECK(strstr(objects.definitions[6].description, "PowerStation") != NULL);
    CHECK(objects.objects[6].definition == 5 && objects.objects[6].z == 9997568);
    CHECK(strcmp(objects.definitions[5].model, "commlowa.bin") == 0);
    tv_objects_free(&objects);
    tv_mission_free(&mission);
    CHECK(tv_mission_load("TV/CDROM.POD", "canyon.lvl", &mission));
    CHECK(mission.waypoint_count == 6 && mission.waypoints[1].type == 2);
    tv_mission_free(&mission);
    CHECK(tv_mission_load("TV/CDROM.POD", "artic3.lvl", &mission));
    CHECK(mission.waypoint_count == 8 && mission.waypoints[4].target_count == 2);
    tv_mission_free(&mission);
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
