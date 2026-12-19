#ifndef TV_UPDATER_H
#define TV_UPDATER_H

#include <stddef.h>

typedef struct {
    char version[32];
    char download_url[512];
} TvUpdateInfo;

/* Compares semantic versions (optional leading 'v' ignored, e.g. "0.4.1" vs
   "v0.5.0"). Returns 1 if candidate is strictly newer than current, else 0. */
int tv_version_is_newer(const char *current, const char *candidate);

/* Parses a GitHub Releases API JSON response and extracts tag_name plus the
   matching platform asset URL (.appimage on Linux, .zip on Windows). Only URLs
   belonging to nicktelindert/Velocitor are accepted. Returns 1 on match. */
int tv_updater_parse_release(const char *json, int want_windows, TvUpdateInfo *out);

/* Returns 1 if the current process can self-update in place (Linux AppImage
   via APPIMAGE env var, or Windows executable). */
int tv_updater_can_self_update(void);

/* Starts a non-blocking background thread that checks GitHub for a newer
   release than current_version. Safe to call offline; fails silently. */
void tv_updater_start_check(const char *current_version);

/* Polls the background check once. Returns 1 and fills `out` a single time
   when a newer release is available; returns 0 otherwise. */
int tv_updater_poll(TvUpdateInfo *out);

/* Downloads and installs the update described by `info`. On Linux AppImage
   this atomically replaces the AppImage and execs the new binary (never
   returning on success). On Windows it launches the swap-and-relaunch helper
   and returns 1 so the caller exits immediately. Returns 0 on failure. */
int tv_updater_apply(const TvUpdateInfo *info, char *error_out, size_t error_size);

/* Waits for any in-flight background check thread to finish on shutdown. */
void tv_updater_shutdown(void);

#endif
