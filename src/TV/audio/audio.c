#include "audio.h"
#include "tv_data.h"
#include "text_resource.h"

#include <SDL3/SDL.h>
#include <libopenmpt/libopenmpt.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { SAMPLE_RATE = 44100, SAMPLE_COUNT = 18, AUDIO_CHANNELS = 4 };
typedef struct {
    Uint8 *data;
    Uint32 length;
} Sound;
typedef struct {
    const Sound *sound;
    Uint32 position;
    int left, right;
    int loop;
} Voice;
struct TvAudio {
    SDL_AudioStream *stream;
    Sound sounds[SAMPLE_COUNT];
    Voice voices[AUDIO_CHANNELS];
    unsigned hit_index;
    openmpt_module *music;
    int music_failed;
    int sound_volume, music_volume, effects_paused;
    int stream_failed;
    char music_name[33];
};

static void mix_audio(void *userdata, Uint8 *stream, int length)
{
    TvAudio *audio = userdata;
    Sint16 *out = (Sint16 *)stream;
    int frames = length / (int)(2 * sizeof(*out)), i, ch;
    Sint16 music[1024 * 2];
    SDL_memset(stream, 0, (size_t)length);
    for (i = 0; i < frames;) {
        int count = SDL_min(1024, frames - i), j;
        size_t decoded = 0;
        if (audio->music && !audio->music_failed) {
            decoded = openmpt_module_read_interleaved_stereo(audio->music, SAMPLE_RATE, (size_t)count, music);
            if (decoded != (size_t)count) {
                fprintf(stderr, "Music playback stopped unexpectedly\n");
                audio->music_failed = 1;
            }
        }
        for (j = 0; j < count; ++j) {
            int left = (size_t)j < decoded ? music[j * 2] * audio->music_volume / 100 : 0;
            int right = (size_t)j < decoded ? music[j * 2 + 1] * audio->music_volume / 100 : 0;
            for (ch = 0; ch < AUDIO_CHANNELS; ++ch) {
                Voice *voice = &audio->voices[ch];
                const Sint16 *samples;
                if (!voice->sound || audio->effects_paused) continue;
                if (voice->position + 4 > voice->sound->length) {
                    if (!voice->loop) continue;
                    voice->position = 0;
                }
                samples = (const Sint16 *)(voice->sound->data + voice->position);
                left += samples[0] * voice->left / 64 * audio->sound_volume / 100;
                right += samples[1] * voice->right / 64 * audio->sound_volume / 100;
                voice->position += 4;
            }
            out[2 * (i + j)] = (Sint16)SDL_clamp(left, -32768, 32767);
            out[2 * (i + j) + 1] = (Sint16)SDL_clamp(right, -32768, 32767);
        }
        i += count;
    }
}

static void stream_audio(void *userdata, SDL_AudioStream *stream, int additional, int total)
{
    TvAudio *audio = userdata;
    Sint16 buffer[1024 * 2];
    (void)total;
    while (additional > 0 && !audio->stream_failed) {
        int length = SDL_min(additional, (int)sizeof(buffer));
        length -= length % (int)(2 * sizeof(*buffer));
        if (!length) break;
        mix_audio(audio, (Uint8 *)buffer, length);
        if (!SDL_PutAudioStreamData(stream, buffer, length)) {
            fprintf(stderr, "Cannot queue mixed audio: %s\n", SDL_GetError());
            audio->stream_failed = 1;
        }
        additional -= length;
    }
}

static int start_music(TvAudio *audio, const char *path, const char *level, const char *track, int *changed)
{
    TvPod pod = {0};
    TextFile descriptor = {0};
    const TvPodEntry *entry;
    char level_name[33], music_name[33], line[128];
    unsigned char *data = NULL;
    openmpt_module *module = NULL;
    const char *error_message = NULL;
    int i, error = 0, ok = 0;
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open music archive: %s\n", path); goto done;
    }
    if (track) {
        if (!tv_resource_name(music_name, "MUSIC\\", track)) goto done;
    } else if (level) {
        if (!tv_resource_name(level_name, "LEVELS\\", level)
            || !tv_read_text(path, &pod, level_name, &descriptor)) goto done;
        for (i = 0; i <= 14; ++i) {
            if (!tv_next_line(&descriptor, line, sizeof(line))) {
                fprintf(stderr, "Invalid level music descriptor: %s\n", level_name); goto done;
            }
        }
        if (!tv_resource_name(music_name, "MUSIC\\", line)) goto done;
    } else {
        SDL_strlcpy(music_name, "MUSIC\\SEX.MOD", sizeof(music_name));
    }
    if (track && !strcmp(audio->music_name, music_name)) {
        *changed = 0;
        ok = 1;
        goto done;
    }
    entry = tv_pod_find(&pod, music_name);
    if (!entry || !entry->size) {
        fprintf(stderr, "Missing level music: %s\n", music_name); goto done;
    }
    data = malloc(entry->size);
    if (!data) { fprintf(stderr, "Cannot allocate level music\n"); goto done; }
    if (!tv_pod_read_entry(path, entry, data, entry->size)) {
        fprintf(stderr, "Cannot read level music: %s\n", music_name); goto done;
    }
    module = openmpt_module_create_from_memory2(data, entry->size, NULL, NULL,
                                                  openmpt_error_func_store, NULL,
                                                  &error, &error_message, NULL);
    if (!module) {
        fprintf(stderr, "Cannot decode music %s: %s\n", music_name,
                error_message ? error_message : "unknown error"); goto done;
    }
    if (!openmpt_module_set_repeat_count(module, -1)) {
        fprintf(stderr, "Cannot loop music: %s\n", music_name); goto done;
    }
    SDL_LockAudioStream(audio->stream);
    if (audio->music) openmpt_module_destroy(audio->music);
    audio->music = module;
    audio->music_failed = 0;
    SDL_strlcpy(audio->music_name, music_name, sizeof(audio->music_name));
    SDL_UnlockAudioStream(audio->stream);
    if (changed) *changed = 1;
    module = NULL;
    ok = 1;
