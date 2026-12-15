/* The game data installation flow (bug list feature 2). The original game
   read its TV directory from the CD-ROM or a folder next to the program;
   this port copies/extracts the data once into the OS-shared data directory
   (~/.local/share/Velocitor on Linux, %AppData%\Velocitor on Windows) and
   loads it from there, supporting DOS folders, Boosted Edition COMMON.POD
   (POD5), and ISO9660 disc images via native SDL3 dialogs. */
#include "install.h"
#include "../photex/resources/iso9660.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TV_DATA_MARKERS 2
#define TV_INSTALL_MAX_DEPTH 6

static const char *const tv_data_markers[TV_DATA_MARKERS] = {"CDROM.POD", "STARTUP.POD"};

char *tv_install_data_path(void)
{
    /* The test suite redirects the data root with TV_DATA_OVERRIDE; the
       player's own data lives in the flat OS-shared data root:
       ~/.local/share/Velocitor on Linux (XDG_DATA_HOME) and
       %AppData%\Velocitor on Windows. */
    const char *override = SDL_getenv("TV_DATA_OVERRIDE");
    char *path = NULL;
    if (override) return SDL_strdup(override);
#ifdef __WIN32__
    {
        const char *root = SDL_getenv("APPDATA");
        size_t size;
        if (!root) { fprintf(stderr, "Cannot locate the game data directory\n"); return NULL; }
        size = SDL_strlen(root) + sizeof("\\Velocitor");
        path = SDL_malloc(size);
        if (path) SDL_snprintf(path, size, "%s\\Velocitor", root);
    }
#else
    {
        const char *root = SDL_getenv("XDG_DATA_HOME");
        if (!root || !*root) {
            const char *home = SDL_getenv("HOME");
            size_t size;
            if (!home) { fprintf(stderr, "Cannot locate the game data directory\n"); return NULL; }
            size = SDL_strlen(home) + sizeof("/.local/share/Velocitor");
            path = SDL_malloc(size);
            if (path) SDL_snprintf(path, size, "%s/.local/share/Velocitor", home);
        } else {
            size_t size = SDL_strlen(root) + sizeof("/Velocitor");
            path = SDL_malloc(size);
            if (path) SDL_snprintf(path, size, "%s/Velocitor", root);
        }
    }
#endif
    if (path) SDL_CreateDirectory(path);
    else fprintf(stderr, "Cannot locate the game data directory\n");
    return path;
}

static char *joined_path(const char *directory, const char *name)
{
    size_t dlen = strlen(directory);
    size_t nlen = strlen(name);
    int has_sep = dlen > 0 && (directory[dlen - 1] == '/' || directory[dlen - 1] == '\\');
    char *path = SDL_malloc(dlen + nlen + (has_sep ? 1 : 2));
    if (path) {
        if (has_sep) SDL_snprintf(path, dlen + nlen + 1, "%s%s", directory, name);
        else SDL_snprintf(path, dlen + nlen + 2, "%s/%s", directory, name);
    } else {
        fprintf(stderr, "Cannot allocate the data path\n");
    }
    return path;
}

static void uppercase_copy(char *dst, size_t dst_size, const char *src)
{
    size_t i = 0;
    if (!dst_size) return;
    for (; src[i] && i + 1 < dst_size; ++i)
        dst[i] = (char)SDL_toupper((unsigned char)src[i]);
    dst[i] = '\0';
}

static int has_extension_ci(const char *name, const char *ext)
{
    size_t nlen = strlen(name), elen = strlen(ext);
    return nlen >= elen && SDL_strcasecmp(name + nlen - elen, ext) == 0;
}

