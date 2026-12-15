#include "savegame.h"
#include "scores.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

static int32_t read_le32(const unsigned char *p)
{
    uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8)
               | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int32_t)v;
}

static void write_le32(unsigned char *p, int32_t value)
{
    uint32_t v = (uint32_t)value;
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
    p[2] = (unsigned char)((v >> 16) & 0xffu);
    p[3] = (unsigned char)((v >> 24) & 0xffu);
}

static int test_roundtrip_and_dos_offsets(const char *dir)
{
    TvVoxEntry ep1_entries[3] = {
        {.episode = 4, .sector = 1, .level_name = "DESERT.LVL"},
        {.episode = 4, .sector = 2, .level_name = "DESERT3.LVL"},
        {.episode = 4, .sector = 3, .level_name = "DESERT6.LVL"}
    };
    TvCampaign campaign = {
        .episodes = {[1] = {.entries = ep1_entries, .entry_count = 3}},
        .episode = 1,
        .level = 1
    };
    TvObjectDefinition defs[2] = {
        {.logic = 1, .offset_x = 1024, .offset_y = 2048, .offset_z = 4096},
        {.logic = 18}
    };
    TvObject objs[3] = {
        {.definition = 0, .strength = 0, .initial_strength = 400, .destroyed = 1,
         .x = 10 * 1048576, .y = 2 * 1048576, .z = 20 * 1048576},
        {.definition = 0, .strength = 250, .initial_strength = 500, .destroyed = 1,
         .x = 30 * 1048576, .y = 1 * 1048576, .z = 40 * 1048576},
        {.definition = 1, .strength = 180, .initial_strength = 300, .destroyed = 0,
         .x = 50 * 1048576, .y = 3 * 1048576, .z = 60 * 1048576}
    };
    TvObjects objects = {.definitions = defs, .definition_count = 2,
                         .objects = objs, .object_count = 3};
    TvFighter fighters[3] = {0};
    fighters[2] = (TvFighter){.enabled = 1, .x = 52.5, .y = 3.25, .z = 63.75,
                              .yaw = 1.5, .pitch = -0.25, .roll = 0.125};
    TvPickup pup_items[2] = {
        {.x = 12.5, .y = 1.5, .z = 22.25, .radius = 0.25, .type = 6, .active = 1},
        {.x = 18.0, .y = 2.0, .z = 28.0,  .radius = 0.25, .type = 2, .active = 0}
    };
    TvPickups pickups = {.items = pup_items, .count = 2};
    TvWaypoint waypoints[4] = {{.type = 6}, {.type = 0}, {.type = 2}, {.type = 3}};
    TvMission mission = {.waypoints = waypoints, .waypoint_count = 4};
    TvRoute route = {0};
    CHECK(tv_route_init(&route, &mission));
    route.waypoint = 2;

    TvFlightCamera cam = {.x = 114.25, .y = 4.5, .z = 203.75,
                          .yaw = 2.1, .pitch = 0.3, .roll = -0.2};
    TvPlayerHealth health = {.shields = 41234, .difficulty = TV_DIFFICULTY_HARD, .invulnerable = 0};
    TvPlayerWeapon weapon = {
        .selected = TV_GUN_ION,
        .pac_ammo = 150, .pac_mode = 2,
        .ion_ammo = 85,
        .rtl_ammo = -1, .rtl_mode = 1,
        .mam_ammo = 30, .sad_ammo = 12, .swt_ammo = 8, .dam_ammo = 1
    };
    TvAfterburner burner = {.fuel = 95};
    unsigned char found_tunnels[3] = {1, 0, 1};

    TvSaveState captured;
    tv_savegame_capture(&captured, &campaign, "Maverick", "Iceman", "Mid Desert Run",
                        TV_DIFFICULTY_HARD, &cam, 0.75, 1, &health, &weapon, &burner,
                        &route, &objects, fighters, NULL, &pickups, found_tunnels, 3, "DESERT.MOD");

    char path[1024];
    tv_savegame_slot_path(dir, 2, path, sizeof(path));
    CHECK(tv_savegame_write_file(path, &captured));

    /* Verify exact DOS file size and byte offsets directly from disk. */
    FILE *fp = fopen(path, "rb");
    CHECK(fp != NULL);
    unsigned char *raw = malloc(TV_SAVE_FILE_SIZE + 16);
    CHECK(raw != NULL);
    size_t nread = fread(raw, 1, TV_SAVE_FILE_SIZE + 16, fp);
    fclose(fp);
    CHECK(nread == TV_SAVE_FILE_SIZE);
    CHECK(!strcmp((const char *)(raw + 0x00), "Maverick"));
    CHECK(!strcmp((const char *)(raw + 0x14), "Iceman"));
    CHECK(!strcmp((const char *)(raw + 0x28), "Mid Desert Run"));
    CHECK(!strcmp((const char *)(raw + 0x3c), "retail1.vox"));
    CHECK(read_le32(raw + 0x64) == 1);
    CHECK(read_le32(raw + 0x68) == 4);
    CHECK(read_le32(raw + 0x6c) == 2);
    CHECK(read_le32(raw + 0x1e240) == 41234);   /* shields */
    CHECK(read_le32(raw + 0x1e244) == 2);       /* waypoint */
    CHECK(read_le32(raw + 0x1e25c) == 2);       /* Hard = DOS 2 */
    CHECK(read_le32(raw + 0x1e260) == 3);       /* object count */
    CHECK(read_le32(raw + 0x1e264) == 2);       /* pickup count */
    CHECK(read_le32(raw + 0x1e23c) == 2);       /* ION = DOS weapon 2 */
    CHECK(read_le32(raw + 0x1cf40 + 22 * 8) == 95); /* FLY = afterburner fuel */
    CHECK(((uint32_t)read_le32(raw + 0x1d898 + 0x0c) & 0x80000000u) == 0u);
    CHECK(((uint32_t)read_le32(raw + 0x1d898 + 0x18 + 0x0c) & 0x80000000u) != 0u);
    CHECK(!strcmp((const char *)(raw + 0x1e278 + 0x16c), "DESERT.MOD"));
    CHECK(read_le32(raw + 0x1e618 + 0) == 1);
    CHECK(read_le32(raw + 0x1e618 + 4) == 0);
    CHECK(read_le32(raw + 0x1e618 + 8) == 1);
    free(raw);

    /* Read back and apply onto a fresh level state. */
    TvSaveState loaded;
    CHECK(tv_savegame_read_file(path, &loaded));
    CHECK(loaded.info.episode == 1 && loaded.info.level_index == 1);
    CHECK(loaded.info.planet == 4 && loaded.info.stage == 2);

    TvFlightCamera cam2 = {0};
    double speed2 = 0;
    int third2 = 0;
    TvPlayerHealth health2 = {0};
    TvPlayerWeapon weapon2 = {0};
    TvAfterburner burner2 = {0};
    TvRoute route2 = {0};
    CHECK(tv_route_init(&route2, &mission));
    TvObject objs2[3] = {
        {.definition = 0, .strength = 400, .initial_strength = 400, .destroyed = 0},
        {.definition = 0, .strength = 500, .initial_strength = 500, .destroyed = 0},
        {.definition = 1, .strength = 300, .initial_strength = 300, .destroyed = 0}
    };
    TvObjects objects2 = {.definitions = defs, .definition_count = 2,
                          .objects = objs2, .object_count = 3};
    TvFighter fighters2[3] = {[2] = {.enabled = 1}};
    TvPickups pickups2 = {0};
    unsigned char tunnels2[3] = {0};
    unsigned tunnels_found2 = 0;

    CHECK(tv_savegame_apply(&loaded, &cam2, &speed2, &third2, &health2, &weapon2, &burner2,
                            &route2, &mission, &objects2, fighters2, NULL, &pickups2, NULL,
                            NULL, tunnels2, 3, &tunnels_found2));

    CHECK(fabs(cam2.x - cam.x) < 1e-4 && fabs(cam2.y - cam.y) < 1e-4 && fabs(cam2.z - cam.z) < 1e-4);
    CHECK(fabs(cam2.yaw - cam.yaw) < 1e-3 && fabs(cam2.pitch - cam.pitch) < 1e-3 && fabs(cam2.roll - cam.roll) < 1e-3);
    CHECK(fabs(speed2 - 0.75) < 1e-3 && third2 == 1);
    CHECK(health2.shields == 41234 && health2.difficulty == TV_DIFFICULTY_HARD);
    CHECK(weapon2.selected == TV_GUN_ION && weapon2.pac_ammo == 150 && weapon2.pac_mode == 2);
    CHECK(weapon2.ion_ammo == 85 && weapon2.rtl_ammo == -1 && weapon2.rtl_mode == 1);
    CHECK(weapon2.mam_ammo == 30 && weapon2.sad_ammo == 12 && weapon2.swt_ammo == 8 && weapon2.dam_ammo == 1);
    CHECK(burner2.fuel == 95);
    CHECK(route2.waypoint == 2 && route2.completed[0] == 1 && route2.completed[1] == 1 && route2.completed[2] == 0);
    CHECK(objs2[0].strength == 0 && objs2[0].destroyed == 1);
    CHECK(objs2[1].strength == 250 && objs2[1].destroyed == 1);
    CHECK(objs2[2].strength == 180 && objs2[2].destroyed == 0 && fighters2[2].enabled == 1);
    CHECK(fabs(fighters2[2].x - 52.5) < 1e-4 && fabs(fighters2[2].z - 63.75) < 1e-4);
    CHECK(pickups2.count == 2 && pickups2.items[0].active == 1 && pickups2.items[1].active == 0);
    CHECK(tunnels2[0] == 1 && tunnels2[1] == 0 && tunnels2[2] == 1 && tunnels_found2 == 2);

    tv_pickups_free(&pickups2);
    tv_route_free(&route);
    tv_route_free(&route2);
    return 0;
}

