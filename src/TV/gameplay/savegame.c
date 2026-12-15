#include "savegame.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Exact byte offsets inside the 124,492-byte DOS save%d.dat file,
   verified from TV/GAME.EXE 0x2e870 (header) and 0x4c550..0x4c872 (body). */
enum {
    OFF_HEADER_PILOT   = 0x00000, /* 20 B */
    OFF_HEADER_CALL    = 0x00014, /* 20 B */
    OFF_HEADER_DESC    = 0x00028, /* 20 B */
    OFF_HEADER_VOX     = 0x0003c, /* 40 B */
    OFF_HEADER_LEVEL   = 0x00064, /* int32 */
    OFF_HEADER_PLANET  = 0x00068, /* int32 */
    OFF_HEADER_STAGE   = 0x0006c, /* int32 */

    OFF_OBJECTS        = 0x00070, /* B0:  500 * 180 = 90000 B (0x650c4) */
    DOS_OBJECT_STRIDE  = 0xb4,    /* 180 B */
    DOS_WRECK_STATE    = 0x12d,   /* 301 */

    OFF_WEAPONS        = 0x1cf40, /* B5:  23 * 8 = 184 B (0x47a10) */
    DOS_WEAPON_SLOTS   = 23,

    OFF_PICKUPS        = 0x1d898, /* B8:  100 * 24 = 2400 B (0xa6604) */
    DOS_PICKUP_STRIDE  = 0x18,    /* 24 B */

    OFF_PLAYER_POSE    = 0x1e1f8, /* B9:  64 B (0x1cb04) */
    OFF_CAMERA_MODE    = 0x1e238, /* B10: 4 B (0x4ce8) */
    OFF_WEAPON_SEL     = 0x1e23c, /* B11: 4 B (0x4d970) */
    OFF_SHIELDS        = 0x1e240, /* B12: 4 B (0x1cf64) */
    OFF_WAYPOINT       = 0x1e244, /* B13: 4 B (0xa65f8) */
    OFF_THROTTLE       = 0x1e258, /* B18: 4 B (0x4d00) */
    OFF_DIFFICULTY     = 0x1e25c, /* B19: 4 B (0x4d88) */
    OFF_OBJECT_COUNT   = 0x1e260, /* B20: 4 B (0x7b060) */
    OFF_PICKUP_COUNT   = 0x1e264, /* B21: 4 B (0xa70f4) */
    OFF_ABOVE_CLOUDS   = 0x1e274, /* B25: 4 B (0x4d8c) */
    OFF_LEVEL_DESC     = 0x1e278, /* B26: 880 B (0x83544), music at +0x16c */
    OFF_LEVEL_MUSIC    = 0x1e278 + 0x16c,
    OFF_IN_TUNNEL      = 0x1e5fc, /* B28: 4 B (0x4d48) */
    OFF_TOTAL_AIR      = 0x1e600, /* B29: 4 B (0x1cee4) */
    OFF_TOTAL_GROUND   = 0x1e604, /* B30: 4 B (0x1cef0) */
    OFF_TOTAL_GREEN    = 0x1e608, /* B31: 4 B (0x1cee0) */
    OFF_FOUND_TUNNELS  = 0x1e618, /* B35: 40 B = 10 * int32 (0x844b4) */
    OFF_INVULNERABLE   = 0x1e640, /* B36: 4 B (0x4e20) */
    OFF_HUD_MODE       = 0x1e644, /* B37: 4 B (0x4d3c) */
    OFF_LEVEL_INDEX    = 0x1e648  /* B38: 4 B (0x7de00) */
};

static const double TWO_PI = 6.28318530717958647692;
static const char *const vox_names[TV_CAMPAIGN_MAX_EPISODES] = {
    "share.vox", "retail1.vox", "retail2.vox", "geiger.vox"
};

