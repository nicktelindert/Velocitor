#define _POSIX_C_SOURCE 200809L
#include "test_recording.h"
#include "tv_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    char temporary[4096];
    char temporary_output[4128];
    const char *output;
    int movie_test = argc > 1 && !strcmp(argv[1], "--movie");
    CHECK(argc == 1 || argc == 2 || (movie_test && argc == 3));
    if (argc == 1 || (movie_test && argc == 2)) {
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
    } else output = argv[movie_test ? 2 : 1];
    CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO));
    window = SDL_CreateWindow("recording test", 160, 120, SDL_WINDOW_HIDDEN);
    CHECK(window != NULL);
    renderer = SDL_CreateRenderer(window, "software");
    CHECK(renderer != NULL);
    audio = tv_audio_load("TV/STARTUP.POD");
    CHECK(audio != NULL);
    CHECK(tv_audio_start_music(audio, "TV/CDROM.POD", "ARTIC.LVL"));
    CHECK(tv_test_recording_open("unsupported.mp4", renderer, audio) == NULL);
    if (output == temporary_output) {
        CHECK(tv_test_recording_open(output, renderer, audio) == NULL);
        CHECK(unlink(output) == 0);
    }
    recording = tv_test_recording_open(output, renderer, audio);
    CHECK(recording != NULL);
    for (int i = 0; i < 120; ++i) {
        CHECK(SDL_SetRenderDrawColor(renderer, (Uint8)(i * 2), 80, 100, 255));
        CHECK(SDL_RenderClear(renderer));
        if (i == 30) tv_audio_play_pickup(audio);
        CHECK(tv_test_recording_frame(recording));
        CHECK(SDL_RenderPresent(renderer));
    }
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
        CHECK(tv_test_recording_movie(recording, movie, 100, &frames, 60) == 2);
        CHECK(frames == 60);
        tv_movie_free(movie);
    }
    CHECK(tv_test_recording_close(recording));
    if (output == temporary_output) CHECK(unlink(output) == 0 && rmdir(temporary) == 0);
    tv_audio_free(audio);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
