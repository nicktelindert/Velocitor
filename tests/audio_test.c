#include <SDL3/SDL_main.h>
#include "../src/TV/audio/audio.c"

#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    Sint16 input[] = {10000, -10000, 20000, -20000};
    Sint16 output[4] = {0};
    Sound sound = {(Uint8 *)input, sizeof(input)};
    TvAudio audio = {.sound_volume = 100, .music_volume = 100};
    audio.voices[0] = (Voice){&sound, 0, 64, 32, 0};
    audio.voices[1] = (Voice){&sound, 0, 64, 32, 0};
    mix_audio(&audio, (Uint8 *)output, sizeof(output));
    CHECK(output[0] == 20000 && output[1] == -10000);
    CHECK(output[2] == 32767 && output[3] == -20000);
    CHECK(audio.voices[0].position == sizeof(input));
    audio.voices[0] = (Voice){&sound, sizeof(input), 64, 64, 1};
    audio.voices[1] = (Voice){0};
    mix_audio(&audio, (Uint8 *)output, sizeof(output));
    CHECK(output[0] == 10000 && output[2] == 20000);
    audio.sound_volume = 25;
    mix_audio(&audio, (Uint8 *)output, sizeof(output));
    CHECK(output[0] == 2500 && output[2] == 5000);
    audio.sound_volume = 0;
    mix_audio(&audio, (Uint8 *)output, sizeof(output));
    CHECK(output[0] == 0 && output[2] == 0);
    audio.effects_paused = 1;
    audio.sound_volume = 100;
    audio.voices[0].position = 0;
    mix_audio(&audio, (Uint8 *)output, sizeof(output));
    CHECK(!audio.voices[0].position && output[0] == 0);
    {
        const SDL_AudioSpec spec = {.format = SDL_AUDIO_S16, .channels = 2, .freq = SAMPLE_RATE};
        SDL_AudioStream *stream = SDL_CreateAudioStream(&spec, &spec);
        Sint16 streamed[2048 * 2];
        CHECK(stream);
        audio.effects_paused = 0;
        audio.voices[0] = (Voice){&sound, 0, 64, 32, 1};
        stream_audio(&audio, stream, sizeof(streamed), sizeof(streamed));
        CHECK(!audio.stream_failed);
        CHECK(SDL_GetAudioStreamAvailable(stream) == sizeof(streamed));
        CHECK(SDL_GetAudioStreamData(stream, streamed, sizeof(streamed)) == sizeof(streamed));
        for (size_t sample = 0; sample < SDL_arraysize(streamed); sample += 4) {
            CHECK(streamed[sample] == 10000 && streamed[sample + 1] == -5000);
            CHECK(streamed[sample + 2] == 20000 && streamed[sample + 3] == -10000);
        }
        SDL_DestroyAudioStream(stream);
    }
    if (argc > 1 && strcmp(argv[1], "--real-data") == 0) {
        TvAudio *real = tv_audio_load("TV/STARTUP.POD");
        TvFlightCamera camera = {0};
        size_t i;
        CHECK(real != NULL);
        CHECK(tv_audio_set_volume(real, 25, 50));
        SDL_LockAudioStream(real->stream);
        CHECK(!real->stream_failed);
        CHECK(real->sound_volume == 25 && real->music_volume == 50);
        SDL_UnlockAudioStream(real->stream);
        CHECK(tv_audio_set_volume(real, 100, 100));
        for (i = 0; i < SAMPLE_COUNT; ++i)
            CHECK(real->sounds[i].data != NULL && real->sounds[i].length > 0);
        tv_audio_play_projectile(real, 0, 0.5, 0, &camera);
        tv_audio_play_hit(real);
        SDL_Delay(100);
        SDL_LockAudioStream(real->stream);
        CHECK(real->voices[0].sound == &real->sounds[0] && real->voices[0].position > 0);
        CHECK(real->voices[1].sound == &real->sounds[2] && real->voices[1].position > 0);
        SDL_UnlockAudioStream(real->stream);
        tv_audio_play_projectile(real, 17, 0, 0, &camera);
        tv_audio_play_player_shot(real);
        SDL_LockAudioStream(real->stream);
        CHECK(real->voices[0].sound == &real->sounds[1]);
        CHECK(real->voices[2].sound == &real->sounds[7]);
        SDL_UnlockAudioStream(real->stream);
        tv_audio_afterburner(real, 1);
        SDL_LockAudioStream(real->stream);
        CHECK(real->voices[3].sound == &real->sounds[11] && real->voices[3].loop);
        CHECK(real->voices[1].sound == &real->sounds[10]);
        SDL_UnlockAudioStream(real->stream);
        tv_audio_afterburner(real, 0);
        SDL_LockAudioStream(real->stream);
        CHECK(!real->voices[3].sound && real->voices[1].sound == &real->sounds[12]);
        SDL_UnlockAudioStream(real->stream);
        tv_audio_play_scrape(real);
        SDL_LockAudioStream(real->stream);
        CHECK(real->voices[2].sound == &real->sounds[13]);
        SDL_UnlockAudioStream(real->stream);
        tv_audio_play_electric(real);
        SDL_LockAudioStream(real->stream);
        CHECK(real->voices[2].sound == &real->sounds[14]);
        SDL_UnlockAudioStream(real->stream);
        tv_audio_play_departure(real);
        SDL_LockAudioStream(real->stream);
        CHECK(real->voices[3].sound == &real->sounds[15] && !real->voices[3].loop);
        SDL_UnlockAudioStream(real->stream);
        tv_audio_play_warning(real);
        SDL_LockAudioStream(real->stream);
        CHECK(real->voices[3].sound == &real->sounds[16]);
        SDL_UnlockAudioStream(real->stream);
        tv_audio_stop_effects(real);
        SDL_LockAudioStream(real->stream);
        for (i = 0; i < AUDIO_CHANNELS; ++i) CHECK(!real->voices[i].sound);
        SDL_UnlockAudioStream(real->stream);
        if (argc > 2 && strcmp(argv[2], "--music") == 0) {
            double position;
            Sint16 music_buffer[44100 * 2];
            size_t nonzero = 0, sample;
            CHECK(tv_audio_start_music(real, "TV/CDROM.POD", "ARTIC.LVL"));
            int changed = 0;
            CHECK(tv_audio_start_boss_music(real, "TV/CDROM.POD", "creep.mod", &changed) && changed);
            CHECK(tv_audio_start_boss_music(real, "TV/CDROM.POD", "creep.mod", &changed) && !changed);
            CHECK(!tv_audio_start_boss_music(real, "TV/CDROM.POD", "missing.mod", &changed));
            CHECK(tv_audio_start_music(real, "TV/CDROM.POD", "ARTIC.LVL"));
            SDL_LockAudioStream(real->stream);
            CHECK(real->music != NULL && openmpt_module_get_repeat_count(real->music) == -1);
            {
                Sint16 reference[44100 * 2];
                double reference_energy = 0, mixed_energy = 0;
                CHECK(openmpt_module_set_position_seconds(real->music, 0) >= 0);
                CHECK(openmpt_module_read_interleaved_stereo(real->music, SAMPLE_RATE, 44100, reference) == 44100);
                CHECK(openmpt_module_set_position_seconds(real->music, 0) >= 0);
                mix_audio(real, (Uint8 *)music_buffer, sizeof(music_buffer));
                for (sample = 0; sample < SDL_arraysize(reference); ++sample) {
                    reference_energy += (double)reference[sample] * reference[sample];
                    mixed_energy += (double)music_buffer[sample] * music_buffer[sample];
                }
                CHECK(reference_energy > 0);
                double gain = sqrt(mixed_energy / reference_energy);
                printf("Music mixer gain at full volume: %.4f\n", gain);
                CHECK(gain > .98 && gain < 1.02);
            }
            position = openmpt_module_get_position_seconds(real->music);
            real->voices[2] = (Voice){&real->sounds[7], 0, 32, 32, 0};
            mix_audio(real, (Uint8 *)music_buffer, sizeof(music_buffer));
            CHECK(openmpt_module_get_position_seconds(real->music) > position);
            CHECK(real->voices[2].position > 0);
            CHECK(!real->music_failed);
            for (sample = 0; sample < sizeof(music_buffer) / sizeof(*music_buffer); ++sample)
                if (music_buffer[sample]) ++nonzero;
            CHECK(nonzero > 1000);
            CHECK(openmpt_module_get_duration_seconds(real->music) > 1);
            position = openmpt_module_set_position_seconds(real->music,
                openmpt_module_get_duration_seconds(real->music) - 0.1);
            mix_audio(real, (Uint8 *)music_buffer, sizeof(music_buffer));
            CHECK(!real->music_failed);
            CHECK(openmpt_module_get_position_seconds(real->music) > position + 0.9);
            nonzero = 0;
            for (sample = 0; sample < sizeof(music_buffer) / sizeof(*music_buffer); ++sample)
                if (music_buffer[sample]) ++nonzero;
            CHECK(nonzero > 1000);
            SDL_UnlockAudioStream(real->stream);
            CHECK(tv_audio_start_menu_music(real, "TV/STARTUP.POD"));
            CHECK(tv_audio_set_volume(real, 0, 0));
            tv_audio_pause_effects(real, 1);
            SDL_LockAudioStream(real->stream);
            CHECK(real->music && openmpt_module_get_repeat_count(real->music) == -1);
            mix_audio(real, (Uint8 *)music_buffer, sizeof(music_buffer));
            for (sample = 0; sample < sizeof(music_buffer) / sizeof(*music_buffer); ++sample)
                CHECK(music_buffer[sample] == 0);
            CHECK(!real->music_failed);
            SDL_UnlockAudioStream(real->stream);
        }
        tv_audio_free(real);
        SDL_Quit();
    }
    return 0;
}