static int32_t read_le32(const unsigned char *p)
{
    uint32_t v = (uint32_t)p[0]
               | ((uint32_t)p[1] << 8)
               | ((uint32_t)p[2] << 16)
               | ((uint32_t)p[3] << 24);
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

static void read_cstr(const unsigned char *src, size_t src_size, char *dst, size_t dst_size)
{
    size_t n = 0;
    while (n < src_size && n + 1 < dst_size && src[n]) {
        dst[n] = (char)src[n];
        ++n;
    }
    dst[n] = '\0';
}

static void write_cstr(unsigned char *dst, size_t dst_size, const char *src)
{
    memset(dst, 0, dst_size);
    if (!src) return;
    size_t len = strlen(src);
    if (len >= dst_size) len = dst_size - 1;
    memcpy(dst, src, len);
}

static size_t episode_from_vox(const char *vox)
{
    if (!vox || !*vox) return 0;
    const char *base = strrchr(vox, '\\');
    const char *slash = strrchr(vox, '/');
    if (slash && (!base || slash > base)) base = slash;
    base = base ? base + 1 : vox;
    if (!SDL_strcasecmp(base, "retail1.vox")) return 1;
    if (!SDL_strcasecmp(base, "retail2.vox")) return 2;
    if (!SDL_strcasecmp(base, "geiger.vox")) return TV_CAMPAIGN_HIDDEN_EPISODE;
    return 0;
}

static int32_t map_to_world(double coord)
{
    double wrapped = coord - floor(coord / 256.0) * 256.0;
    long long scaled = llround(wrapped * 1048576.0);
    return (int32_t)((uint32_t)scaled & 0x0fffffffu);
}

static int32_t angle_to_dos(double rad)
{
    double turns = rad / TWO_PI;
    long long v = llround(turns * 65536.0);
    return (int32_t)(v & 0xffff);
}

static double dos_angle_signed(int32_t a)
{
    int16_t s = (int16_t)(a & 0xffff);
    return (double)s * (TWO_PI / 65536.0);
}

static double dos_angle_unsigned(int32_t a)
{
    return (double)(a & 0xffff) * (TWO_PI / 65536.0);
}

static int32_t difficulty_to_dos(TvDifficulty d)
{
    switch (d) {
    case TV_DIFFICULTY_EASY: return 0;
    case TV_DIFFICULTY_NORMAL: return 1;
    case TV_DIFFICULTY_HARD: return 2;
    case TV_DIFFICULTY_TERMINAL: return 3;
    }
    return 1;
}

static TvDifficulty dos_to_difficulty(int32_t d)
{
    switch (d) {
    case 0: return TV_DIFFICULTY_EASY;
    case 1: return TV_DIFFICULTY_NORMAL;
    case 2: return TV_DIFFICULTY_HARD;
    case 3: return TV_DIFFICULTY_TERMINAL;
    default: return TV_DIFFICULTY_NORMAL;
    }
}

static int32_t gun_to_dos(TvGun gun)
{
    switch (gun) {
    case TV_GUN_PAC: return 1;
    case TV_GUN_ION: return 2;
    case TV_GUN_RTL: return 3;
    case TV_GUN_MAM: return 18;
    case TV_GUN_SAD: return 19;
    case TV_GUN_SWT: return 20;
    case TV_GUN_DAM: return 21;
    }
    return 1;
}

static TvGun dos_to_gun(int32_t id)
{
    switch (id) {
    case 1: return TV_GUN_PAC;
    case 2: return TV_GUN_ION;
    case 3: return TV_GUN_RTL;
    case 18: return TV_GUN_MAM;
    case 19: return TV_GUN_SAD;
    case 20: return TV_GUN_SWT;
    case 21: return TV_GUN_DAM;
    default: return TV_GUN_PAC;
    }
}

static int32_t speed_to_dos_throttle(double speed)
{
    double t = (speed - TV_FLIGHT_MIN_SPEED) / (TV_FLIGHT_MAX_SPEED - TV_FLIGHT_MIN_SPEED);
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    return 0x4000 + (int32_t)llround(t * (double)(0xffff - 0x4000));
}

static double dos_throttle_to_speed(int32_t throttle)
{
    if (throttle < 0x4000) throttle = 0x4000;
    if (throttle > 0xffff) throttle = 0xffff;
    double t = (double)(throttle - 0x4000) / (double)(0xffff - 0x4000);
    return TV_FLIGHT_MIN_SPEED + t * (TV_FLIGHT_MAX_SPEED - TV_FLIGHT_MIN_SPEED);
}

void tv_savegame_slot_path(const char *dir, int slot, char *out, size_t out_size)
{
    if (!out || !out_size) return;
    if (dir && dir[0]) {
        size_t len = strlen(dir);
        int sep = dir[len - 1] == '/' || dir[len - 1] == '\\';
        SDL_snprintf(out, out_size, "%s%ssave%d.dat", dir, sep ? "" : "/", slot);
    } else {
        SDL_snprintf(out, out_size, "save%d.dat", slot);
    }
}

static int file_exists_and_valid_size(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    int ok = fseek(fp, 0, SEEK_END) == 0 && ftell(fp) >= TV_SAVE_HEADER_SIZE;
    fclose(fp);
    return ok;
}

typedef struct {
    const char *target_name;
    char found_name[128];
} CiMatchCtx;

static SDL_EnumerationResult SDLCALL ci_match_cb(void *userdata, const char *dirname, const char *fname)
{
    CiMatchCtx *ctx = userdata;
    (void)dirname;
    if (SDL_strcasecmp(fname, ctx->target_name) == 0) {
        SDL_strlcpy(ctx->found_name, fname, sizeof(ctx->found_name));
        return SDL_ENUM_SUCCESS;
    }
    return SDL_ENUM_CONTINUE;
}

static int resolve_slot_in_dir(const char *dir, int slot, char *out, size_t out_size)
{
    char target[32], candidate[1024];
    size_t len;
    int sep;
    if (!dir || !dir[0]) return 0;
    len = strlen(dir);
    sep = dir[len - 1] == '/' || dir[len - 1] == '\\';

    /* Fast path: lowercase save%d.dat, then uppercase SAVE%d.DAT. */
    SDL_snprintf(target, sizeof(target), "save%d.dat", slot);
    SDL_snprintf(candidate, sizeof(candidate), "%s%s%s", dir, sep ? "" : "/", target);
    if (file_exists_and_valid_size(candidate)) {
        SDL_strlcpy(out, candidate, out_size);
        return 1;
    }
    SDL_snprintf(candidate, sizeof(candidate), "%s%sSAVE%d.DAT", dir, sep ? "" : "/", slot);
    if (file_exists_and_valid_size(candidate)) {
        SDL_strlcpy(out, candidate, out_size);
        return 1;
    }
    /* Fallback: scan directory for any mixed-case variant (e.g. Save0.Dat). */
    CiMatchCtx ctx = {target, ""};
    SDL_EnumerateDirectory(dir, ci_match_cb, &ctx);
    if (ctx.found_name[0]) {
        SDL_snprintf(candidate, sizeof(candidate), "%s%s%s", dir, sep ? "" : "/", ctx.found_name);
        if (file_exists_and_valid_size(candidate)) {
            SDL_strlcpy(out, candidate, out_size);
            return 1;
        }
    }
    return 0;
}

int tv_savegame_resolve_read(const char *primary_dir, const char *fallback_dir,
                             int slot, char *out, size_t out_size)
{
    if (slot < 0 || slot >= TV_SAVE_SLOTS || !out || !out_size) return 0;
    if (resolve_slot_in_dir(primary_dir, slot, out, out_size)) return 1;
    if (fallback_dir && fallback_dir[0]
        && (!primary_dir || strcmp(primary_dir, fallback_dir) != 0)
        && resolve_slot_in_dir(fallback_dir, slot, out, out_size))
        return 1;
    out[0] = '\0';
    return 0;
}

static void parse_header(const unsigned char hdr[TV_SAVE_HEADER_SIZE], TvSaveSlotInfo *info)
{
    *info = (TvSaveSlotInfo){0};
    info->occupied = 1;
    read_cstr(hdr + OFF_HEADER_PILOT, 20, info->pilot_name, sizeof(info->pilot_name));
    read_cstr(hdr + OFF_HEADER_CALL, 20, info->callsign, sizeof(info->callsign));
    read_cstr(hdr + OFF_HEADER_DESC, 20, info->description, sizeof(info->description));
    read_cstr(hdr + OFF_HEADER_VOX, 40, info->vox_file, sizeof(info->vox_file));
    info->level_index = read_le32(hdr + OFF_HEADER_LEVEL);
    info->planet = read_le32(hdr + OFF_HEADER_PLANET);
    info->stage = read_le32(hdr + OFF_HEADER_STAGE);
    info->episode = episode_from_vox(info->vox_file);
}

int tv_savegame_read_header(const char *path, TvSaveSlotInfo *info)
{
    unsigned char hdr[TV_SAVE_HEADER_SIZE];
    FILE *fp;
    if (!path || !info) return 0;
    *info = (TvSaveSlotInfo){0};
    fp = fopen(path, "rb");
    if (!fp) return 0;
    if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        return 0;
    }
    fclose(fp);
    parse_header(hdr, info);
    return 1;
}

