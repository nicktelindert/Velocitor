#ifndef TV_SAVEGAME_H
#define TV_SAVEGAME_H

#include "campaign.h"
#include "fighter.h"
#include "flight.h"
#include "game_pickup.h"
#include "mission.h"
#include "objects.h"
#include "route.h"
#include "tank.h"
#include "weapon.h"

#include <stddef.h>
#include <stdint.h>

/* Original DOS Terminal Velocity (GAME.EXE) save%d.dat format:
   8 slots (save0.dat .. save7.dat), exact 124,492-byte (0x1e64c) binary
   layout consisting of a 112-byte (0x70) header and 39 fixed global blocks. */
enum {
    TV_SAVE_SLOTS = 8,
    TV_SAVE_HEADER_SIZE = 0x70,
    TV_SAVE_FILE_SIZE = 0x1e64c,
    TV_SAVE_MAX_OBJECTS = 500,
    TV_SAVE_MAX_PICKUPS = 100,
    TV_SAVE_MAX_TUNNELS = 10
};

typedef struct {
    int occupied;
    char pilot_name[20];
    char callsign[20];
    char description[20];
    char vox_file[40];
    size_t episode;
    int32_t level_index;
    int32_t planet;
    int32_t stage;
} TvSaveSlotInfo;

typedef struct {
    int32_t x, y, z;
    int32_t pitch, roll, yaw;
    int32_t definition;
    int32_t strength;
    int32_t initial_strength;
    int32_t active;
    int32_t state;
} TvSaveObject;

typedef struct {
    int32_t x, y, z;
    int32_t radius;
    int32_t type;
    int active;
} TvSavePickup;

typedef struct {
    TvSaveSlotInfo info;
    double x, y, z;
    double yaw, pitch, roll;
    double speed;
    int third_person;
    int32_t shields;
    TvDifficulty difficulty;
    int invulnerable;
    TvGun selected_weapon;
    int pac_ammo, pac_mode;
    int ion_ammo, ion_spread;
    int rtl_ammo, rtl_mode;
    int mam_ammo, sad_ammo, swt_ammo, dam_ammo;
    int afterburner_fuel;
    int32_t waypoint;
    int above_clouds;
    int in_tunnel;
    int hud_mode;
    int32_t total_air, total_ground, total_green;
    unsigned char found_tunnels[TV_SAVE_MAX_TUNNELS];
    char level_music[40];
    size_t object_count;
    TvSaveObject objects[TV_SAVE_MAX_OBJECTS];
    size_t pickup_count;
    TvSavePickup pickups[TV_SAVE_MAX_PICKUPS];
} TvSaveState;

/* Builds "<dir>/save<slot>.dat" (or "save<slot>.dat" when dir is empty). */
void tv_savegame_slot_path(const char *dir, int slot, char *out, size_t out_size);

/* Finds the existing save%d.dat path, checking primary_dir then fallback_dir.
   Returns 1 if found and writes the path to out, 0 if empty. */
int tv_savegame_resolve_read(const char *primary_dir, const char *fallback_dir,
                             int slot, char *out, size_t out_size);

/* Reads only the 112-byte DOS header of a save%d.dat file. */
int tv_savegame_read_header(const char *path, TvSaveSlotInfo *info);

/* Populates all 8 slots from primary_dir (falling back to fallback_dir). */
void tv_savegame_list(const char *primary_dir, const char *fallback_dir,
                      TvSaveSlotInfo slots[TV_SAVE_SLOTS]);

/* Deletes save<slot>.dat from primary_dir (and fallback_dir if present). */
int tv_savegame_delete(const char *primary_dir, const char *fallback_dir, int slot);

/* Serializes/deserializes an exact 124,492-byte DOS save%d.dat file. */
int tv_savegame_write_file(const char *path, const TvSaveState *state);
int tv_savegame_read_file(const char *path, TvSaveState *state);

/* Captures live Velocitor game state into a TvSaveState snapshot. */
void tv_savegame_capture(TvSaveState *state, const TvCampaign *campaign,
                         const char *pilot_name, const char *callsign,
                         const char *description, TvDifficulty difficulty,
                         const TvFlightCamera *camera, double speed, int third_person,
                         const TvPlayerHealth *health, const TvPlayerWeapon *weapon,
                         const TvAfterburner *afterburner, const TvRoute *route,
                         const TvObjects *objects, const TvFighter *fighters,
                         const TvTank *tanks, const TvPickups *pickups,
                         const unsigned char *found_tunnels, size_t tunnel_count,
                         const char *level_music);

/* Applies a loaded TvSaveState onto a freshly loaded level's runtime state. */
int tv_savegame_apply(const TvSaveState *state, TvFlightCamera *camera,
                      double *speed, int *third_person, TvPlayerHealth *health,
                      TvPlayerWeapon *weapon, TvAfterburner *afterburner,
                      TvRoute *route, const TvMission *mission, TvObjects *objects,
                      TvFighter *fighters, TvTank *tanks, TvPickups *pickups,
                      const double pickup_radii[TV_PICKUP_TYPES],
                      const TvTerrain *terrain, unsigned char *found_tunnels,
                      size_t tunnel_count, unsigned *tunnels_found);

#endif