static int make_directory(const char *path)
{
    if (SDL_CreateDirectory(path)) return 1;
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

/* Collects a directory's entries before recursing/modifying. */
typedef struct {
    char **names;
    size_t count, capacity;
} NameList;

static void namelist_free(NameList *list)
{
    for (size_t i = 0; i < list->count; ++i) SDL_free(list->names[i]);
    SDL_free(list->names);
    list->names = NULL;
    list->count = list->capacity = 0;
}

static SDL_EnumerationResult SDLCALL name_collector(void *userdata, const char *dirname, const char *fname)
{
    NameList *list = userdata;
    (void)dirname;
    if (list->count == list->capacity) {
        size_t next = list->capacity ? list->capacity * 2 : 16;
        char **grown = SDL_realloc(list->names, next * sizeof(char *));
        if (!grown) return SDL_ENUM_FAILURE;
        list->names = grown;
        list->capacity = next;
    }
    list->names[list->count] = SDL_strdup(fname);
    if (!list->names[list->count]) return SDL_ENUM_FAILURE;
    ++list->count;
    return SDL_ENUM_CONTINUE;
}

int tv_install_data_at(const char *directory)
{
    int present = 0;
    if (!directory) return 0;
    for (int i = 0; i < TV_DATA_MARKERS; ++i) {
        char *file = joined_path(directory, tv_data_markers[i]);
        SDL_PathInfo info;
        if (file && SDL_GetPathInfo(file, &info) && info.type == SDL_PATHTYPE_FILE) present = 1;
        else present = 0;
        SDL_free(file);
        if (!present) break;
    }
    return present;
}

int tv_install_data_present(void)
{
    char *data = tv_install_data_path();
    int present = tv_install_data_at(data);
    SDL_free(data);
    return present;
}

/* Copies one file (skips no-op when source and target resolve identically). */
static int copy_file(const char *source, const char *target)
{
    if (SDL_strcasecmp(source, target) == 0) return 1;
    SDL_IOStream *in = SDL_IOFromFile(source, "rb"), *out = NULL;
    char buffer[65536];
    size_t read;
    int ok = 0;
    if (!in) {
        fprintf(stderr, "Cannot open %s: %s\n", source, SDL_GetError());
        return 0;
    }
    out = SDL_IOFromFile(target, "wb");
    if (!out) {
        fprintf(stderr, "Cannot create %s: %s\n", target, SDL_GetError());
        goto done;
    }
    while ((read = SDL_ReadIO(in, buffer, sizeof(buffer))) > 0)
        if (SDL_WriteIO(out, buffer, read) != read) {
            fprintf(stderr, "Cannot write %s: %s\n", target, SDL_GetError());
            goto done;
        }
    ok = 1;
done:
    if (out && !SDL_CloseIO(out)) ok = 0;
    SDL_CloseIO(in);
    return ok;
}

/* Copies a slice [offset, offset + size) from an already-open stream to `target`. */
static int copy_stream_slice(SDL_IOStream *in, Sint64 offset, size_t size, const char *target)
{
    if (SDL_SeekIO(in, offset, SDL_IO_SEEK_SET) < 0) return 0;
    SDL_IOStream *out = SDL_IOFromFile(target, "wb");
    if (!out) {
        fprintf(stderr, "Cannot create %s: %s\n", target, SDL_GetError());
        return 0;
    }
    unsigned char buffer[65536];
    size_t remaining = size;
    int ok = 1;
    while (remaining > 0) {
        size_t chunk = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
        size_t got = SDL_ReadIO(in, buffer, chunk);
        if (got != chunk || SDL_WriteIO(out, buffer, got) != got) {
            fprintf(stderr, "Cannot extract %s: %s\n", target, SDL_GetError());
            ok = 0;
            break;
        }
        remaining -= got;
    }
    if (!SDL_CloseIO(out)) ok = 0;
    return ok;
}

static Uint32 read_le32(const unsigned char *p)
{
    return (Uint32)p[0] | ((Uint32)p[1] << 8) | ((Uint32)p[2] << 16) | ((Uint32)p[3] << 24);
}

/* Extracts CDROM.POD, STARTUP.POD, *.VOX and *.TVI from a Terminal Velocity:
   Boosted Edition POD5 archive (COMMON.POD) into `target`. */
static int extract_boosted_pod5(const char *pod5_path, const char *target)
{
    SDL_IOStream *in = SDL_IOFromFile(pod5_path, "rb");
    if (!in) return 0;
    Sint64 file_size = SDL_GetIOSize(in);
    unsigned char hdr[288];
    unsigned char *dir_buf = NULL;
    char *names_buf = NULL;
    char *tvi_dir = NULL;
    int got_cdrom = 0, got_startup = 0, ok = 0;

    if (file_size < 288 || SDL_ReadIO(in, hdr, sizeof(hdr)) != sizeof(hdr)
        || memcmp(hdr, "POD5", 4) != 0)
        goto done;

    Uint32 count = read_le32(hdr + 88);
    Uint32 dir_off = read_le32(hdr + 264);
    Uint32 names_sz = read_le32(hdr + 272);
    if (count == 0 || count > 65536 || names_sz == 0 || names_sz > 16 * 1024 * 1024)
        goto done;
    Sint64 dir_bytes = (Sint64)count * 28;
    if ((Sint64)dir_off + dir_bytes + (Sint64)names_sz > file_size)
        goto done;

    dir_buf = SDL_malloc((size_t)dir_bytes);
    names_buf = SDL_malloc((size_t)names_sz + 1);
    if (!dir_buf || !names_buf) goto done;

    if (SDL_SeekIO(in, (Sint64)dir_off, SDL_IO_SEEK_SET) < 0
        || SDL_ReadIO(in, dir_buf, (size_t)dir_bytes) != (size_t)dir_bytes
        || SDL_ReadIO(in, names_buf, (size_t)names_sz) != (size_t)names_sz)
        goto done;
    names_buf[names_sz] = '\0';

    if (!make_directory(target)) goto done;
    tvi_dir = joined_path(target, "TVI");
    if (!tvi_dir) goto done;

    for (Uint32 i = 0; i < count; ++i) {
        const unsigned char *rec = dir_buf + (size_t)i * 28;
        Uint32 name_off = read_le32(rec + 0);
        Uint32 size = read_le32(rec + 4);
        Uint32 offset = read_le32(rec + 8);
        Uint32 uncomp = read_le32(rec + 12);
        Uint32 comp = read_le32(rec + 16);
        if (comp != 0 || size != uncomp || name_off >= names_sz) continue;
        if ((Sint64)offset + (Sint64)size > file_size) continue;

        const char *entry_name = names_buf + name_off;
        const char *base = entry_name;
        const char *s1 = strrchr(base, '\\');
        if (s1) base = s1 + 1;
        const char *s2 = strrchr(base, '/');
        if (s2) base = s2 + 1;
        if (!*base) continue;

        char upper[128];
        uppercase_copy(upper, sizeof(upper), base);
        char *dst = NULL;
        if (strcmp(upper, "CDROM.POD") == 0) {
            dst = joined_path(target, "CDROM.POD");
            if (dst && copy_stream_slice(in, (Sint64)offset, size, dst)) got_cdrom = 1;
        } else if (strcmp(upper, "STARTUP.POD") == 0) {
            dst = joined_path(target, "STARTUP.POD");
            if (dst && copy_stream_slice(in, (Sint64)offset, size, dst)) got_startup = 1;
        } else if (has_extension_ci(upper, ".VOX")) {
            dst = joined_path(target, upper);
            if (dst) copy_stream_slice(in, (Sint64)offset, size, dst);
        } else if (has_extension_ci(upper, ".TVI")) {
            if (make_directory(tvi_dir)) {
                dst = joined_path(tvi_dir, upper);
                if (dst) copy_stream_slice(in, (Sint64)offset, size, dst);
            }
        }
        SDL_free(dst);
    }
    ok = got_cdrom && got_startup;

done:
    SDL_free(tvi_dir);
    SDL_free(names_buf);
    SDL_free(dir_buf);
    SDL_CloseIO(in);
    return ok;
}

/* Copies all *.TVI files from `tvi_source` into `<target>/TVI/<UPPER>.TVI`. */
static void copy_tvi_folder(const char *tvi_source, const char *target)
{
    NameList list = {NULL, 0, 0};
    if (!SDL_EnumerateDirectory(tvi_source, name_collector, &list)) {
        namelist_free(&list);
        return;
    }
    char *tvi_target = joined_path(target, "TVI");
    if (tvi_target) {
        int dir_made = 0;
        for (size_t i = 0; i < list.count; ++i) {
            const char *name = list.names[i];
            if (!has_extension_ci(name, ".TVI")) continue;
            char *src = joined_path(tvi_source, name);
            SDL_PathInfo info;
            if (src && SDL_GetPathInfo(src, &info) && info.type == SDL_PATHTYPE_FILE) {
                if (!dir_made) dir_made = make_directory(tvi_target);
                if (dir_made) {
                    char upper[128];
                    uppercase_copy(upper, sizeof(upper), name);
                    char *dst = joined_path(tvi_target, upper);
                    if (dst) {
                        copy_file(src, dst);
                        SDL_free(dst);
                    }
                }
            }
            SDL_free(src);
        }
        SDL_free(tvi_target);
    }
    namelist_free(&list);
}

/* Copies a discovered classic DOS game directory (`CDROM.POD`, `STARTUP.POD`,
   `*.VOX`, and `TVI/*.TVI`) into `target` with normalized uppercase names. */
static int copy_dos_game_dir(const char *source, const char *target)
{
    NameList list = {NULL, 0, 0};
    int got_cdrom = 0, got_startup = 0;
    if (!make_directory(target)) return 0;
    if (!SDL_EnumerateDirectory(source, name_collector, &list)) {
        namelist_free(&list);
        return 0;
    }
    char *tvi_target = joined_path(target, "TVI");
    for (size_t i = 0; i < list.count; ++i) {
        const char *name = list.names[i];
        char *src = joined_path(source, name);
        SDL_PathInfo info;
        if (!src || !SDL_GetPathInfo(src, &info)) { SDL_free(src); continue; }
        if (info.type == SDL_PATHTYPE_DIRECTORY) {
            if (SDL_strcasecmp(name, "TVI") == 0) copy_tvi_folder(src, target);
        } else if (info.type == SDL_PATHTYPE_FILE) {
            char upper[128];
            uppercase_copy(upper, sizeof(upper), name);
            char *dst = NULL;
            if (strcmp(upper, "CDROM.POD") == 0) {
                dst = joined_path(target, "CDROM.POD");
                if (dst && copy_file(src, dst)) got_cdrom = 1;
            } else if (strcmp(upper, "STARTUP.POD") == 0) {
                dst = joined_path(target, "STARTUP.POD");
                if (dst && copy_file(src, dst)) got_startup = 1;
            } else if (has_extension_ci(upper, ".VOX")) {
                dst = joined_path(target, upper);
                if (dst) copy_file(src, dst);
            } else if (has_extension_ci(upper, ".TVI") && tvi_target && make_directory(tvi_target)) {
                dst = joined_path(tvi_target, upper);
                if (dst) copy_file(src, dst);
            }
            SDL_free(dst);
        }
        SDL_free(src);
    }
    SDL_free(tvi_target);
    namelist_free(&list);
    return got_cdrom && got_startup;
}

/* Recursively searches `dir` (up to `depth`) for a directory containing both
   CDROM.POD and STARTUP.POD (case-insensitive). Returns a freshly allocated
   directory path, or NULL if not found. */
static char *find_dos_dir_recursive(const char *dir, int depth)
{
    NameList list = {NULL, 0, 0};
    int has_cdrom = 0, has_startup = 0;
    char *found = NULL;
    if (depth < 0 || !SDL_EnumerateDirectory(dir, name_collector, &list)) {
        namelist_free(&list);
        return NULL;
    }
    for (size_t i = 0; i < list.count; ++i) {
        const char *name = list.names[i];
        if (SDL_strcasecmp(name, "CDROM.POD") == 0) has_cdrom = 1;
        else if (SDL_strcasecmp(name, "STARTUP.POD") == 0) has_startup = 1;
    }
    if (has_cdrom && has_startup) {
        found = SDL_strdup(dir);
        namelist_free(&list);
        return found;
    }
    if (depth > 0) {
        for (size_t i = 0; i < list.count && !found; ++i) {
            const char *name = list.names[i];
            if (!name[0] || name[0] == '.') continue;
            char *child = joined_path(dir, name);
            SDL_PathInfo info;
            if (child && SDL_GetPathInfo(child, &info) && info.type == SDL_PATHTYPE_DIRECTORY)
                found = find_dos_dir_recursive(child, depth - 1);
            SDL_free(child);
        }
    }
    namelist_free(&list);
    return found;
}

/* Recursively searches `dir` (up to `depth`) for a Boosted Edition COMMON.POD
   (verified POD5 header). Returns a freshly allocated file path, or NULL. */
static char *find_boosted_pod5_recursive(const char *dir, int depth)
{
    NameList list = {NULL, 0, 0};
    char *found = NULL;
    if (depth < 0 || !SDL_EnumerateDirectory(dir, name_collector, &list)) {
        namelist_free(&list);
        return NULL;
    }
    for (size_t i = 0; i < list.count && !found; ++i) {
        const char *name = list.names[i];
        if (SDL_strcasecmp(name, "COMMON.POD") != 0) continue;
        char *cand = joined_path(dir, name);
        SDL_PathInfo info;
        if (cand && SDL_GetPathInfo(cand, &info) && info.type == SDL_PATHTYPE_FILE) {
            SDL_IOStream *in = SDL_IOFromFile(cand, "rb");
            unsigned char magic[4] = {0};
            if (in) {
                if (SDL_ReadIO(in, magic, 4) == 4 && memcmp(magic, "POD5", 4) == 0)
                    found = SDL_strdup(cand);
                SDL_CloseIO(in);
            }
        }
        SDL_free(cand);
    }
    if (!found && depth > 0) {
        for (size_t i = 0; i < list.count && !found; ++i) {
            const char *name = list.names[i];
            if (!name[0] || name[0] == '.') continue;
            char *child = joined_path(dir, name);
            SDL_PathInfo info;
            if (child && SDL_GetPathInfo(child, &info) && info.type == SDL_PATHTYPE_DIRECTORY)
                found = find_boosted_pod5_recursive(child, depth - 1);
            SDL_free(child);
        }
    }
    namelist_free(&list);
    return found;
}

int tv_install_from_folder(const char *source, const char *target)
{
    if (!source || !*source || !target || !*target) return 0;
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(source, &info)) return 0;
    /* If a user somehow passed a COMMON.POD file path directly, handle it cleanly. */
    if (info.type == SDL_PATHTYPE_FILE)
        return extract_boosted_pod5(source, target) && tv_install_data_at(target);
    if (info.type != SDL_PATHTYPE_DIRECTORY) return 0;

    char *dos_dir = find_dos_dir_recursive(source, TV_INSTALL_MAX_DEPTH);
    if (dos_dir) {
        int ok = copy_dos_game_dir(dos_dir, target);
        SDL_free(dos_dir);
        return ok && tv_install_data_at(target);
    }
    char *pod5 = find_boosted_pod5_recursive(source, TV_INSTALL_MAX_DEPTH);
    if (pod5) {
        int ok = extract_boosted_pod5(pod5, target);
        SDL_free(pod5);
        return ok && tv_install_data_at(target);
    }
    return 0;
}