done:
    if (error_message) openmpt_free_string(error_message);
    if (module) openmpt_module_destroy(module);
    free(data);
    free(descriptor.data);
    tv_pod_free(&pod);
    return ok;
}

int tv_audio_start_music(TvAudio *audio, const char *path, const char *level)
{
    return start_music(audio, path, level, NULL, NULL);
}

int tv_audio_start_boss_music(TvAudio *audio, const char *path, const char *music, int *changed)
{
    return start_music(audio, path, NULL, music, changed);
}

int tv_audio_start_menu_music(TvAudio *audio, const char *path)
{
    return start_music(audio, path, NULL, NULL, NULL);
}

int tv_audio_set_volume(TvAudio *audio, int sound, int music)
{
    if (sound < 0 || sound > 100 || music < 0 || music > 100) {
        fprintf(stderr, "Invalid audio volume: %d/%d\n", sound, music);
        return 0;
    }
    SDL_LockAudioStream(audio->stream);
    audio->sound_volume = sound;
    audio->music_volume = music;
    SDL_UnlockAudioStream(audio->stream);
    return 1;
}

int tv_audio_pause(TvAudio *audio, int paused)
{
    if (!(paused ? SDL_PauseAudioStreamDevice(audio->stream)
                 : SDL_ResumeAudioStreamDevice(audio->stream))) {
        fprintf(stderr, "Cannot change audio playback state: %s\n", SDL_GetError());
        return 0;
    }
    return 1;
}

int tv_audio_render_samples(TvAudio *audio, Sint16 *samples, size_t frames)
{
    if (!audio || !samples || frames > INT_MAX / (2 * sizeof(*samples))) {
        fprintf(stderr, "Invalid offline audio buffer\n");
        return 0;
    }
    SDL_LockAudioStream(audio->stream);
    mix_audio(audio, (Uint8 *)samples, (int)(frames * 2 * sizeof(*samples)));
    SDL_UnlockAudioStream(audio->stream);
    return !audio->music_failed && !audio->stream_failed;
}

void tv_audio_pause_effects(TvAudio *audio, int paused)
{
    SDL_LockAudioStream(audio->stream);
    audio->effects_paused = paused;
    SDL_UnlockAudioStream(audio->stream);
}

void tv_audio_stop_effects(TvAudio *audio)
{
    SDL_LockAudioStream(audio->stream);
    SDL_memset(audio->voices, 0, sizeof(audio->voices));
    SDL_UnlockAudioStream(audio->stream);
}

static int load_sound(const char *path, const TvPod *pod, const char *name, Sound *sound)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    unsigned char *data = NULL;
    SDL_AudioSpec spec;
    Uint8 *wav = NULL;
    Uint32 length = 0;
    const SDL_AudioSpec desired = {.freq = SAMPLE_RATE, .format = SDL_AUDIO_S16, .channels = 2};
    int ok = 0, converted_length;
    if (!entry || !entry->size || entry->size > INT_MAX) {
        fprintf(stderr, "Missing or invalid sound: %s\n", name);
        return 0;
    }
    data = malloc(entry->size);
    if (!data) { fprintf(stderr, "Cannot allocate sound: %s\n", name); goto done; }
    if (!tv_pod_read_entry(path, entry, data, entry->size)) {
        fprintf(stderr, "Cannot read sound: %s\n", name); goto done;
    }
    if (!SDL_LoadWAV_IO(SDL_IOFromConstMem(data, (int)entry->size), 1, &spec, &wav, &length)) {
        fprintf(stderr, "Cannot decode sound %s: %s\n", name, SDL_GetError()); goto done;
    }
    if (length > INT_MAX || !SDL_ConvertAudioSamples(&spec, wav, (int)length,
                                                     &desired, &sound->data, &converted_length)) {
        fprintf(stderr, "Cannot convert sound %s: %s\n", name, SDL_GetError()); goto done;
    }
    sound->length = (Uint32)converted_length;
    ok = 1;
done:
    SDL_free(wav);
    free(data);
    return ok;
}

