#define _POSIX_C_SOURCE 200809L
/* Darwin hides the mkdtemp prototype once _POSIX_C_SOURCE is defined. */
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "test_recording.h"
#include "tv_data.h"

#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    SDL_Window *window;
    SDL_Renderer *renderer;
    TvAudio *audio;
    TvTestRecording *recording;
    SDL_Surface *target = NULL;
    char temporary[4096];
    char temporary_output[4128];
    const char *output;
    int interactive = argc > 1 && !strcmp(argv[1], "--interactive-movie");
    int movie_test = argc > 1 && (!strcmp(argv[1], "--movie") || interactive);
    int rgba_target = argc > 1 && !strcmp(argv[1], "--rgba-target");
    CHECK(argc == 1 || argc == 2 || ((movie_test || rgba_target) && argc == 3));
    if (argc == 1 || ((movie_test || rgba_target) && argc == 2)) {
        const char *directory = getenv("TMPDIR");
        if (!directory || !*directory) directory = "/tmp";
        CHECK(snprintf(temporary, sizeof(temporary), "%s/velocitor-recording-test-XXXXXX", directory)
              < (int)sizeof(temporary));
        CHECK(mkdtemp(temporary) != NULL);
        CHECK(snprintf(temporary_output, sizeof(temporary_output), "%s/recording.webm", temporary)
              < (int)sizeof(temporary_output));
        FILE *existing = fopen(temporary_output, "wb");
        CHECK(existing != NULL && fclose(existing) == 0);
        output = temporary_output;
    } else output = argv[movie_test || rgba_target ? 2 : 1];
    CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO));
    window = SDL_CreateWindow("recording test", 160, 120, SDL_WINDOW_HIDDEN);
    CHECK(window != NULL);
    if (rgba_target) {
        target = SDL_CreateSurface(160, 120, SDL_PIXELFORMAT_RGBA32);
        CHECK(target != NULL);
        renderer = SDL_CreateSoftwareRenderer(target);
    } else renderer = SDL_CreateRenderer(window, "software");
    CHECK(renderer != NULL);
    if (rgba_target) {
        SDL_Surface *surface = SDL_RenderReadPixels(renderer, NULL);
        CHECK(surface != NULL && surface->format == SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(surface);
    }
    audio = tv_audio_load("TV/STARTUP.POD");
    CHECK(audio != NULL);
    CHECK(tv_audio_start_music(audio, "TV/CDROM.POD", "ARTIC.LVL"));
    CHECK(tv_test_recording_open("unsupported.mp4", renderer, audio, interactive) == NULL);
    if (output == temporary_output) {
        CHECK(tv_test_recording_open(output, renderer, audio, interactive) == NULL);
        CHECK(unlink(output) == 0);
    }
    recording = tv_test_recording_open(output, renderer, audio, interactive);
    CHECK(recording != NULL);
    Uint64 start = SDL_GetTicksNS();
    for (int i = 0; i < 120; ++i) {
        CHECK(SDL_SetRenderDrawColor(renderer, (Uint8)(i * 2), 80, 100, 255));
        CHECK(SDL_RenderClear(renderer));
        if (i == 30) tv_audio_play_pickup(audio);
        CHECK(tv_test_recording_frame(recording));
        CHECK(SDL_RenderPresent(renderer));
        tv_test_recording_wait(recording);
    }
    if (interactive) CHECK(SDL_GetTicksNS() - start >= 1800 * SDL_NS_PER_MS);
    if (movie_test) {
        TvPod pod = {0};
        unsigned char palette[768];
        long frames = 0;
        CHECK(tv_pod_read("TV/STARTUP.POD", &pod));
        const TvPodEntry *entry = tv_pod_find(&pod, "ART\\VGA.ACT");
        CHECK(entry && entry->size == sizeof(palette));
        CHECK(tv_pod_read_entry("TV/STARTUP.POD", entry, palette, sizeof(palette)));
        tv_pod_free(&pod);
        TvMovie *movie = tv_movie_load("TV/TVI/LVCR.TVI", palette);
        CHECK(movie != NULL);
        start = SDL_GetTicksNS();
        CHECK(tv_test_recording_movie(recording, movie, 100, &frames, 60) == 2);
        CHECK(frames == 60);
        if (interactive) CHECK(SDL_GetTicksNS() - start >= 900 * SDL_NS_PER_MS);
        tv_movie_free(movie);
    }
    CHECK(tv_test_recording_close(recording));
    if (output == temporary_output) {
        CHECK(unlink(output) == 0);
        const char *environment = getenv("TMPDIR");
        char *saved_tmpdir = environment ? strdup(environment) : NULL;
        CHECK(!environment || saved_tmpdir);
        CHECK(setenv("TMPDIR", temporary, 1) == 0);
        recording = tv_test_recording_open(output, renderer, audio, 0);
        CHECK(recording != NULL);
        CHECK(tv_test_recording_frame(recording));
        environment = getenv("PATH");
        char *saved_path = environment ? strdup(environment) : NULL;
        CHECK(!environment || saved_path);
        CHECK(setenv("PATH", "/nonexistent-velocitor-ffmpeg", 1) == 0);
        CHECK(!tv_test_recording_close(recording));
        CHECK((saved_path ? setenv("PATH", saved_path, 1) : unsetenv("PATH")) == 0);
        CHECK((saved_tmpdir ? setenv("TMPDIR", saved_tmpdir, 1) : unsetenv("TMPDIR")) == 0);
        free(saved_path);
        free(saved_tmpdir);
        CHECK(access(output, F_OK) != 0);
        glob_t files = {0};
        char pattern[4200];
        struct stat info;
        CHECK(snprintf(pattern, sizeof(pattern), "%s/velocitor-record-*/video.webm", temporary)
              < (int)sizeof(pattern));
        CHECK(glob(pattern, 0, NULL, &files) == 0 && files.gl_pathc == 1);
        CHECK(stat(files.gl_pathv[0], &info) == 0 && info.st_size > 0);
        CHECK(unlink(files.gl_pathv[0]) == 0);
        globfree(&files);
        CHECK(snprintf(pattern, sizeof(pattern), "%s/velocitor-record-*/audio.pcm", temporary)
              < (int)sizeof(pattern));
        CHECK(glob(pattern, 0, NULL, &files) == 0 && files.gl_pathc == 1);
        CHECK(stat(files.gl_pathv[0], &info) == 0 && info.st_size == 735 * 2 * sizeof(Sint16));
        CHECK(unlink(files.gl_pathv[0]) == 0);
        char *separator = strrchr(files.gl_pathv[0], '/');
        CHECK(separator != NULL);
        *separator = '\0';
        CHECK(rmdir(files.gl_pathv[0]) == 0);
        globfree(&files);

        char fake_ffmpeg[4128];
        CHECK(snprintf(fake_ffmpeg, sizeof(fake_ffmpeg), "%s/ffmpeg", temporary) < (int)sizeof(fake_ffmpeg));
        FILE *fake = fopen(fake_ffmpeg, "w");
        CHECK(fake != NULL);
        CHECK(fputs("#!/bin/sh\nfor arg do\n  if [ \"$arg\" = -n ]; then exit 1; fi\ndone\nexit 0\n", fake) >= 0);
        CHECK(fclose(fake) == 0 && chmod(fake_ffmpeg, 0700) == 0);
        environment = getenv("PATH");
        saved_path = environment ? strdup(environment) : NULL;
        CHECK(!environment || saved_path);
        environment = getenv("TMPDIR");
        saved_tmpdir = environment ? strdup(environment) : NULL;
        CHECK(!environment || saved_tmpdir);
        CHECK(setenv("PATH", temporary, 1) == 0 && setenv("TMPDIR", temporary, 1) == 0);
        recording = tv_test_recording_open(output, renderer, audio, 0);
        CHECK(recording != NULL);
        for (int i = 0; i < 20; ++i) {
            if (!tv_test_recording_frame(recording)) break;
        }
        CHECK(!tv_test_recording_close(recording));
        CHECK((saved_path ? setenv("PATH", saved_path, 1) : unsetenv("PATH")) == 0);
        CHECK((saved_tmpdir ? setenv("TMPDIR", saved_tmpdir, 1) : unsetenv("TMPDIR")) == 0);
        free(saved_path);
        free(saved_tmpdir);
        CHECK(access(output, F_OK) != 0 && unlink(fake_ffmpeg) == 0);
        files = (glob_t){0};
        CHECK(glob(pattern, 0, NULL, &files) == 0 && files.gl_pathc == 1);
        CHECK(unlink(files.gl_pathv[0]) == 0);
        separator = strrchr(files.gl_pathv[0], '/');
        CHECK(separator != NULL);
        *separator = '\0';
        CHECK(rmdir(files.gl_pathv[0]) == 0);
        globfree(&files);
        CHECK(rmdir(temporary) == 0);
    }
    tv_audio_free(audio);
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(target);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
