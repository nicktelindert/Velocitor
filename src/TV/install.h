#ifndef TV_INSTALL_H
#define TV_INSTALL_H

#include <SDL3/SDL.h>

/* The game data installation (bug list feature 2): the retail data lives
   in a TV directory that the original game found next to its executable.
   This port keeps it in the OS-shared data directory instead:
   ~/.local/share/Velocitor on Linux and %AppData%\Velocitor on Windows
   (SDL_GetPrefPath).

   When no data is installed there yet, the game asks where to install it
   from before it starts: an ISO image, a folder, or a CD-ROM drive. The
   sources share one behaviour: their TVINST directory (or the whole
   folder when the user selected one) is copied into the data directory,
   and the game then loads from there. */

/* The data root of the install destination; a fresh allocation (caller
   frees) or NULL when the OS provides none. */
char *tv_install_data_path(void);

/* True when the game data (CDROM.POD and STARTUP.POD) is installed in the
   data root. */
int tv_install_data_present(void);
/* True when a directory holds the game data (the original TV folder next
   to the program, kept as the legacy layout). */
int tv_install_data_at(const char *directory);

/* The install source the player chose. The CD-ROM scan was dropped with
   SDL3 (it removed the CD-ROM API): a physical disc installs through an
   ISO rip or a mounted folder instead. */
typedef enum {
    TV_INSTALL_NONE = 0,
    TV_INSTALL_ISO,
    TV_INSTALL_FOLDER
} TvInstallSource;

/* Installs game data (CDROM.POD, STARTUP.POD, *.VOX, TVI/*.TVI) from an
   ISO9660 image into `target`. Scans recursively if TVINST is absent.
   Returns 1 when CDROM.POD and STARTUP.POD are ready in `target`. */
int tv_install_from_iso(const char *image, const char *target);

/* Installs game data from a folder into `target`. Recursively scans `source`
   for either a classic DOS layout (CDROM.POD + STARTUP.POD) or a Terminal
   Velocity: Boosted Edition POD5 archive (COMMON.POD). Returns 1 on success. */
int tv_install_from_folder(const char *source, const char *target);

/* Runs the cross-platform SDL3 installation dialog flow when the data root
   has no game data: a choice dialog (Folder or ISO) followed by the native
   SDL3 folder or file picker, copying/extracting into the OS data directory.
   Returns 1 when the data is ready afterwards, 0 when the player cancelled. */
int tv_install_run(SDL_Window *window);

#endif