void tv_savegame_list(const char *primary_dir, const char *fallback_dir,
                      TvSaveSlotInfo slots[TV_SAVE_SLOTS])
{
    char path[1024];
    for (int i = 0; i < TV_SAVE_SLOTS; ++i) {
        slots[i] = (TvSaveSlotInfo){0};
        if (tv_savegame_resolve_read(primary_dir, fallback_dir, i, path, sizeof(path)))
            tv_savegame_read_header(path, &slots[i]);
    }
}

static int delete_slot_in_dir(const char *dir, int slot)
{
    char path[1024];
    int removed = 0;
    if (!dir || !dir[0]) return 0;
    tv_savegame_slot_path(dir, slot, path, sizeof(path));
    if (remove(path) == 0) removed = 1;
    while (resolve_slot_in_dir(dir, slot, path, sizeof(path))) {
        if (remove(path) == 0) removed = 1;
        else break;
    }
    return removed;
}

int tv_savegame_delete(const char *primary_dir, const char *fallback_dir, int slot)
{
    int removed = 0;
    if (slot < 0 || slot >= TV_SAVE_SLOTS) return 0;
    if (delete_slot_in_dir(primary_dir, slot)) removed = 1;
    if (fallback_dir && fallback_dir[0]
        && (!primary_dir || strcmp(primary_dir, fallback_dir) != 0)
        && delete_slot_in_dir(fallback_dir, slot))
        removed = 1;
    return removed;
}