/* Extracts one ISO9660 file record into `target`. */
static int extract_iso_file(TvIso *iso, const TvIsoEntry *entry, const char *target)
{
    size_t size = 0;
    void *data = tv_iso_read_file(iso, entry, &size);
    if (!data) return 0;
    SDL_IOStream *out = SDL_IOFromFile(target, "wb");
    if (!out || (size && SDL_WriteIO(out, data, size) != size)) {
        fprintf(stderr, "Cannot create %s: %s\n", target, SDL_GetError());
        if (out) SDL_CloseIO(out);
        SDL_free(data);
        return 0;
    }
    SDL_CloseIO(out);
    SDL_free(data);
    return 1;
}

/* Extracts *.TVI files from an ISO9660 TVI directory into `<target>/TVI/`. */
static void extract_iso_tvi_dir(TvIso *iso, const char *iso_tvi_path, const char *target)
{
    TvIsoDirectory dir = {0};
    if (!tv_iso_read_directory(iso, iso_tvi_path, &dir)) return;
    char *tvi_target = joined_path(target, "TVI");
    if (tvi_target) {
        int made = 0;
        for (size_t i = 0; i < dir.count; ++i) {
            const TvIsoEntry *e = &dir.entries[i];
            if (e->directory || !has_extension_ci(e->name, ".TVI")) continue;
            if (!made) made = make_directory(tvi_target);
            if (made) {
                char upper[128];
                uppercase_copy(upper, sizeof(upper), e->name);
                char *dst = joined_path(tvi_target, upper);
                if (dst) {
                    extract_iso_file(iso, e, dst);
                    SDL_free(dst);
                }
            }
        }
        SDL_free(tvi_target);
    }
    tv_iso_directory_free(&dir);
}