static int test_synthetic_dos_save_and_fallback(const char *primary, const char *fallback)
{
    /* Synthesize a genuine DOS save5.dat inside fallback_dir (e.g. TV/). */
    unsigned char *raw = calloc(1, TV_SAVE_FILE_SIZE);
    CHECK(raw != NULL);
    strcpy((char *)(raw + 0x00), "DOS PILOT");
    strcpy((char *)(raw + 0x14), "VIPER");
    strcpy((char *)(raw + 0x28), "BEFORE BOSS");
    strcpy((char *)(raw + 0x3c), "RETAIL2.VOX");
    write_le32(raw + 0x64, 2);      /* level index 2 */
    write_le32(raw + 0x68, 7);      /* planet 7 */
    write_le32(raw + 0x6c, 3);      /* stage 3 */
    write_le32(raw + 0x1e1f8 + 0, 80 * 1048576);
    write_le32(raw + 0x1e1f8 + 4, 5 * 1048576);
    write_le32(raw + 0x1e1f8 + 8, 120 * 1048576);
    write_le32(raw + 0x1e23c, 18);  /* MAM */
    write_le32(raw + 0x1e240, 50000);
    write_le32(raw + 0x1e244, 4);
    write_le32(raw + 0x1e25c, 0);   /* DOS 0 = Easy */
    write_le32(raw + 0x1cf40 + 18 * 8, 40);
    write_le32(raw + 0x1cf40 + 22 * 8, 120);

    char dos_path[1024];
    tv_savegame_slot_path(fallback, 5, dos_path, sizeof(dos_path));
    FILE *fp = fopen(dos_path, "wb");
    CHECK(fp != NULL);
    CHECK(fwrite(raw, 1, TV_SAVE_FILE_SIZE, fp) == TV_SAVE_FILE_SIZE);
    fclose(fp);
    free(raw);

    TvSaveSlotInfo slots[TV_SAVE_SLOTS];
    tv_savegame_list(primary, fallback, slots);
    CHECK(slots[2].occupied && !strcmp(slots[2].description, "Mid Desert Run"));
    CHECK(slots[5].occupied && !strcmp(slots[5].pilot_name, "DOS PILOT"));
    CHECK(slots[5].episode == 2 && slots[5].level_index == 2 && slots[5].planet == 7 && slots[5].stage == 3);
    CHECK(!slots[0].occupied && !slots[7].occupied);

    char resolved[1024];
    CHECK(tv_savegame_resolve_read(primary, fallback, 5, resolved, sizeof(resolved)));
    TvSaveState state;
    CHECK(tv_savegame_read_file(resolved, &state));
    CHECK(state.difficulty == TV_DIFFICULTY_EASY);
    CHECK(state.selected_weapon == TV_GUN_MAM && state.mam_ammo == 40 && state.afterburner_fuel == 120);
    CHECK(state.shields == 50000 && state.waypoint == 4);
    CHECK(fabs(state.x - 80.0) < 1e-4 && fabs(state.y - 5.0) < 1e-4 && fabs(state.z - 120.0) < 1e-4);

    CHECK(tv_savegame_delete(primary, fallback, 5));
    tv_savegame_list(primary, fallback, slots);
    CHECK(!slots[5].occupied);
    return 0;
}