int tv_savegame_write_file(const char *path, const TvSaveState *state)
{
    unsigned char *buf;
    FILE *fp;
    size_t i, count;
    if (!path || !state) return 0;
    buf = calloc(1, TV_SAVE_FILE_SIZE);
    if (!buf) {
        fprintf(stderr, "Cannot allocate savegame buffer\n");
        return 0;
    }

    /* 112-byte DOS header (0x00..0x70). */
    write_cstr(buf + OFF_HEADER_PILOT, 20, state->info.pilot_name);
    write_cstr(buf + OFF_HEADER_CALL, 20, state->info.callsign);
    write_cstr(buf + OFF_HEADER_DESC, 20, state->info.description);
    write_cstr(buf + OFF_HEADER_VOX, 40,
               state->info.vox_file[0] ? state->info.vox_file
               : vox_names[state->info.episode < TV_CAMPAIGN_MAX_EPISODES ? state->info.episode : 0]);
    write_le32(buf + OFF_HEADER_LEVEL, state->info.level_index);
    write_le32(buf + OFF_HEADER_PLANET, state->info.planet);
    write_le32(buf + OFF_HEADER_STAGE, state->info.stage);

    /* B0: Enemy/Object array (500 * 180 bytes). */
    count = state->object_count < TV_SAVE_MAX_OBJECTS ? state->object_count : TV_SAVE_MAX_OBJECTS;
    for (i = 0; i < count; ++i) {
        const TvSaveObject *o = &state->objects[i];
        unsigned char *e = buf + OFF_OBJECTS + i * DOS_OBJECT_STRIDE;
        write_le32(e + 0x00, o->x);
        write_le32(e + 0x04, o->y);
        write_le32(e + 0x08, o->z);
        write_le32(e + 0x0c, o->pitch);
        write_le32(e + 0x10, o->roll);
        write_le32(e + 0x14, o->yaw);
        write_le32(e + 0x18, o->definition);
        write_le32(e + 0x1c, o->strength);
        write_le32(e + 0x20, o->active ? 1 : 0);
        write_le32(e + 0x24, o->initial_strength);
        write_le32(e + 0x64, o->state);
        write_le32(e + 0x84, o->active ? 1 : 0);
    }

    /* B5: Weapons & Afterburner table (23 * 8 bytes). */
    {
        unsigned char *w = buf + OFF_WEAPONS;
        /* Slot 1: PAC (-1 = infinite base PAC; >0 = upgraded ammo). */
        write_le32(w + 1 * 8 + 0, state->pac_ammo > 0 ? state->pac_ammo : -1);
        write_le32(w + 1 * 8 + 4, state->pac_mode > 0 ? state->pac_mode : 1);
        /* Slot 2: ION */
        write_le32(w + 2 * 8 + 0, state->ion_ammo);
        write_le32(w + 2 * 8 + 4, state->ion_ammo > 0 ? 1 : 0);
        /* Slot 3: RTL */
        write_le32(w + 3 * 8 + 0, state->rtl_ammo);
        write_le32(w + 3 * 8 + 4, state->rtl_mode);
        /* Slots 18..21: MAM, SAD, SWT, DAM */
        write_le32(w + 18 * 8 + 0, state->mam_ammo);
        write_le32(w + 18 * 8 + 4, state->mam_ammo > 0 ? 1 : 0);
        write_le32(w + 19 * 8 + 0, state->sad_ammo);
        write_le32(w + 19 * 8 + 4, state->sad_ammo > 0 ? 1 : 0);
        write_le32(w + 20 * 8 + 0, state->swt_ammo);
        write_le32(w + 20 * 8 + 4, state->swt_ammo > 0 ? 1 : 0);
        write_le32(w + 21 * 8 + 0, state->dam_ammo);
        write_le32(w + 21 * 8 + 4, state->dam_ammo > 0 ? 1 : 0);
        /* Slot 22: FLY (afterburner fuel) */
        write_le32(w + 22 * 8 + 0, state->afterburner_fuel);
        write_le32(w + 22 * 8 + 4, state->afterburner_fuel > 0 ? 1 : 0);
    }

    /* B8: Surface powerups (100 * 24 bytes). */
    count = state->pickup_count < TV_SAVE_MAX_PICKUPS ? state->pickup_count : TV_SAVE_MAX_PICKUPS;
    for (i = 0; i < count; ++i) {
        const TvSavePickup *p = &state->pickups[i];
        unsigned char *e = buf + OFF_PICKUPS + i * DOS_PICKUP_STRIDE;
        uint32_t type_flags = (uint32_t)(p->type & 0x7fffffff);
        if (!p->active) type_flags |= 0x80000000u;
        write_le32(e + 0x00, p->x);
        write_le32(e + 0x04, p->y);
        write_le32(e + 0x08, p->z);
        write_le32(e + 0x0c, (int32_t)type_flags);
        write_le32(e + 0x10, p->radius);
        write_le32(e + 0x14, 0);
    }

    /* B9: Player pose (64 bytes, 0x1cb04). */
    write_le32(buf + OFF_PLAYER_POSE + 0x00, map_to_world(state->x));
    write_le32(buf + OFF_PLAYER_POSE + 0x04, (int32_t)llround(state->y * 1048576.0));
    write_le32(buf + OFF_PLAYER_POSE + 0x08, map_to_world(state->z));
    write_le32(buf + OFF_PLAYER_POSE + 0x0c, angle_to_dos(state->pitch));
    write_le32(buf + OFF_PLAYER_POSE + 0x10, angle_to_dos(state->roll));
    write_le32(buf + OFF_PLAYER_POSE + 0x14, angle_to_dos(state->yaw));

    /* Scalar globals (B10..B38). */
    write_le32(buf + OFF_CAMERA_MODE, state->third_person ? 1 : 0);
    write_le32(buf + OFF_WEAPON_SEL, gun_to_dos(state->selected_weapon));
    write_le32(buf + OFF_SHIELDS, state->shields);
    write_le32(buf + OFF_WAYPOINT, state->waypoint);
    write_le32(buf + OFF_THROTTLE, speed_to_dos_throttle(state->speed));
    write_le32(buf + OFF_DIFFICULTY, difficulty_to_dos(state->difficulty));
    write_le32(buf + OFF_OBJECT_COUNT, (int32_t)(state->object_count < TV_SAVE_MAX_OBJECTS
                                                 ? state->object_count : TV_SAVE_MAX_OBJECTS));
    write_le32(buf + OFF_PICKUP_COUNT, (int32_t)(state->pickup_count < TV_SAVE_MAX_PICKUPS
                                                 ? state->pickup_count : TV_SAVE_MAX_PICKUPS));
    write_le32(buf + OFF_ABOVE_CLOUDS, state->above_clouds ? 1 : 0);
    write_cstr(buf + OFF_LEVEL_MUSIC, 40, state->level_music);
    write_le32(buf + OFF_IN_TUNNEL, state->in_tunnel ? 1 : 0);
    write_le32(buf + OFF_TOTAL_AIR, state->total_air);
    write_le32(buf + OFF_TOTAL_GROUND, state->total_ground);
    write_le32(buf + OFF_TOTAL_GREEN, state->total_green);
    for (i = 0; i < TV_SAVE_MAX_TUNNELS; ++i)
        write_le32(buf + OFF_FOUND_TUNNELS + i * 4, state->found_tunnels[i] ? 1 : 0);
    write_le32(buf + OFF_INVULNERABLE, state->invulnerable ? 1 : 0);
    write_le32(buf + OFF_HUD_MODE, state->hud_mode);
    write_le32(buf + OFF_LEVEL_INDEX, state->info.level_index);

    fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "Cannot open save file for writing: %s\n", path);
        free(buf);
        return 0;
    }
    int ok = fwrite(buf, 1, TV_SAVE_FILE_SIZE, fp) == TV_SAVE_FILE_SIZE;
    if (fclose(fp) != 0) ok = 0;
    free(buf);
    if (!ok) fprintf(stderr, "Cannot write save file: %s\n", path);
    return ok;
}

