/* The game data installation flow (bug list feature 2). The original game
   read its TV directory from the CD-ROM or a folder next to the program;
   this port copies the data once into the OS-shared data directory and
   loads it from there, so the disc or the source folder can go away. */
#include "install.h"
#include "../photex/resources/iso9660.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The two archives whose presence marks installed data: the levels and the
   front end. */
#define TV_DATA_MARKERS 2
static const char *const tv_data_markers[TV_DATA_MARKERS] = {"CDROM.POD", "STARTUP.POD"};

char *tv_install_data_path(void)
{
    /* The test suite redirects the data root with TV_DATA_OVERRIDE; the
       player's own data lives in the flat OS-shared data root
       (bug list feature 2): ~/.local/share/Velocitor on Linux
       (XDG_DATA_HOME), %AppData%\\Velocitor on Windows and
       ~/Library/Application Support/Velocitor on macOS. SDL_GetPrefPath
       nests an org/app pair, so the flat directory is derived from the
       same environment roots. */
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
#elif defined(__APPLE__)
    {
        const char *home = SDL_getenv("HOME");
        size_t size;
        if (!home) { fprintf(stderr, "Cannot locate the game data directory\n"); return NULL; }
        size = SDL_strlen(home) + sizeof("/Library/Application Support/Velocitor");
        path = SDL_malloc(size);
        if (path) SDL_snprintf(path, size, "%s/Library/Application Support/Velocitor", home);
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
    size_t size = strlen(directory) + strlen(name) + 2;
    char *path = SDL_malloc(size);
    if (path) SDL_snprintf(path, size, "%s/%s", directory, name);
    else fprintf(stderr, "Cannot allocate the data path\n");
    return path;
}

int tv_install_data_at(const char *directory)
{
    int present = 0;
    if (!directory) return 0;
    for (int i = 0; i < TV_DATA_MARKERS; ++i) {
        char *file = joined_path(directory, tv_data_markers[i]);
        SDL_PathInfo info;
        if (file && SDL_GetPathInfo(file, &info) && info.type != SDL_PATHTYPE_NONE) present = 1;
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

/* Copies one file. */
static int copy_file(const char *source, const char *target)
{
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

static int make_directory(const char *path)
{
    if (SDL_CreateDirectory(path)) return 1;
    /* The directory may exist already; that counts as success. */
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

/* Collects a directory's entries (modifying a directory while it is being
   enumerated is not portable, so the names are gathered first). */
typedef struct {
    char **names;
    size_t count, capacity;
} NameList;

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

/* Recursively copies the folder `source` into the folder `target`. */
static int copy_tree(const char *source, const char *target)
{
    NameList list = {NULL, 0, 0};
    int ok = 1;
    if (!make_directory(target)) {
        fprintf(stderr, "Cannot create %s\n", target);
        return 0;
    }
    if (!SDL_EnumerateDirectory(source, name_collector, &list)) {
        fprintf(stderr, "Cannot list %s: %s\n", source, SDL_GetError());
        return 0;
    }
    for (size_t i = 0; i < list.count && ok; ++i) {
        const char *name = list.names[i];
        char *child = joined_path(source, name);
        char *target_child = joined_path(target, name);
        SDL_PathInfo info;
        if (!child || !target_child) ok = 0;
        else if (!strcmp(name, ".") || !strcmp(name, "..")) ok = 1;
        else if (!SDL_GetPathInfo(child, &info)) {
            fprintf(stderr, "Cannot inspect %s: %s\n", child, SDL_GetError());
            ok = 0;
        } else if (info.type == SDL_PATHTYPE_DIRECTORY) ok = copy_tree(child, target_child);
        else if (info.type == SDL_PATHTYPE_FILE) ok = copy_file(child, target_child);
        SDL_free(child);
        SDL_free(target_child);
    }
    for (size_t i = 0; i < list.count; ++i) SDL_free(list.names[i]);
    SDL_free(list.names);
    return ok;
}

/* Extracts one ISO9660 file record into `target`. */
static int extract_file(TvIso *iso, const TvIsoEntry *entry, const char *target)
{
    void *data;
    size_t size = 0;
    SDL_IOStream *out;
    data = tv_iso_read_file(iso, entry, &size);
    if (!data) return 0;
    out = SDL_IOFromFile(target, "wb");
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

/* Recursively extracts the ISO9660 directory `source` into `target`. */
static int extract_tree(TvIso *iso, const char *source, const char *target)
{
    TvIsoDirectory directory = {0};
    int ok = 1;
    if (!tv_iso_read_directory(iso, source, &directory)) return 0;
    if (!make_directory(target)) return 0;
    for (size_t i = 0; i < directory.count && ok; ++i) {
        const TvIsoEntry *entry = &directory.entries[i];
        char *target_child = joined_path(target, entry->name);
        if (!target_child) ok = 0;
        else if (entry->directory) {
            char *child = joined_path(source, entry->name);
            if (!child) ok = 0;
            else {
                ok = extract_tree(iso, child, target_child);
                SDL_free(child);
            }
        } else ok = extract_file(iso, entry, target_child);
        SDL_free(target_child);
    }
    tv_iso_directory_free(&directory);
    return ok;
}

/* The retail discs carry the game data in \TVINST; a folder source may be
   the TVINST directory itself or its parent. */
static int install_from_iso(const char *image, const char *target)
{
    TvIso *iso = tv_iso_open(image);
    int ok;
    if (!iso) return 0;
    ok = extract_tree(iso, "TVINST", target);
    tv_iso_close(iso);
    return ok;
}

/* Prompts one line of text on the terminal. Returns NULL when empty. */
static char *prompt_line(const char *text)
{
    char buffer[1024];
    fputs(text, stdout);
    fflush(stdout);
    if (!fgets(buffer, sizeof(buffer), stdin)) return NULL;
    buffer[strcspn(buffer, "\r\n")] = 0;
    if (!buffer[0]) return NULL;
    return SDL_strdup(buffer);
}

/* SDL3 removed the CD-ROM API: a physical disc installs through an ISO rip
   or a mounted folder, so the flow offers the two file sources only. */

/* The interactive source choice: 1 = an ISO image, 2 = a folder, anything
   else declines. A mounted CD-ROM installs through the folder source. */
static TvInstallSource prompt_source(void)
{
    char buffer[64];
    puts("");
    puts("No Terminal Velocity game data is installed.");
    puts("Choose an installation source:");
    puts("  1. ISO disc image");
    puts("  2. Folder with the game data");
    fputs("Selection [1-2, empty = quit]: ", stdout);
    fflush(stdout);
    if (!fgets(buffer, sizeof(buffer), stdin)) return TV_INSTALL_NONE;
    buffer[strcspn(buffer, "\r\n")] = 0;
    if (!strcmp(buffer, "1")) return TV_INSTALL_ISO;
    if (!strcmp(buffer, "2")) return TV_INSTALL_FOLDER;
    return TV_INSTALL_NONE;
}

int tv_install_run(SDL_Window *window)
{
    char *data = NULL;
    int installed = 0;
    (void)window;
    data = tv_install_data_path();
    if (!data) return 0;
    while (!installed) {
        TvInstallSource source = prompt_source();
        char *answer;
        switch (source) {
        case TV_INSTALL_ISO:
            answer = prompt_line("ISO image path: ");
            if (answer) {
                installed = install_from_iso(answer, data);
                if (!installed) puts("The ISO image did not contain the game data.");
                SDL_free(answer);
            }
            break;
        case TV_INSTALL_FOLDER:
            answer = prompt_line("Folder path: ");
            if (answer) {
                installed = copy_tree(answer, data);
                if (!installed) puts("The folder did not contain the game data.");
                SDL_free(answer);
            }
            break;
        default:
            goto done;
        }
        if (installed && !tv_install_data_present()) {
            puts("The installation did not produce a complete game data set.");
            installed = 0;
        }
    }
done:
    SDL_free(data);
    return installed;
}