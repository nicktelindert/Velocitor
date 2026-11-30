#include "audio.h"
#include "tv_data.h"

#include <SDL.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { SAMPLE_RATE = 44100, SAMPLE_COUNT = 7, AUDIO_CHANNELS = 2 };
typedef struct {
    Uint8 *data;
    Uint32 length;
} Sound;
typedef struct {
    const Sound *sound;
    Uint32 position;
    int left, right;
} Voice;
struct TvAudio {
    SDL_AudioDeviceID device;
    Sound sounds[SAMPLE_COUNT];
    Voice voices[AUDIO_CHANNELS];
    unsigned hit_index;
};

static void mix_audio(void *userdata, Uint8 *stream, int length)
{
    TvAudio *audio = userdata;
    Sint16 *out = (Sint16 *)stream;
    int frames = length / (int)(2 * sizeof(*out)), i, ch;
    SDL_memset(stream, 0, (size_t)length);
    for (i = 0; i < frames; ++i) {
        int left = 0, right = 0;
        for (ch = 0; ch < AUDIO_CHANNELS; ++ch) {
            Voice *voice = &audio->voices[ch];
            const Sint16 *samples;
            if (!voice->sound || voice->position + 4 > voice->sound->length) continue;
            samples = (const Sint16 *)(voice->sound->data + voice->position);
            left += samples[0] * voice->left / 64;
            right += samples[1] * voice->right / 64;
            voice->position += 4;
        }
        out[2 * i] = (Sint16)SDL_clamp(left, -32768, 32767);
        out[2 * i + 1] = (Sint16)SDL_clamp(right, -32768, 32767);
    }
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
        "SOUND\\EXP2.WAV", "SOUND\\EXP3.WAV", "SOUND\\EXP4.WAV", "SOUND\\EXP5.WAV"
    };
    TvAudio *audio = calloc(1, sizeof(*audio));
    TvPod pod = {0};
    SDL_AudioSpec desired = {0};
    int i;
    if (!audio) { fprintf(stderr, "Cannot allocate audio\n"); return NULL; }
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
    audio->voices[voice] = (Voice){&audio->sounds[sample], 0, left, right};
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

void tv_audio_free(TvAudio *audio)
{
    int i;
    if (!audio) return;
    if (audio->device) SDL_CloseAudioDevice(audio->device);
    for (i = 0; i < SAMPLE_COUNT; ++i) free(audio->sounds[i].data);
    free(audio);
}
