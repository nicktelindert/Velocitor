#include "audio.h"
#include "tv_data.h"
#include "text_resource.h"

#include <SDL.h>
#include <libopenmpt/libopenmpt.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { SAMPLE_RATE = 44100, SAMPLE_COUNT = 16, AUDIO_CHANNELS = 4 };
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
    SDL_AudioDeviceID device;
    Sound sounds[SAMPLE_COUNT];
    Voice voices[AUDIO_CHANNELS];
    unsigned hit_index;
    openmpt_module *music;
    int music_failed;
    int sound_volume, music_volume, effects_paused;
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
            int left = (size_t)j < decoded ? music[j * 2] * audio->music_volume / 200 : 0;
            int right = (size_t)j < decoded ? music[j * 2 + 1] * audio->music_volume / 200 : 0;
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

static int start_music(TvAudio *audio, const char *path, const char *level)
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
    if (level) {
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
    SDL_LockAudioDevice(audio->device);
    if (audio->music) openmpt_module_destroy(audio->music);
    audio->music = module;
    audio->music_failed = 0;
    SDL_UnlockAudioDevice(audio->device);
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
    return start_music(audio, path, level);
}

int tv_audio_start_menu_music(TvAudio *audio, const char *path)
{
    return start_music(audio, path, NULL);
}

int tv_audio_set_volume(TvAudio *audio, int sound, int music)
{
    if (sound < 0 || sound > 100 || music < 0 || music > 100) {
        fprintf(stderr, "Invalid audio volume: %d/%d\n", sound, music);
        return 0;
    }
    SDL_LockAudioDevice(audio->device);
    audio->sound_volume = sound;
    audio->music_volume = music;
    SDL_UnlockAudioDevice(audio->device);
    return 1;
}

void tv_audio_pause_effects(TvAudio *audio, int paused)
{
    SDL_LockAudioDevice(audio->device);
    audio->effects_paused = paused;
    SDL_UnlockAudioDevice(audio->device);
}

void tv_audio_stop_effects(TvAudio *audio)
{
    SDL_LockAudioDevice(audio->device);
    SDL_memset(audio->voices, 0, sizeof(audio->voices));
    SDL_UnlockAudioDevice(audio->device);
}

static int load_sound(const char *path, const TvPod *pod, const char *name, Sound *sound)
{
    const TvPodEntry *entry = tv_pod_find(pod, name);
    unsigned char *data = NULL;
    SDL_AudioSpec spec;
    Uint8 *wav = NULL;
    Uint32 length = 0;
    SDL_AudioCVT cvt;
    int ok = 0, result;
    if (!entry || !entry->size || entry->size > INT_MAX) {
        fprintf(stderr, "Missing or invalid sound: %s\n", name);
        return 0;
    }
    data = malloc(entry->size);
    if (!data) { fprintf(stderr, "Cannot allocate sound: %s\n", name); goto done; }
    if (!tv_pod_read_entry(path, entry, data, entry->size)) {
        fprintf(stderr, "Cannot read sound: %s\n", name); goto done;
    }
    if (!SDL_LoadWAV_RW(SDL_RWFromConstMem(data, (int)entry->size), 1, &spec, &wav, &length)) {
        fprintf(stderr, "Cannot decode sound %s: %s\n", name, SDL_GetError()); goto done;
    }
    result = SDL_BuildAudioCVT(&cvt, spec.format, spec.channels, spec.freq,
                               AUDIO_S16SYS, 2, SAMPLE_RATE);
    if (result < 0 || length > INT_MAX || (size_t)length > (size_t)INT_MAX / (size_t)cvt.len_mult) {
        fprintf(stderr, "Cannot convert sound %s: %s\n", name, SDL_GetError()); goto done;
    }
    cvt.len = (int)length;
    cvt.buf = malloc((size_t)length * (size_t)cvt.len_mult);
    if (!cvt.buf) { fprintf(stderr, "Cannot allocate converted sound: %s\n", name); goto done; }
    SDL_memcpy(cvt.buf, wav, length);
    if (SDL_ConvertAudio(&cvt) < 0) {
        fprintf(stderr, "Cannot convert sound %s: %s\n", name, SDL_GetError());
        free(cvt.buf);
        goto done;
    }
    sound->data = cvt.buf;
    sound->length = (Uint32)cvt.len_cvt;
    ok = 1;
done:
    SDL_FreeWAV(wav);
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
        "SOUND\\SCRAPE.WAV", "SOUND\\ELECTRIC.WAV", "SOUND\\BLAST4.WAV"
    };
    TvAudio *audio = calloc(1, sizeof(*audio));
    TvPod pod = {0};
    SDL_AudioSpec desired = {0};
    int i;
    if (!audio) { fprintf(stderr, "Cannot allocate audio\n"); return NULL; }
    audio->sound_volume = audio->music_volume = 100;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "Cannot initialize audio: %s\n", SDL_GetError()); goto fail;
    }
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot open sound archive: %s\n", path); goto fail;
    }
    for (i = 0; i < SAMPLE_COUNT; ++i)
        if (!load_sound(path, &pod, names[i], &audio->sounds[i])) goto fail;
    tv_pod_free(&pod);
    desired.freq = SAMPLE_RATE;
    desired.format = AUDIO_S16SYS;
    desired.channels = 2;
    desired.samples = 1024;
    desired.callback = mix_audio;
    desired.userdata = audio;
    audio->device = SDL_OpenAudioDevice(NULL, 0, &desired, NULL, 0);
    if (!audio->device) { fprintf(stderr, "Cannot open audio device: %s\n", SDL_GetError()); goto fail; }
    SDL_PauseAudioDevice(audio->device, 0);
    return audio;
fail:
    tv_pod_free(&pod);
    tv_audio_free(audio);
    return NULL;
}

static void play(TvAudio *audio, int voice, int sample, int left, int right)
{
    SDL_LockAudioDevice(audio->device);
    audio->voices[voice] = (Voice){&audio->sounds[sample], 0, left, right, 0};
    SDL_UnlockAudioDevice(audio->device);
}

void tv_audio_play_ion_shot(TvAudio *audio) { play(audio, 0, 8, 63, 63); }
void tv_audio_play_pickup(TvAudio *audio) { play(audio, 1, 9, 63, 63); }
void tv_audio_play_scrape(TvAudio *audio) { play(audio, 2, 13, 63, 63); }
void tv_audio_play_electric(TvAudio *audio) { play(audio, 2, 14, 63, 63); }
void tv_audio_play_departure(TvAudio *audio) { play(audio, 3, 15, 63, 63); }
void tv_audio_afterburner(TvAudio *audio, int active)
{
    SDL_LockAudioDevice(audio->device);
    if (active) {
        audio->voices[3] = (Voice){&audio->sounds[11], 0, 63, 63, 1};
        audio->voices[1] = (Voice){&audio->sounds[10], 0, 63, 63, 0};
    } else {
        audio->voices[3] = (Voice){0};
        audio->voices[1] = (Voice){&audio->sounds[12], 0, 63, 63, 0};
    }
    SDL_UnlockAudioDevice(audio->device);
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
    if (audio->device) SDL_CloseAudioDevice(audio->device);
    if (audio->music) openmpt_module_destroy(audio->music);
    for (i = 0; i < SAMPLE_COUNT; ++i) free(audio->sounds[i].data);
    free(audio);
}