TvAudio *tv_audio_load(const char *path)
{
    static const char *names[SAMPLE_COUNT] = {
        "SOUND\\WHIZ3.WAV", "SOUND\\MISSILE.WAV", "SOUND\\EXP1.WAV",
        "SOUND\\EXP2.WAV", "SOUND\\EXP3.WAV", "SOUND\\EXP4.WAV", "SOUND\\EXP5.WAV",
        "SOUND\\LASER2.WAV", "SOUND\\LASER4.WAV", "SOUND\\POWER-1.WAV",
        "SOUND\\BLAST7.WAV", "SOUND\\ENGINE4.WAV", "SOUND\\SHUT-DN7.WAV",
        "SOUND\\SCRAPE.WAV", "SOUND\\ELECTRIC.WAV", "SOUND\\BLAST4.WAV", "SOUND\\WARNING.WAV",
        "SOUND\\LASER3.WAV"
    };
    TvAudio *audio = calloc(1, sizeof(*audio));
    TvPod pod = {0};
    SDL_AudioSpec desired = {0};
    int i;
    if (!audio) { fprintf(stderr, "Cannot allocate audio\n"); return NULL; }
    audio->sound_volume = audio->music_volume = 100;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        fprintf(stderr, "Cannot initialize audio: %s\n", SDL_GetError()); goto fail;
    }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open sound archive: %s\n", path); goto fail;
    }
    for (i = 0; i < SAMPLE_COUNT; ++i)
        if (!load_sound(path, &pod, names[i], &audio->sounds[i])) goto fail;
    tv_pod_free(&pod);
    desired.freq = SAMPLE_RATE;
    desired.format = SDL_AUDIO_S16;
    desired.channels = 2;
    audio->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired, stream_audio, audio);
    if (!audio->stream) { fprintf(stderr, "Cannot open audio stream: %s\n", SDL_GetError()); goto fail; }
    if (!SDL_ResumeAudioStreamDevice(audio->stream)) {
        fprintf(stderr, "Cannot start audio stream: %s\n", SDL_GetError()); goto fail;
    }
    return audio;
fail:
    tv_pod_free(&pod);
    tv_audio_free(audio);
    return NULL;
}

static void play(TvAudio *audio, int voice, int sample, int left, int right)
{
    SDL_LockAudioStream(audio->stream);
    audio->voices[voice] = (Voice){&audio->sounds[sample], 0, left, right, 0};
    SDL_UnlockAudioStream(audio->stream);
}

void tv_audio_play_ion_shot(TvAudio *audio) { play(audio, 0, 17, 63, 63); }
void tv_audio_play_rtl_shot(TvAudio *audio) { play(audio, 0, 8, 63, 63); }
void tv_audio_play_missile(TvAudio *audio) { play(audio, 2, 1, 63, 63); }
void tv_audio_play_pickup(TvAudio *audio) { play(audio, 1, 9, 63, 63); }
void tv_audio_play_scrape(TvAudio *audio) { play(audio, 2, 13, 63, 63); }
void tv_audio_play_electric(TvAudio *audio) { play(audio, 2, 14, 63, 63); }
void tv_audio_play_departure(TvAudio *audio) { play(audio, 3, 15, 63, 63); }
void tv_audio_play_warning(TvAudio *audio) { play(audio, 3, 16, 63, 63); }
void tv_audio_afterburner(TvAudio *audio, int active)
{
    SDL_LockAudioStream(audio->stream);
    if (active) {
        audio->voices[3] = (Voice){&audio->sounds[11], 0, 63, 63, 1};
        audio->voices[1] = (Voice){&audio->sounds[10], 0, 63, 63, 0};
    } else {
        audio->voices[3] = (Voice){0};
        audio->voices[1] = (Voice){&audio->sounds[12], 0, 63, 63, 0};
    }
    SDL_UnlockAudioStream(audio->stream);
}

void tv_audio_play_projectile(TvAudio *audio, int type, double x, double z,
                              const TvFlightCamera *camera)
{
    double dx = x - camera->x, dz = z - camera->z, side;
    int pan;
    dx -= floor((dx + 128.0) / 256.0) * 256.0;
    dz -= floor((dz + 128.0) / 256.0) * 256.0;
    side = (dx * cos(camera->yaw) - dz * sin(camera->yaw)) * 64;
    pan = (int)SDL_clamp(side, -63.0, 63.0);
    play(audio, 0, type == 17 ? 1 : 0, 32 - pan / 2, 32 + pan / 2);
}

void tv_audio_play_hit(TvAudio *audio)
{
    play(audio, 1, 2 + (int)(audio->hit_index++ % 5), 32, 32);
}

void tv_audio_play_player_shot(TvAudio *audio)
{
    play(audio, 2, 7, 32, 32);
}

void tv_audio_free(TvAudio *audio)
{
    int i;
    if (!audio) return;
    if (audio->stream) SDL_DestroyAudioStream(audio->stream);
    if (audio->music) openmpt_module_destroy(audio->music);
    for (i = 0; i < SAMPLE_COUNT; ++i) SDL_free(audio->sounds[i].data);
    free(audio);
}