/* Recursively searches an ISO9660 image for a directory containing both
   CDROM.POD and STARTUP.POD, then extracts all game data into `target`. */
static int extract_iso_game_dir(TvIso *iso, const char *iso_path, const char *target, int depth)
{
    TvIsoDirectory dir = {0};
    int has_cdrom = 0, has_startup = 0, ok = 0;
    if (depth < 0 || !tv_iso_read_directory(iso, iso_path, &dir)) return 0;

    for (size_t i = 0; i < dir.count; ++i) {
        const TvIsoEntry *e = &dir.entries[i];
        if (e->directory) continue;
        if (SDL_strcasecmp(e->name, "CDROM.POD") == 0) has_cdrom = 1;
        else if (SDL_strcasecmp(e->name, "STARTUP.POD") == 0) has_startup = 1;
    }

    if (has_cdrom && has_startup) {
        int got_cdrom = 0, got_startup = 0;
        if (make_directory(target)) {
            char *tvi_target = joined_path(target, "TVI");
            for (size_t i = 0; i < dir.count; ++i) {
                const TvIsoEntry *e = &dir.entries[i];
                if (e->directory) {
                    if (SDL_strcasecmp(e->name, "TVI") == 0) {
                        char *sub = iso_path ? joined_path(iso_path, e->name) : SDL_strdup(e->name);
                        if (sub) {
                            extract_iso_tvi_dir(iso, sub, target);
                            SDL_free(sub);
                        }
                    }
                    continue;
                }
                char upper[128];
                uppercase_copy(upper, sizeof(upper), e->name);
                char *dst = NULL;
                if (strcmp(upper, "CDROM.POD") == 0) {
                    dst = joined_path(target, "CDROM.POD");
                    if (dst && extract_iso_file(iso, e, dst)) got_cdrom = 1;
                } else if (strcmp(upper, "STARTUP.POD") == 0) {
                    dst = joined_path(target, "STARTUP.POD");
                    if (dst && extract_iso_file(iso, e, dst)) got_startup = 1;
                } else if (has_extension_ci(upper, ".VOX")) {
                    dst = joined_path(target, upper);
                    if (dst) extract_iso_file(iso, e, dst);
                } else if (has_extension_ci(upper, ".TVI") && tvi_target && make_directory(tvi_target)) {
                    dst = joined_path(tvi_target, upper);
                    if (dst) extract_iso_file(iso, e, dst);
                }
                SDL_free(dst);
            }
            SDL_free(tvi_target);
        }
        ok = got_cdrom && got_startup;
    } else if (depth > 0) {
        for (size_t i = 0; i < dir.count && !ok; ++i) {
            const TvIsoEntry *e = &dir.entries[i];
            if (!e->directory) continue;
            char *sub = iso_path ? joined_path(iso_path, e->name) : SDL_strdup(e->name);
            if (sub) {
                ok = extract_iso_game_dir(iso, sub, target, depth - 1);
                SDL_free(sub);
            }
        }
    }

    tv_iso_directory_free(&dir);
    return ok;
}

