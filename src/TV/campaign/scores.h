#ifndef TV_SCORES_H
#define TV_SCORES_H

#include <stddef.h>
#include <stdint.h>

/* Original DOS Terminal Velocity (GAME.EXE 0x2ee70..0x2f13e) score.dat format:
   30-byte Words of Wisdom quote + 5 * 56-byte Top Aces entries = 310 bytes. */
enum {
    TV_SCORE_ENTRIES = 5,
    TV_SCORE_WISDOM_SIZE = 30,
    TV_SCORE_ENTRY_SIZE = 56,
    TV_SCORE_FILE_SIZE = TV_SCORE_WISDOM_SIZE + TV_SCORE_ENTRIES * TV_SCORE_ENTRY_SIZE
};

typedef struct {
    char name[20];
    char callsign[20];
    int32_t air;
    int32_t ground;
    int32_t green;
    int32_t score;
} TvScoreEntry;

typedef struct {
    char wisdom[TV_SCORE_WISDOM_SIZE];
    TvScoreEntry entries[TV_SCORE_ENTRIES];
} TvScoreTable;

/* Computes the original DOS score: air + ground - green (GAME.EXE 0x2f037). */
int32_t tv_scores_compute(int32_t air, int32_t ground, int32_t green);

/* Populates the 5 original DOS default Top Aces and quote. */
void tv_scores_default(TvScoreTable *table);

/* Builds "<dir>/score.dat" (or "score.dat" when dir is empty). */
void tv_scores_path(const char *dir, char *out, size_t out_size);

/* Loads score.dat from primary_dir (or fallback_dir), falling back to defaults. */
void tv_scores_load(const char *primary_dir, const char *fallback_dir, TvScoreTable *table);

/* Writes the exact 310-byte DOS score.dat file to primary_dir. */
int tv_scores_save(const char *primary_dir, const TvScoreTable *table);

/* Inserts a completed run into the table if it beats an existing score.
   Returns the achieved rank (0..4), or -1 if it did not make the Top 5. */
int tv_scores_submit(TvScoreTable *table, const char *name, const char *callsign,
                     int32_t air, int32_t ground, int32_t green);

#endif