static int test_score_table_dos_format(const char *primary, const char *fallback)
{
    TvScoreTable table;
    tv_scores_load(primary, fallback, &table);
    CHECK(!strcmp(table.entries[0].callsign, "Ice Man") && table.entries[0].score == 5);
    CHECK(!strcmp(table.entries[4].callsign, "Wolverine") && table.entries[4].score == 1);
    CHECK(tv_scores_compute(12, 8, 3) == 17);

    /* New #1 high score shifts existing entries down. */
    CHECK(tv_scores_submit(&table, "Ace Pilot", "Viper", 12, 8, 3) == 0);
    CHECK(!strcmp(table.entries[0].callsign, "Viper") && table.entries[0].score == 17);
    CHECK(!strcmp(table.entries[1].callsign, "Ice Man") && table.entries[1].score == 5);
    SDL_strlcpy(table.wisdom, "Fly fast!", sizeof(table.wisdom));
    CHECK(tv_scores_save(primary, &table));

    /* Verify exact 310-byte DOS score.dat file size on disk. */
    char path[1024];
    tv_scores_path(primary, path, sizeof(path));
    FILE *fp = fopen(path, "rb");
    CHECK(fp != NULL);
    unsigned char raw[TV_SCORE_FILE_SIZE + 8];
    size_t got = fread(raw, 1, sizeof(raw), fp);
    fclose(fp);
    CHECK(got == TV_SCORE_FILE_SIZE);
    CHECK(!strcmp((const char *)raw, "Fly fast!"));
    CHECK(!strcmp((const char *)(raw + 30 + 0x14), "Viper"));
    CHECK(read_le32(raw + 30 + 0x34) == 17);

    /* Reload from disk and test middle-rank insertion + non-qualifying score. */
    TvScoreTable reloaded;
    tv_scores_load(primary, fallback, &reloaded);
    CHECK(!strcmp(reloaded.wisdom, "Fly fast!"));
    CHECK(!strcmp(reloaded.entries[0].callsign, "Viper") && reloaded.entries[0].score == 17);
    CHECK(tv_scores_submit(&reloaded, "Beta", "Hawk", 5, 5, 2) == 1);
    CHECK(reloaded.entries[1].score == 8 && !strcmp(reloaded.entries[2].callsign, "Ice Man"));
    CHECK(tv_scores_submit(&reloaded, "Zero", "Newbie", 1, 0, 1) == -1);

    /* Case-insensitive loading: uppercase SCORE.DAT and SAVE6.DAT copied from MS-DOS. */
    {
        char upper_score[1024], upper_save[1024], resolved[1024];
        snprintf(upper_score, sizeof(upper_score), "%s/SCORE.DAT", primary);
        CHECK(rename(path, upper_score) == 0);
        TvScoreTable from_upper;
        tv_scores_load(primary, fallback, &from_upper);
        CHECK(!strcmp(from_upper.wisdom, "Fly fast!"));
        CHECK(!strcmp(from_upper.entries[0].callsign, "Viper") && from_upper.entries[0].score == 17);
        remove(upper_score);

        unsigned char dummy_hdr[TV_SAVE_HEADER_SIZE];
        memset(dummy_hdr, 0, sizeof(dummy_hdr));
        strcpy((char *)(dummy_hdr + 0x28), "DOS Upper");
        snprintf(upper_save, sizeof(upper_save), "%s/SAVE6.DAT", primary);
        FILE *sfp = fopen(upper_save, "wb");
        CHECK(sfp != NULL);
        CHECK(fwrite(dummy_hdr, 1, sizeof(dummy_hdr), sfp) == sizeof(dummy_hdr));
        fclose(sfp);
        CHECK(tv_savegame_resolve_read(primary, fallback, 6, resolved, sizeof(resolved)));
        TvSaveSlotInfo info;
        CHECK(tv_savegame_read_header(resolved, &info) && !strcmp(info.description, "DOS Upper"));
        CHECK(tv_savegame_delete(primary, fallback, 6));
        CHECK(!tv_savegame_resolve_read(primary, fallback, 6, resolved, sizeof(resolved)));
    }
    return 0;
}

int main(void)
{
    char primary[] = "/tmp/tv_save_primary_XXXXXX";
    char fallback[] = "/tmp/tv_save_fallback_XXXXXX";
    CHECK(mkdtemp(primary) != NULL);
    CHECK(mkdtemp(fallback) != NULL);

    int failed = test_roundtrip_and_dos_offsets(primary)
              || test_synthetic_dos_save_and_fallback(primary, fallback)
              || test_score_table_dos_format(primary, fallback);

    /* Clean up temporary test files & directories. */
    for (int i = 0; i < TV_SAVE_SLOTS; ++i) {
        tv_savegame_delete(primary, fallback, i);
    }
    rmdir(primary);
    rmdir(fallback);
    if (!failed) puts("DOS savegame compatibility tests passed.");
    return failed;
}