int tv_install_from_iso(const char *image, const char *target)
{
    if (!image || !*image || !target || !*target) return 0;
    TvIso *iso = tv_iso_open(image);
    if (!iso) return 0;
    /* Retail discs put game data in \TVINST; fall back to recursive scan from root. */
    int ok = extract_iso_game_dir(iso, "TVINST", target, 2);
    if (!ok) ok = extract_iso_game_dir(iso, NULL, target, 4);
    tv_iso_close(iso);
    return ok && tv_install_data_at(target);
}

/* --- Cross-platform SDL3 native dialog flow --- */

typedef struct {
    SDL_Mutex *mutex;
    int done;
    char *selected;
} DialogState;

static void SDLCALL install_dialog_callback(void *userdata, const char *const *filelist, int filter)
{
    DialogState *state = userdata;
    (void)filter;
    SDL_LockMutex(state->mutex);
    if (filelist && filelist[0] && filelist[0][0])
        state->selected = SDL_strdup(filelist[0]);
    state->done = 1;
    SDL_UnlockMutex(state->mutex);
}

static char *wait_for_dialog(DialogState *state)
{
    for (;;) {
        SDL_PumpEvents();
        SDL_LockMutex(state->mutex);
        int done = state->done;
        SDL_UnlockMutex(state->mutex);
        if (done) break;
        SDL_Delay(16);
    }
    char *result = state->selected;
    state->selected = NULL;
    return result;
}