int tv_savegame_read_file(const char *path, TvSaveState *state)
{
    unsigned char *buf;
    FILE *fp;
    size_t i, count;
    if (!path || !state) return 0;
    *state = (TvSaveState){0};
    buf = malloc(TV_SAVE_FILE_SIZE);
    if (!buf) {
        fprintf(stderr, "Cannot allocate savegame read buffer\n");
        return 0;
    }
    fp = fopen(path, "rb");
    if (!fp) {
        free(buf);
        return 0;
    }
    size_t got = fread(buf, 1, TV_SAVE_FILE_SIZE, fp);
    fclose(fp);
    if (got != TV_SAVE_FILE_SIZE) {
        fprintf(stderr, "Invalid save file size (%zu, expected %d): %s\n",
                got, TV_SAVE_FILE_SIZE, path);
        free(buf);
        return 0;
    }

    parse_header(buf, &state->info);

    /* Player pose (B9). */
    state->x = tv_world_to_map(read_le32(buf + OFF_PLAYER_POSE + 0x00));
    state->y = (double)read_le32(buf + OFF_PLAYER_POSE + 0x04) / 1048576.0;
    state->z = tv_world_to_map(read_le32(buf + OFF_PLAYER_POSE + 0x08));
    state->pitch = dos_angle_signed(read_le32(buf + OFF_PLAYER_POSE + 0x0c));
    state->roll = dos_angle_signed(read_le32(buf + OFF_PLAYER_POSE + 0x10));
    state->yaw = dos_angle_unsigned(read_le32(buf + OFF_PLAYER_POSE + 0x14));

    /* Scalar globals. */
    state->third_person = read_le32(buf + OFF_CAMERA_MODE) != 0;
    state->selected_weapon = dos_to_gun(read_le32(buf + OFF_WEAPON_SEL));
    state->shields = read_le32(buf + OFF_SHIELDS);
    if (state->shields < 0) state->shields = 0;
    if (state->shields > 65535) state->shields = 65535;
    state->waypoint = read_le32(buf + OFF_WAYPOINT);
    if (state->waypoint < 0) state->waypoint = 0;
    state->speed = dos_throttle_to_speed(read_le32(buf + OFF_THROTTLE));
    state->difficulty = dos_to_difficulty(read_le32(buf + OFF_DIFFICULTY));
    state->above_clouds = read_le32(buf + OFF_ABOVE_CLOUDS) != 0;
    read_cstr(buf + OFF_LEVEL_MUSIC, 40, state->level_music, sizeof(state->level_music));
    state->in_tunnel = read_le32(buf + OFF_IN_TUNNEL) != 0;
    state->total_air = read_le32(buf + OFF_TOTAL_AIR);
    state->total_ground = read_le32(buf + OFF_TOTAL_GROUND);
    state->total_green = read_le32(buf + OFF_TOTAL_GREEN);
    if (state->total_air < 0) state->total_air = 0;
    if (state->total_ground < 0) state->total_ground = 0;
    if (state->total_green < 0) state->total_green = 0;
    for (i = 0; i < TV_SAVE_MAX_TUNNELS; ++i)
        state->found_tunnels[i] = read_le32(buf + OFF_FOUND_TUNNELS + i * 4) != 0;
    state->invulnerable = read_le32(buf + OFF_INVULNERABLE) != 0;
    state->hud_mode = read_le32(buf + OFF_HUD_MODE);

    /* Weapons & Afterburner (B5). */
    {
        const unsigned char *w = buf + OFF_WEAPONS;
        int32_t pac_ammo = read_le32(w + 1 * 8 + 0);
        int32_t pac_mode = read_le32(w + 1 * 8 + 4);
        state->pac_ammo = pac_ammo > 0 ? pac_ammo : 0;
        state->pac_mode = (pac_mode == 2 || pac_mode == 4) ? pac_mode : (pac_ammo > 0 ? 2 : 0);

        state->ion_ammo = read_le32(w + 2 * 8 + 0);
        if (state->ion_ammo < 0) state->ion_ammo = 0;
        state->ion_spread = 0;

        state->rtl_ammo = read_le32(w + 3 * 8 + 0);
        state->rtl_mode = read_le32(w + 3 * 8 + 4);
        if (state->rtl_mode < 0 || state->rtl_mode > 4) state->rtl_mode = 0;

        state->mam_ammo = read_le32(w + 18 * 8 + 0);
        if (state->mam_ammo < 0) state->mam_ammo = 0;
        state->sad_ammo = read_le32(w + 19 * 8 + 0);
        if (state->sad_ammo < 0) state->sad_ammo = 0;
        state->swt_ammo = read_le32(w + 20 * 8 + 0);
        if (state->swt_ammo < 0) state->swt_ammo = 0;
        state->dam_ammo = read_le32(w + 21 * 8 + 0);
        if (state->dam_ammo < 0) state->dam_ammo = 0;

        state->afterburner_fuel = read_le32(w + 22 * 8 + 0);
        if (state->afterburner_fuel < 0) state->afterburner_fuel = 0;
    }

    /* Objects (B0 + B20). */
    {
        int32_t obj_count = read_le32(buf + OFF_OBJECT_COUNT);
        if (obj_count < 0) obj_count = 0;
        if (obj_count > TV_SAVE_MAX_OBJECTS) obj_count = TV_SAVE_MAX_OBJECTS;
        count = (size_t)obj_count;
        state->object_count = count;
        for (i = 0; i < count; ++i) {
            const unsigned char *e = buf + OFF_OBJECTS + i * DOS_OBJECT_STRIDE;
            TvSaveObject *o = &state->objects[i];
            o->x = read_le32(e + 0x00);
            o->y = read_le32(e + 0x04);
            o->z = read_le32(e + 0x08);
            o->pitch = read_le32(e + 0x0c);
            o->roll = read_le32(e + 0x10);
            o->yaw = read_le32(e + 0x14);
            o->definition = read_le32(e + 0x18);
            o->strength = read_le32(e + 0x1c);
            o->active = read_le32(e + 0x20) != 0;
            o->initial_strength = read_le32(e + 0x24);
            o->state = read_le32(e + 0x64);
        }
    }

    /* Pickups (B8 + B21). */
    {
        int32_t pup_count = read_le32(buf + OFF_PICKUP_COUNT);
        if (pup_count < 0) pup_count = 0;
        if (pup_count > TV_SAVE_MAX_PICKUPS) pup_count = TV_SAVE_MAX_PICKUPS;
        count = (size_t)pup_count;
        state->pickup_count = count;
        for (i = 0; i < count; ++i) {
            const unsigned char *e = buf + OFF_PICKUPS + i * DOS_PICKUP_STRIDE;
            TvSavePickup *p = &state->pickups[i];
            uint32_t type_flags = (uint32_t)read_le32(e + 0x0c);
            p->x = read_le32(e + 0x00);
            p->y = read_le32(e + 0x04);
            p->z = read_le32(e + 0x08);
            p->type = (int32_t)(type_flags & 0x7fffffffu);
            p->active = (type_flags & 0x80000000u) == 0;
            p->radius = read_le32(e + 0x10);
        }
    }

    free(buf);
    return 1;
}

