#include <SDL3/SDL_main.h>
#include "movie.h"
#include "tv_data.h"
#include "render_readback.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

static void put32(unsigned char *p, unsigned value)
{
    for (int i = 0; i < 4; ++i) p[i] = (unsigned char)(value >> (i * 8));
}

static int save(const char *path, const unsigned char *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    int ok = fwrite(data, 1, size, file) == size;
    return fclose(file) == 0 && ok;
}

static unsigned char palette[768], rgba[320 * 200 * 4], previous[sizeof(rgba)];

static Uint32 skip_movie(void *userdata, SDL_TimerID id, Uint32 interval)
{
    (void)userdata; (void)id; (void)interval;
    SDL_Event event = {.type = SDL_EVENT_KEY_DOWN};
    event.key.key = SDLK_ESCAPE;
    if (!SDL_PushEvent(&event)) fprintf(stderr, "Cannot queue movie test skip: %s\n", SDL_GetError());
    return 0;
}

static int synthetic(void)
{
    unsigned char data[2048] = {0};
    char path[] = "/tmp/velocitor-movie-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    for (int i = 0; i < 256; ++i) memset(palette + i * 3, i, 3);
    put32(data, 2); put32(data + 4, 12);
    size_t pos = 16;
    data[pos++] = 1;
    for (int i = 0; i < 64; ++i) data[pos++] = (unsigned char)i;
    data[pos++] = 2; data[pos++] = 255; data[pos++] = 64; data[pos++] = 170;
    data[pos++] = 4;
    for (int i = 0; i < 8; ++i) data[pos++] = (unsigned char)(200 + i);
    for (int i = 0; i < 8; ++i) {
        data[pos++] = 0x55; data[pos++] = 0x33; data[pos++] = 0x0f;
    }
    pos += 597;
    put32(data + 12, (unsigned)(pos - 16));
    put32(data + 8, (unsigned)pos);
    put32(data + pos, 600); pos += 604;
    put32(data + pos, 5); data[pos + 4] = 3;
    memcpy(data + pos + 5, "\x80\x81\x82\x83", 4); pos += 9;
    CHECK(save(path, data, pos));
    TvMovie *movie = tv_movie_load(path, palette);
    CHECK(movie && tv_movie_frames(movie) == 2);
    size_t bytes;
    const unsigned char *audio = tv_movie_audio(movie, &bytes);
    CHECK(bytes == 4 && audio[0] == 128 && audio[3] == 131);
    CHECK(tv_movie_frame(movie, 0, rgba));
    for (int i = 0; i < 64; ++i)
        CHECK(rgba[((40 + i / 8) * 320 + i % 8) * 4] == i);
    for (int i = 0; i < 64; ++i)
        CHECK(rgba[((40 + i / 8) * 320 + 8 + i % 8) * 4] == 170);
    for (int i = 0; i < 64; ++i)
        CHECK(rgba[((40 + i / 8) * 320 + 16 + i % 8) * 4] == 200 + i % 8);
    CHECK(!rgba[0] && rgba[3] == 255 && !rgba[160 * 320 * 4]);
    memcpy(previous, rgba, sizeof(rgba));
    CHECK(tv_movie_frame(movie, 1, rgba) && !memcmp(previous, rgba, sizeof(rgba)));
    CHECK(tv_movie_frame(movie, 0, rgba) && !memcmp(previous, rgba, sizeof(rgba)));
    CHECK(!tv_movie_frame(movie, 2, rgba));

    CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO));
    SDL_Surface *surface = SDL_CreateSurface(640, 480, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *renderer = surface ? SDL_CreateSoftwareRenderer(surface) : NULL;
    CHECK(renderer);
    CHECK(tv_movie_play(movie, renderer, 1, 25) == 1);
    SDL_Event event = {.type = SDL_EVENT_KEY_DOWN};
    event.key.key = SDLK_SPACE;
    CHECK(SDL_PushEvent(&event));
    CHECK(tv_movie_play(movie, renderer, 0, 100) == 1);
    event.type = SDL_EVENT_QUIT;
    CHECK(SDL_PushEvent(&event));
    CHECK(tv_movie_play(movie, renderer, 0, 100) == 2);
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    tv_movie_free(movie);

    size_t audio_offset = pos - 9;
    put32(data + 8, 17);
    CHECK(save(path, data, pos));
    CHECK(!tv_movie_load(path, palette));
    put32(data + 8, (unsigned)(audio_offset - 604));
    put32(data + audio_offset, 49);
    unsigned char *wav = data + audio_offset + 5;
    memset(wav, 0, 48);
    memcpy(wav, "RIFF", 4); put32(wav + 4, 40);
    memcpy(wav + 8, "WAVEfmt ", 8); put32(wav + 16, 16);
    wav[20] = 1; wav[22] = 1;
    put32(wav + 24, 11025); put32(wav + 28, 11025);
    wav[32] = 1; wav[34] = 8;
    memcpy(wav + 36, "data", 4); put32(wav + 40, 4);
    memcpy(wav + 44, "\x80\x81\x82\x83", 4);
    CHECK(save(path, data, audio_offset + 53));
    movie = tv_movie_load(path, palette);
    CHECK(movie);
    audio = tv_movie_audio(movie, &bytes);
    CHECK(bytes == 4 && audio[0] == 128 && audio[3] == 131);
    tv_movie_free(movie);
    wav[22] = 2;
    CHECK(save(path, data, audio_offset + 53));
    CHECK(!tv_movie_load(path, palette));
    wav[22] = 1;
    put32(wav + 40, 5);
    CHECK(save(path, data, audio_offset + 53));
    CHECK(!tv_movie_load(path, palette));
    put32(data + audio_offset, 5);
    memcpy(data + audio_offset + 5, "\x80\x81\x82\x83", 4);

    data[16] = 5;
    CHECK(save(path, data, pos));
    movie = tv_movie_load(path, palette);
    CHECK(movie && !tv_movie_frame(movie, 0, rgba));
    tv_movie_free(movie);
    data[16] = 1;
    for (int run = 0; run <= 65; run += 65) {
        data[83] = (unsigned char)run;
        CHECK(save(path, data, pos));
        movie = tv_movie_load(path, palette);
        CHECK(movie && !tv_movie_frame(movie, 0, rgba));
        tv_movie_free(movie);
    }
    data[83] = 64;
    CHECK(save(path, data, pos - 1));
    CHECK(!tv_movie_load(path, palette));
    put32(data + 12, 0xffffffff);
    CHECK(save(path, data, pos));
    CHECK(!tv_movie_load(path, palette));
    put32(data + 4, 0xffffffff);
    CHECK(save(path, data, pos));
    CHECK(!tv_movie_load(path, palette));
    CHECK(!unlink(path));
    SDL_Quit();
    return 0;
}