static char *pick_folder_dialog(SDL_Window *window)
{
    DialogState state = {SDL_CreateMutex(), 0, NULL};
    if (!state.mutex) return NULL;
    SDL_ShowOpenFolderDialog(install_dialog_callback, &state, window, NULL, false);
    char *picked = wait_for_dialog(&state);
    SDL_DestroyMutex(state.mutex);
    return picked;
}

static char *pick_iso_dialog(SDL_Window *window)
{
    static const SDL_DialogFileFilter filters[] = {
        {"ISO Disc Images", "iso;ISO"},
        {"All Files", "*"}
    };
    DialogState state = {SDL_CreateMutex(), 0, NULL};
    if (!state.mutex) return NULL;
    SDL_ShowOpenFileDialog(install_dialog_callback, &state, window, filters, 2, NULL, false);
    char *picked = wait_for_dialog(&state);
    SDL_DestroyMutex(state.mutex);
    return picked;
}

static TvInstallSource prompt_source_dialog(SDL_Window *window, const char *target_dir)
{
    static const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Quit"},
        {0, 2, "Select ISO"},
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Select Folder"}
    };
    char message[1024];
    SDL_snprintf(message, sizeof(message),
                 "No Terminal Velocity game data was found.\n\n"
                 "Choose where to install the game data from:\n"
                 "  - Select Folder: DOS game folder, mounted CD, or Steam/GOG Boosted Edition folder\n"
                 "  - Select ISO: Terminal Velocity CD-ROM .iso image\n\n"
                 "The game files will be copied to:\n%s",
                 target_dir);
    SDL_MessageBoxData box = {
        .flags = SDL_MESSAGEBOX_INFORMATION,
        .window = window,
        .title = "Velocitor - Install Game Data",
        .message = message,
        .numbuttons = (int)SDL_arraysize(buttons),
        .buttons = buttons
    };
    int choice = 0;
    if (!SDL_ShowMessageBox(&box, &choice)) return TV_INSTALL_NONE;
    if (choice == 1) return TV_INSTALL_FOLDER;
    if (choice == 2) return TV_INSTALL_ISO;
    return TV_INSTALL_NONE;
}