void tv_savegame_capture(TvSaveState *state, const TvCampaign *campaign,
                         const char *pilot_name, const char *callsign,
                         const char *description, TvDifficulty difficulty,
                         const TvFlightCamera *camera, double speed, int third_person,
                         const TvPlayerHealth *health, const TvPlayerWeapon *weapon,
                         const TvAfterburner *afterburner, const TvRoute *route,
                         const TvObjects *objects, const TvFighter *fighters,
                         const TvTank *tanks, const TvPickups *pickups,
                         const unsigned char *found_tunnels, size_t tunnel_count,
                         const char *level_music)
{
    size_t i;
    const TvVoxEntry *entry = campaign ? tv_campaign_current(campaign) : NULL;
    *state = (TvSaveState){0};

    state->info.occupied = 1;
    SDL_strlcpy(state->info.pilot_name, pilot_name && *pilot_name ? pilot_name : "John Doe",
                sizeof(state->info.pilot_name));
    SDL_strlcpy(state->info.callsign, callsign && *callsign ? callsign : "Ice Man",
                sizeof(state->info.callsign));
    SDL_strlcpy(state->info.description, description ? description : "",
                sizeof(state->info.description));
    if (campaign) {
        state->info.episode = campaign->episode < TV_CAMPAIGN_MAX_EPISODES ? campaign->episode : 0;
        state->info.level_index = (int32_t)campaign->level;
    }
    SDL_strlcpy(state->info.vox_file, vox_names[state->info.episode], sizeof(state->info.vox_file));
    if (entry) {
        state->info.planet = (int32_t)entry->episode;
        state->info.stage = (int32_t)entry->sector;
    } else {
        state->info.planet = (int32_t)(state->info.episode * 3 + 1);
        state->info.stage = state->info.level_index + 1;
    }

    if (camera) {
        state->x = camera->x;
        state->y = camera->y;
        state->z = camera->z;
        state->yaw = camera->yaw;
        state->pitch = camera->pitch;
        state->roll = camera->roll;
        state->above_clouds = camera->y >= TV_CLOUD_DECK_ALTITUDE;
    }
    state->speed = speed;
    state->third_person = third_person != 0;

    if (health) {
        state->shields = health->shields;
        state->invulnerable = health->invulnerable != 0;
    }
    state->difficulty = difficulty;

    if (weapon) {
        state->selected_weapon = weapon->selected;
        state->pac_ammo = weapon->pac_ammo;
        state->pac_mode = weapon->pac_mode;
        state->ion_ammo = weapon->ion_ammo;
        state->ion_spread = weapon->ion_spread;
        state->rtl_ammo = weapon->rtl_ammo;
        state->rtl_mode = weapon->rtl_mode;
        state->mam_ammo = weapon->mam_ammo;
        state->sad_ammo = weapon->sad_ammo;
        state->swt_ammo = weapon->swt_ammo;
        state->dam_ammo = weapon->dam_ammo;
    }
    if (afterburner) state->afterburner_fuel = afterburner->fuel;
    if (route) state->waypoint = (int32_t)route->waypoint;

    if (found_tunnels) {
        size_t n = tunnel_count < TV_SAVE_MAX_TUNNELS ? tunnel_count : TV_SAVE_MAX_TUNNELS;
        for (i = 0; i < n; ++i) state->found_tunnels[i] = found_tunnels[i] != 0;
    }
    if (level_music) SDL_strlcpy(state->level_music, level_music, sizeof(state->level_music));

    if (objects && objects->objects) {
        size_t n = objects->object_count < TV_SAVE_MAX_OBJECTS
                 ? objects->object_count : TV_SAVE_MAX_OBJECTS;
        state->object_count = n;
        for (i = 0; i < n; ++i) {
            const TvObject *obj = &objects->objects[i];
            const TvObjectDefinition *def = (size_t)obj->definition < objects->definition_count
                ? &objects->definitions[obj->definition] : NULL;
            TvSaveObject *out = &state->objects[i];
            if (fighters && fighters[i].enabled) {
                out->x = map_to_world(fighters[i].x);
                out->y = (int32_t)llround(fighters[i].y * 1048576.0);
                out->z = map_to_world(fighters[i].z);
                out->pitch = angle_to_dos(-fighters[i].pitch);
                out->roll = angle_to_dos(fighters[i].roll);
                out->yaw = angle_to_dos(fighters[i].yaw);
            } else if (tanks && tanks[i].pose.enabled) {
                out->x = map_to_world(tanks[i].pose.x);
                out->y = (int32_t)llround(tanks[i].pose.y * 1048576.0);
                out->z = map_to_world(tanks[i].pose.z);
                out->pitch = angle_to_dos(-tanks[i].pose.pitch);
                out->roll = angle_to_dos(tanks[i].pose.roll);
                out->yaw = angle_to_dos(tanks[i].pose.yaw);
            } else {
                out->x = (int32_t)((uint32_t)(obj->x + (def ? def->offset_x : 0)) & 0x0fffffffu);
                out->y = obj->y + (def ? def->offset_y : 0);
                out->z = (int32_t)((uint32_t)(obj->z + (def ? def->offset_z : 0)) & 0x0fffffffu);
                out->pitch = obj->pitch;
                out->roll = obj->roll;
                out->yaw = obj->yaw;
            }
            out->definition = obj->definition;
            out->strength = obj->strength;
            out->initial_strength = obj->initial_strength;
            if (obj->strength <= 0) {
                out->active = 0;
                out->state = DOS_WRECK_STATE;
            } else if (obj->destroyed) {
                out->active = 1;
                out->state = DOS_WRECK_STATE;
            } else {
                out->active = 1;
                out->state = 0;
            }
        }
    }

    if (pickups && pickups->items) {
        size_t n = pickups->count < TV_SAVE_MAX_PICKUPS ? pickups->count : TV_SAVE_MAX_PICKUPS;
        state->pickup_count = n;
        for (i = 0; i < n; ++i) {
            const TvPickup *p = &pickups->items[i];
            TvSavePickup *out = &state->pickups[i];
            out->x = map_to_world(p->x);
            out->y = (int32_t)llround(p->y * 1048576.0);
            out->z = map_to_world(p->z);
            out->radius = (int32_t)llround(p->radius * 1048576.0);
            out->type = p->type;
            out->active = p->active != 0;
        }
    }
}

