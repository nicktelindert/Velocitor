#include "scores.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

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

int32_t tv_scores_compute(int32_t air, int32_t ground, int32_t green)
{
    return air + ground - green;
}

void tv_scores_default(TvScoreTable *table)
{
    static const char *const names[TV_SCORE_ENTRIES] = {"Mark", "Brett", "Karl", "Drew", "Joe"};
    static const char *const calls[TV_SCORE_ENTRIES] = {
        "Ice Man", "Bandit", "Maniac", "Drewbie", "Wolverine"
    };
    *table = (TvScoreTable){0};
    SDL_strlcpy(table->wisdom, "Order the game today!", sizeof(table->wisdom));
    for (int i = 0; i < TV_SCORE_ENTRIES; ++i) {
        int32_t val = TV_SCORE_ENTRIES - i;
        SDL_strlcpy(table->entries[i].name, names[i], sizeof(table->entries[i].name));
        SDL_strlcpy(table->entries[i].callsign, calls[i], sizeof(table->entries[i].callsign));
        table->entries[i].air = val;
        table->entries[i].ground = val;
        table->entries[i].green = val;
        table->entries[i].score = val;
    }
}

void tv_scores_path(const char *dir, char *out, size_t out_size)
{
    if (!out || !out_size) return;
    if (dir && dir[0]) {
        size_t len = strlen(dir);
        int sep = dir[len - 1] == '/' || dir[len - 1] == '\\';
        SDL_snprintf(out, out_size, "%s%sscore.dat", dir, sep ? "" : "/");
    } else {
        SDL_snprintf(out, out_size, "score.dat");
    }
}

static int read_score_file(const char *path, TvScoreTable *table)
{
    unsigned char buf[TV_SCORE_FILE_SIZE];
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    size_t got = fread(buf, 1, sizeof(buf), fp);
    fclose(fp);
    if (got != sizeof(buf)) return 0;
    *table = (TvScoreTable){0};
    read_cstr(buf, TV_SCORE_WISDOM_SIZE, table->wisdom, sizeof(table->wisdom));
    for (int i = 0; i < TV_SCORE_ENTRIES; ++i) {
        const unsigned char *e = buf + TV_SCORE_WISDOM_SIZE + (size_t)i * TV_SCORE_ENTRY_SIZE;
        read_cstr(e + 0x00, 20, table->entries[i].name, sizeof(table->entries[i].name));
        read_cstr(e + 0x14, 20, table->entries[i].callsign, sizeof(table->entries[i].callsign));
        table->entries[i].air = read_le32(e + 0x28);
        table->entries[i].ground = read_le32(e + 0x2c);
        table->entries[i].green = read_le32(e + 0x30);
        table->entries[i].score = read_le32(e + 0x34);
    }
    return 1;
}

typedef struct {
    const char *target_name;
    char found_name[128];
} ScoreCiCtx;

static SDL_EnumerationResult SDLCALL score_ci_cb(void *userdata, const char *dirname, const char *fname)
{
    ScoreCiCtx *ctx = userdata;
    (void)dirname;
    if (SDL_strcasecmp(fname, ctx->target_name) == 0) {
        SDL_strlcpy(ctx->found_name, fname, sizeof(ctx->found_name));
        return SDL_ENUM_SUCCESS;
    }
    return SDL_ENUM_CONTINUE;
}

static int read_score_in_dir(const char *dir, TvScoreTable *table)
{
    char path[1024];
    size_t len;
    int sep;
    if (!dir || !dir[0]) return 0;
    len = strlen(dir);
    sep = dir[len - 1] == '/' || dir[len - 1] == '\\';
    SDL_snprintf(path, sizeof(path), "%s%sscore.dat", dir, sep ? "" : "/");
    if (read_score_file(path, table)) return 1;
    SDL_snprintf(path, sizeof(path), "%s%sSCORE.DAT", dir, sep ? "" : "/");
    if (read_score_file(path, table)) return 1;
    ScoreCiCtx ctx = {"score.dat", ""};
    SDL_EnumerateDirectory(dir, score_ci_cb, &ctx);
    if (ctx.found_name[0]) {
        SDL_snprintf(path, sizeof(path), "%s%s%s", dir, sep ? "" : "/", ctx.found_name);
        if (read_score_file(path, table)) return 1;
    }
    return 0;
}

void tv_scores_load(const char *primary_dir, const char *fallback_dir, TvScoreTable *table)
{
    if (read_score_in_dir(primary_dir, table)) return;
    if (fallback_dir && fallback_dir[0]
        && (!primary_dir || strcmp(primary_dir, fallback_dir) != 0)
        && read_score_in_dir(fallback_dir, table))
        return;
    tv_scores_default(table);
}

int tv_scores_save(const char *primary_dir, const TvScoreTable *table)
{
    unsigned char buf[TV_SCORE_FILE_SIZE];
    char path[1024];
    FILE *fp;
    if (!table) return 0;
    memset(buf, 0, sizeof(buf));
    write_cstr(buf, TV_SCORE_WISDOM_SIZE, table->wisdom);
    for (int i = 0; i < TV_SCORE_ENTRIES; ++i) {
        unsigned char *e = buf + TV_SCORE_WISDOM_SIZE + (size_t)i * TV_SCORE_ENTRY_SIZE;
        write_cstr(e + 0x00, 20, table->entries[i].name);
        write_cstr(e + 0x14, 20, table->entries[i].callsign);
        write_le32(e + 0x28, table->entries[i].air);
        write_le32(e + 0x2c, table->entries[i].ground);
        write_le32(e + 0x30, table->entries[i].green);
        write_le32(e + 0x34, table->entries[i].score);
    }
    tv_scores_path(primary_dir, path, sizeof(path));
    fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "Cannot open score file for writing: %s\n", path);
        return 0;
    }
    int ok = fwrite(buf, 1, sizeof(buf), fp) == sizeof(buf);
    if (fclose(fp) != 0) ok = 0;
    return ok;
}

int tv_scores_submit(TvScoreTable *table, const char *name, const char *callsign,
                     int32_t air, int32_t ground, int32_t green)
{
    int32_t score = tv_scores_compute(air, ground, green);
    int rank = -1;
    if (!table) return -1;
    for (int i = 0; i < TV_SCORE_ENTRIES; ++i) {
        if (score > table->entries[i].score) {
            rank = i;
            break;
        }
    }
    if (rank < 0) return -1;
    for (int i = TV_SCORE_ENTRIES - 1; i > rank; --i)
        table->entries[i] = table->entries[i - 1];
    table->entries[rank] = (TvScoreEntry){
        .air = air, .ground = ground, .green = green, .score = score
    };
    SDL_strlcpy(table->entries[rank].name, name && *name ? name : "John Doe",
                sizeof(table->entries[rank].name));
    SDL_strlcpy(table->entries[rank].callsign, callsign && *callsign ? callsign : "Ice Man",
                sizeof(table->entries[rank].callsign));
    return rank;
}
