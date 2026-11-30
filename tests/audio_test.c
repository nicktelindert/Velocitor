#include "../src/audio.c"

#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    Sint16 input[] = {10000, -10000, 20000, -20000};
    Sint16 output[4] = {0};
    Sound sound = {(Uint8 *)input, sizeof(input)};
    TvAudio audio = {0};
    audio.voices[0] = (Voice){&sound, 0, 64, 32};
    audio.voices[1] = (Voice){&sound, 0, 64, 32};
    mix_audio(&audio, (Uint8 *)output, sizeof(output));
    CHECK(output[0] == 20000 && output[1] == -10000);
    CHECK(output[2] == 32767 && output[3] == -20000);
    CHECK(audio.voices[0].position == sizeof(input));
    if (argc > 1 && strcmp(argv[1], "--real-data") == 0) {
        TvAudio *real = tv_audio_load("TV/STARTUP.POD");
        TvFlightCamera camera = {0};
        size_t i;
        CHECK(real != NULL);
        for (i = 0; i < SAMPLE_COUNT; ++i)
            CHECK(real->sounds[i].data != NULL && real->sounds[i].length > 0);
        tv_audio_play_projectile(real, 0, 0.5, 0, &camera);
        tv_audio_play_hit(real);
        SDL_Delay(100);
        SDL_LockAudioDevice(real->device);
        CHECK(real->voices[0].sound == &real->sounds[0] && real->voices[0].position > 0);
        CHECK(real->voices[1].sound == &real->sounds[2] && real->voices[1].position > 0);
        SDL_UnlockAudioDevice(real->device);
        tv_audio_play_projectile(real, 17, 0, 0, &camera);
        SDL_LockAudioDevice(real->device);
        CHECK(real->voices[0].sound == &real->sounds[1]);
        SDL_UnlockAudioDevice(real->device);
        tv_audio_free(real);
        SDL_Quit();
    }
    return 0;
}