int tv_savegame_apply(const TvSaveState *state, TvFlightCamera *camera,
                      double *speed, int *third_person, TvPlayerHealth *health,
                      TvPlayerWeapon *weapon, TvAfterburner *afterburner,
                      TvRoute *route, const TvMission *mission, TvObjects *objects,
                      TvFighter *fighters, TvTank *tanks, TvPickups *pickups,
                      const double pickup_radii[TV_PICKUP_TYPES],
                      const TvTerrain *terrain, unsigned char *found_tunnels,
                      size_t tunnel_count, unsigned *tunnels_found)
{
    size_t i;
    if (!state) return 0;

    if (camera) {
        camera->x = state->x;
        camera->y = state->y;
        camera->z = state->z;
        camera->yaw = state->yaw;
        camera->pitch = state->pitch;
        camera->roll = state->roll;
        if (terrain) {
            double floor_y = tv_terrain_height(terrain, camera->x, camera->z) + 0.25;
            if (camera->y < floor_y) camera->y = floor_y;
            if (camera->y > TV_FLIGHT_MAX_ALTITUDE) camera->y = TV_FLIGHT_MAX_ALTITUDE;
        }
    }
    if (speed) *speed = state->speed;
    if (third_person) *third_person = state->third_person != 0;

    if (health) {
        health->shields = state->shields > 0 ? state->shields : 1;
        health->difficulty = state->difficulty;
        health->invulnerable = state->invulnerable != 0;
        health->grace = 0;
        health->shake_time = 0;
        health->invisibility_time = 0;
        health->invincibility_time = 0;
    }

    if (weapon) {
        *weapon = (TvPlayerWeapon){0};
        weapon->pac_ammo = state->pac_ammo;
        weapon->pac_mode = state->pac_mode;
        weapon->ion_ammo = state->ion_ammo;
        weapon->ion_spread = state->ion_spread;
        weapon->rtl_ammo = state->rtl_ammo;
        weapon->rtl_mode = state->rtl_mode;
        weapon->mam_ammo = state->mam_ammo;
        weapon->sad_ammo = state->sad_ammo;
        weapon->swt_ammo = state->swt_ammo;
        weapon->dam_ammo = state->dam_ammo;
        weapon->selected = TV_GUN_PAC;
        tv_weapon_select(weapon, state->selected_weapon);
    }

    if (afterburner) {
        afterburner->fuel = state->afterburner_fuel;
        afterburner->active = 0;
        afterburner->burn_clock = 0;
    }

    if (route && mission) {
        size_t wp = (size_t)state->waypoint;
        if (wp > mission->waypoint_count) wp = mission->waypoint_count;
        if (wp == 0 && mission->waypoint_count > 1 && mission->waypoints[0].type == 6) wp = 1;
        route->waypoint = wp;
        route->finished = wp >= mission->waypoint_count && mission->waypoint_count > 0;
        route->notice = TV_ROUTE_NO_NOTICE;
        route->notice_time = 0;
        if (route->completed) {
            for (i = 0; i < mission->waypoint_count; ++i)
                route->completed[i] = i < wp ? 1 : 0;
        }
    }

    if (objects && objects->objects && state->object_count > 0) {
        size_t n = state->object_count < objects->object_count
                 ? state->object_count : objects->object_count;
        for (i = 0; i < n; ++i) {
            const TvSaveObject *s = &state->objects[i];
            TvObject *obj = &objects->objects[i];
            if (!s->active || s->strength <= 0) {
                obj->strength = 0;
                obj->destroyed = 1;
                if (fighters) fighters[i].enabled = 0;
                if (tanks) tanks[i].pose.enabled = 0;
            } else if (s->state == DOS_WRECK_STATE) {
                obj->destroyed = 1;
                obj->strength = s->strength;
                if (fighters) fighters[i].enabled = 0;
                if (tanks) tanks[i].pose.enabled = 0;
            } else {
                obj->strength = s->strength;
                obj->destroyed = 0;
                if (fighters && fighters[i].enabled) {
                    fighters[i].x = tv_world_to_map(s->x);
                    fighters[i].y = (double)s->y / 1048576.0;
                    fighters[i].z = tv_world_to_map(s->z);
                    fighters[i].yaw = dos_angle_unsigned(s->yaw);
                    fighters[i].pitch = -dos_angle_signed(s->pitch);
                    fighters[i].roll = dos_angle_signed(s->roll);
                } else if (tanks && tanks[i].pose.enabled) {
                    tanks[i].pose.x = tv_world_to_map(s->x);
                    tanks[i].pose.y = (double)s->y / 1048576.0;
                    tanks[i].pose.z = tv_world_to_map(s->z);
                    tanks[i].pose.yaw = dos_angle_unsigned(s->yaw);
                    tanks[i].pose.pitch = -dos_angle_signed(s->pitch);
                    tanks[i].pose.roll = dos_angle_signed(s->roll);
                }
            }
        }
    }

    if (pickups) {
        tv_pickups_free(pickups);
        for (i = 0; i < state->pickup_count; ++i) {
            const TvSavePickup *s = &state->pickups[i];
            if (s->type < 0 || s->type >= TV_PICKUP_TYPES) continue;
            double radius = s->radius > 0 ? (double)s->radius / 1048576.0
                          : (pickup_radii ? pickup_radii[s->type] : 0.125);
            TvPickup p = {
                .x = tv_world_to_map(s->x),
                .y = (double)s->y / 1048576.0,
                .z = tv_world_to_map(s->z),
                .radius = radius,
                .type = s->type,
                .active = s->active != 0
            };
            if (!photex_pickups_insert(pickups, &p)) return 0;
        }
    }

    if (found_tunnels) {
        unsigned found = 0;
        for (i = 0; i < tunnel_count; ++i) {
            found_tunnels[i] = i < TV_SAVE_MAX_TUNNELS && state->found_tunnels[i] ? 1 : 0;
            if (found_tunnels[i]) ++found;
        }
        if (tunnels_found) *tunnels_found = found;
    }

    return 1;
}