int tv_install_run(SDL_Window *window)
{
    char *data = tv_install_data_path();
    int installed = 0;
    int did_init_video = 0;
    if (!data) return 0;

    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            fprintf(stderr, "Cannot initialize SDL video for install dialogs: %s\n", SDL_GetError());
            SDL_free(data);
            return 0;
        }
        did_init_video = 1;
    }

    while (!installed) {
        TvInstallSource source = prompt_source_dialog(window, data);
        char *picked = NULL;
        if (source == TV_INSTALL_FOLDER) {
            picked = pick_folder_dialog(window);
            if (!picked) continue;
            installed = tv_install_from_folder(picked, data);
            if (!installed) {
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,
                    "Game Data Not Found",
                    "Could not find Terminal Velocity game data in the selected folder.\n\n"
                    "Expected either CDROM.POD + STARTUP.POD (DOS version) or COMMON.POD (Boosted Edition).",
                    window);
            }
            SDL_free(picked);
        } else if (source == TV_INSTALL_ISO) {
            picked = pick_iso_dialog(window);
            if (!picked) continue;
            installed = tv_install_from_iso(picked, data);
            if (!installed) {
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,
                    "Invalid ISO Image",
                    "Could not find CDROM.POD and STARTUP.POD inside the selected ISO image.",
                    window);
            }
            SDL_free(picked);
        } else {
            break;
        }
    }

    if (did_init_video) SDL_QuitSubSystem(SDL_INIT_VIDEO);
    SDL_free(data);
    return installed;
}