static int real_data(int vulkan, const char *output)
{
    TvPod pod = {0};
    CHECK(tv_pod_read("TV/STARTUP.POD", &pod));
    const TvPodEntry *entry = tv_pod_find(&pod, "ART\\VGA.ACT");
    CHECK(entry && entry->size == 768);
    CHECK(tv_pod_read_entry("TV/STARTUP.POD", entry, palette, 768));
    tv_pod_free(&pod);
    CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO));
    if (vulkan) {
        CHECK(SDL_SetHintWithPriority("SDL_GPU_DRIVER", "vulkan", SDL_HINT_OVERRIDE));
        CHECK(SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "gpu", SDL_HINT_OVERRIDE));
    }
    SDL_Window *window = SDL_CreateWindow("Movie test", 640, 480, SDL_WINDOW_HIDDEN);
    CHECK(window);
    SDL_Renderer *renderer = SDL_CreateRenderer(window, vulkan ? "gpu" : "software");
    CHECK(renderer);
    const char *names[] = {"LVCR", "ENDG"};
    const size_t frames[] = {321, 1882}, samples[] = {253575, 1388228};
    for (size_t i = 0; i < 2; ++i) {
        char path[128];
        snprintf(path, sizeof(path), "TV/TVI/%s.TVI", names[i]);
        TvMovie *movie = tv_movie_load(path, palette);
        CHECK(movie && tv_movie_frames(movie) == frames[i]);
        size_t bytes;
        const unsigned char *audio = tv_movie_audio(movie, &bytes);
        CHECK(bytes == samples[i] && memcmp(audio, "RIFF", 4));
        for (size_t frame = 0; frame < frames[i]; ++frame) {
            CHECK(tv_movie_frame(movie, frame, rgba));
            for (size_t pixel = 0; pixel < 320 * 40; ++pixel)
                CHECK(!rgba[pixel * 4] && !rgba[pixel * 4 + 1] && !rgba[pixel * 4 + 2]);
            if (frame == frames[i] / 2 && output) {
                SDL_Surface *surface = SDL_CreateSurfaceFrom(320, 200, SDL_PIXELFORMAT_RGBA32, rgba, 1280);
                CHECK(surface);
                snprintf(path, sizeof(path), "%s.%s.bmp", output, names[i]);
                CHECK(SDL_SaveBMP(surface, path));
                SDL_DestroySurface(surface);
            }
        }
        SDL_TimerID timer = SDL_AddTimer(250, skip_movie, NULL);
        CHECK(timer);
        CHECK(tv_movie_play(movie, renderer, 1, 50) == 1);
        SDL_RemoveTimer(timer);
        tv_movie_free(movie);
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

int main(int argc, char **argv)
{
    CHECK(!synthetic());
    if (argc > 1) CHECK(!real_data(!strcmp(argv[1], "--vulkan"), argc > 2 ? argv[2] : NULL));
    puts("TVI decoding, delta frames, PCM audio and playback/skip checks passed.");
    return 0;
}
