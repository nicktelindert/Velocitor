#include "movie.h"
#include "text_resource.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct TvMovie {
    unsigned char *data, *audio;
    size_t size, audio_size, count, decoded;
    size_t *frames;
    unsigned char palette[768], pixels[320 * 200];
};

static uint32_t word(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

void tv_movie_free(TvMovie *movie)
{
    if (!movie) return;
    free(movie->data);
    free(movie->audio);
    free(movie->frames);
    free(movie);
}

TvMovie *tv_movie_load(const char *path, const unsigned char palette[768])
{
    TvMovie *movie = calloc(1, sizeof(*movie));
    FILE *file = tv_open_file(path, "rb");
    long size;
    if (!movie || !file || fseek(file, 0, SEEK_END)
        || (size = ftell(file)) < 8 || size > 256 * 1024 * 1024
        || fseek(file, 0, SEEK_SET)) goto fail;
    movie->size = (size_t)size;
    movie->data = malloc(movie->size);
    if (!movie->data || fread(movie->data, 1, movie->size, file) != movie->size) goto fail;
    fclose(file);
    file = NULL;
    uint32_t count = word(movie->data);
    if (!count || count > 65536 || count > (movie->size - 4) / 4) goto fail;
    size_t start = 4 + (size_t)count * 4, previous = start;
    for (size_t i = 0; i < count; ++i) {
        size_t offset = word(movie->data + 4 + i * 4);
        if ((i && offset <= previous) || offset < start || offset > movie->size - 5) goto fail;
        previous = offset;
    }
    if (word(movie->data + 4) != start) goto fail;
    movie->frames = malloc((size_t)count * sizeof(*movie->frames));
    movie->audio = malloc(movie->size);
    if (!movie->frames || !movie->audio) goto fail;
    size_t index = 0;
    for (size_t pos = start; pos < movie->size;) {
        if (index < count) {
            size_t offset = word(movie->data + 4 + index * 4);
            if (offset < pos) goto fail;
            if (offset == pos) ++index;
        }
        if (movie->size - pos < 5) goto fail;
        size_t length = word(movie->data + pos);
        if (!length || length > movie->size - pos - 4) goto fail;
        if (movie->data[pos + 4] == 3) {
            memcpy(movie->audio + movie->audio_size, movie->data + pos + 5, length - 1);
            movie->audio_size += length - 1;
        } else {
            if (movie->count == count) goto fail;
            movie->frames[movie->count++] = pos;
        }
        pos += length + 4;
    }
    if (!movie->count || index != count) goto fail;
    /* Some movies retain the source WAV header in the first PCM packet. */
    if (movie->audio_size >= 12 && !memcmp(movie->audio, "RIFF", 4)
        && !memcmp(movie->audio + 8, "WAVE", 4)) {
        size_t pos = 12;
        int format = 0, found = 0;
        while (pos + 8 <= movie->audio_size) {
            size_t length = word(movie->audio + pos + 4);
            if (length > movie->audio_size - pos - 8) goto fail;
            if (!memcmp(movie->audio + pos, "fmt ", 4)) {
                const unsigned char *p = movie->audio + pos + 8;
                if (length < 16 || p[0] != 1 || p[1] || p[2] != 1 || p[3]
                    || word(p + 4) != 11025 || p[14] != 8 || p[15]) goto fail;
                format = 1;
            } else if (!memcmp(movie->audio + pos, "data", 4)) {
                if (!format) goto fail;
                memmove(movie->audio, movie->audio + pos + 8, length);
                movie->audio_size = length;
                found = 1;
                break;
            }
            pos += 8 + length + (length & 1);
        }
        if (!found) goto fail;
    }
    memcpy(movie->palette, palette, 768);
    return movie;
fail:
    if (file) fclose(file);
    fprintf(stderr, "Cannot load TVI movie (missing, invalid or unsupported data): %s\n", path);
    tv_movie_free(movie);
    return NULL;
}

size_t tv_movie_frames(const TvMovie *movie) { return movie->count; }

const unsigned char *tv_movie_audio(const TvMovie *movie, size_t *size)
{
    *size = movie->audio_size;
    return movie->audio;
}

static int decode(TvMovie *movie, size_t frame)
{
    size_t start = movie->frames[frame], pos = start + 4;
    size_t end = pos + word(movie->data + start);
    const unsigned char *data = movie->data;
    for (int y = 40; y < 160; y += 8) for (int x = 0; x < 320; x += 8) {
        unsigned char block[64];
        if (pos == end) goto invalid;
        unsigned type = data[pos++];
        if (!type) continue;
        if (type == 1) {
            if (end - pos < 64) goto invalid;
            memcpy(block, data + pos, 64);
            pos += 64;
        } else if (type == 2) {
            for (size_t pixel = 0; pixel < 64;) {
                if (pos == end) goto invalid;
                unsigned value = data[pos++], run = 1;
                if (value == 255) {
                    if (end - pos < 2) goto invalid;
                    run = data[pos++]; value = data[pos++];
                    if (!run || run > 64 - pixel) goto invalid;
                }
                memset(block + pixel, (int)value, run);
                pixel += run;
            }
        } else if (type == 4) {
            if (end - pos < 32) goto invalid;
            const unsigned char *colors = data + pos;
            pos += 8;
            for (int row = 0; row < 8; ++row) {
                unsigned a = data[pos++], b = data[pos++], c = data[pos++];
                for (int bit = 7; bit >= 0; --bit)
                    block[row * 8 + 7 - bit] = colors[((a >> bit) & 1)
                        | (((b >> bit) & 1) << 1) | (((c >> bit) & 1) << 2)];
            }
        } else goto invalid;
        for (int row = 0; row < 8; ++row)
            memcpy(movie->pixels + (y + row) * 320 + x, block + row * 8, 8);
    }
    if (pos != end) goto invalid;
    return 1;
invalid:
    fprintf(stderr, "Invalid or unsupported TVI video block in frame %zu\n", frame);
    return 0;
}

int tv_movie_frame(TvMovie *movie, size_t frame, unsigned char rgba[320 * 200 * 4])
{
    if (frame >= movie->count) {
        fprintf(stderr, "TVI frame index out of range: %zu\n", frame);
        return 0;
    }
    if (frame < movie->decoded) {
        movie->decoded = 0;
        memset(movie->pixels, 0, sizeof(movie->pixels));
    }
    while (movie->decoded <= frame) {
        if (!decode(movie, movie->decoded)) return 0;
        ++movie->decoded;
    }
    for (size_t i = 0; i < sizeof(movie->pixels); ++i) {
        memcpy(rgba + i * 4, movie->palette + movie->pixels[i] * 3, 3);
        rgba[i * 4 + 3] = 255;
    }
    return 1;
}

int tv_movie_draw(SDL_Renderer *renderer, SDL_Texture *texture)
{
    int width, height;
    if (!SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) return 0;
    float scale = (float)fmin(width / 4.0, height / 3.0);
    SDL_FRect destination = {(width - scale * 4) / 2, (height - scale * 3) / 2, scale * 4, scale * 3};
    return SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer)
        && SDL_RenderTexture(renderer, texture, NULL, &destination);
}

static TvMovieUpscaleFn movie_upscaler;

void tv_movie_set_upscaler(TvMovieUpscaleFn fn)
{
    movie_upscaler = fn;
}

enum { TV_MOVIE_ACTIVE_Y = 40, TV_MOVIE_ACTIVE_H = 120 };

typedef struct {
    TvMovieUpscaleFn fn;
    SDL_Mutex *mutex;
    SDL_Condition *cond_req;
    SDL_Condition *cond_done;
    int stop;
    int req_pending;
    size_t req_frame;
    unsigned char req_rgba[320 * TV_MOVIE_ACTIVE_H * 4];
    int busy;
    size_t busy_frame;
    int done_valid;
    size_t done_frame;
    unsigned char *done_rgba;
    int up_w, up_h;
} MovieUpscaleWorker;

static int SDLCALL movie_upscale_thread(void *userdata)
{
    MovieUpscaleWorker *w = userdata;
    unsigned char *work_in = malloc(320 * TV_MOVIE_ACTIVE_H * 4);
    if (!work_in) return 0;
    for (;;) {
        SDL_LockMutex(w->mutex);
        while (!w->stop && !w->req_pending)
            SDL_WaitCondition(w->cond_req, w->mutex);
        if (w->stop) {
            SDL_UnlockMutex(w->mutex);
            break;
        }
        size_t frame = w->req_frame;
        memcpy(work_in, w->req_rgba, 320 * TV_MOVIE_ACTIVE_H * 4);
        w->req_pending = 0;
        w->busy = 1;
        w->busy_frame = frame;
        SDL_UnlockMutex(w->mutex);

        SDL_Surface *src = SDL_CreateSurfaceFrom(320, TV_MOVIE_ACTIVE_H,
                                                 SDL_PIXELFORMAT_RGBA32, work_in, 320 * 4);
        SDL_Surface *dst = src ? w->fn(src) : NULL;
        SDL_DestroySurface(src);

        SDL_LockMutex(w->mutex);
        if (dst && dst->w == w->up_w && dst->h == w->up_h && w->done_rgba) {
            const unsigned char *sp = (const unsigned char *)dst->pixels;
            for (int y = 0; y < w->up_h; ++y)
                memcpy(w->done_rgba + (size_t)y * (size_t)w->up_w * 4,
                       sp + (size_t)y * (size_t)dst->pitch,
                       (size_t)w->up_w * 4);
            w->done_frame = frame;
            w->done_valid = 1;
        }
        w->busy = 0;
        SDL_SignalCondition(w->cond_done);
        SDL_UnlockMutex(w->mutex);
        SDL_DestroySurface(dst);
    }
    free(work_in);
    return 0;
}

static void movie_submit_upscale(MovieUpscaleWorker *w, size_t frame,
                                 const unsigned char rgba[320 * 200 * 4])
{
    SDL_LockMutex(w->mutex);
    w->req_frame = frame;
    memcpy(w->req_rgba, rgba + TV_MOVIE_ACTIVE_Y * 320 * 4, 320 * TV_MOVIE_ACTIVE_H * 4);
    w->req_pending = 1;
    SDL_SignalCondition(w->cond_req);
    SDL_UnlockMutex(w->mutex);
}

int tv_movie_play(TvMovie *movie, SDL_Renderer *renderer, int sound, int volume)
{
    SDL_Texture *orig_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                              SDL_TEXTUREACCESS_STREAMING, 320, 200);
    SDL_Texture *up_tex = NULL;
    SDL_AudioStream *audio = NULL;
    unsigned char *rgba = malloc(320 * 200 * 4);
    unsigned char *next_rgba = NULL;
    unsigned char *up_pixels = NULL;
    MovieUpscaleWorker *worker = NULL;
    SDL_Thread *thread = NULL;
    int scale = 1, up_w = 0, up_h = 0;
    int ok = 0;
    if (!orig_tex || !rgba || !SDL_SetTextureScaleMode(orig_tex, SDL_SCALEMODE_LINEAR)) goto done;

    /* Probe real-time AI upscaling on frame 0 (active 320x120 strip) before
       starting audio/clock so playback begins immediately and stays in sync. */
    TvMovieUpscaleFn fn = movie_upscaler;
    int have_frame0 = 0;
    if (fn && movie->count > 0 && tv_movie_frame(movie, 0, rgba)) {
        SDL_Surface *src0 = SDL_CreateSurfaceFrom(320, TV_MOVIE_ACTIVE_H,
                                                  SDL_PIXELFORMAT_RGBA32,
                                                  rgba + TV_MOVIE_ACTIVE_Y * 320 * 4, 320 * 4);
        SDL_Surface *dst0 = src0 ? fn(src0) : NULL;
        SDL_DestroySurface(src0);
        if (dst0 && dst0->w > 320 && dst0->w % 320 == 0
            && dst0->h == TV_MOVIE_ACTIVE_H * (dst0->w / 320)) {
            scale = dst0->w / 320;
            up_w = dst0->w;
            up_h = dst0->h;
            up_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                       SDL_TEXTUREACCESS_STREAMING, up_w, 200 * scale);
            up_pixels = malloc((size_t)up_w * (size_t)up_h * 4);
            next_rgba = malloc(320 * 200 * 4);
            worker = calloc(1, sizeof(*worker));
            if (up_tex && up_pixels && next_rgba && worker
                && SDL_SetTextureScaleMode(up_tex, SDL_SCALEMODE_LINEAR)) {
                /* Clear full upscaled texture (black letterbox bars) once. */
                unsigned char *zeros = calloc((size_t)up_w * (size_t)(200 * scale) * 4, 1);
                if (zeros) {
                    SDL_UpdateTexture(up_tex, NULL, zeros, up_w * 4);
                    free(zeros);
                }
                for (int y = 0; y < up_h; ++y)
                    memcpy(up_pixels + (size_t)y * (size_t)up_w * 4,
                           (const unsigned char *)dst0->pixels + (size_t)y * (size_t)dst0->pitch,
                           (size_t)up_w * 4);
                SDL_Rect dst_rect = {0, TV_MOVIE_ACTIVE_Y * scale, up_w, up_h};
                SDL_UpdateTexture(up_tex, &dst_rect, up_pixels, up_w * 4);
                worker->fn = fn;
                worker->up_w = up_w;
                worker->up_h = up_h;
                worker->done_rgba = malloc((size_t)up_w * (size_t)up_h * 4);
                worker->mutex = SDL_CreateMutex();
                worker->cond_req = SDL_CreateCondition();
                worker->cond_done = SDL_CreateCondition();
                if (worker->done_rgba && worker->mutex && worker->cond_req && worker->cond_done)
                    thread = SDL_CreateThread(movie_upscale_thread, "tv_movie_ai", worker);
                if (thread) {
                    have_frame0 = 1;
                    if (movie->count > 1 && tv_movie_frame(movie, 1, next_rgba))
                        movie_submit_upscale(worker, 1, next_rgba);
                }
            }
        }
        SDL_DestroySurface(dst0);
    }

    if (sound && movie->audio_size) {
        const SDL_AudioSpec spec = {.format = SDL_AUDIO_U8, .channels = 1, .freq = 11025};
        audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (!audio || !SDL_SetAudioStreamGain(audio, volume / 100.0f)
            || !SDL_PutAudioStreamData(audio, movie->audio, (int)movie->audio_size)
            || !SDL_FlushAudioStream(audio) || !SDL_ResumeAudioStreamDevice(audio)) goto done;
    }
    Uint64 start = SDL_GetTicks();
    size_t shown = have_frame0 ? 0 : SIZE_MAX;
    SDL_Texture *active_tex = have_frame0 ? up_tex : orig_tex;
    size_t queued_frame = have_frame0 ? 1 : SIZE_MAX;
    for (;;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) { ok = 2; goto done; }
            if ((event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
                && (event.key.key == SDLK_ESCAPE || event.key.key == SDLK_SPACE
                    || event.key.key == SDLK_RETURN || event.key.key == SDLK_F1))
                || (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN
                    && (event.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH
                        || event.gbutton.button == SDL_GAMEPAD_BUTTON_EAST
                        || event.gbutton.button == SDL_GAMEPAD_BUTTON_START
                        || event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK))
                || (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)) {
                ok = 1;
                goto done;
            }
        }
        size_t frame = (size_t)((SDL_GetTicks() - start) * 15 / 1000);
        if (frame >= movie->count) { ok = 1; break; }
        if (frame != shown) {
            int used_up = 0;
            if (thread) {
                SDL_LockMutex(worker->mutex);
                if (!worker->done_valid || worker->done_frame != frame) {
                    if (worker->busy && worker->busy_frame == frame)
                        SDL_WaitConditionTimeout(worker->cond_done, worker->mutex, 20);
                }
                if (worker->done_valid && worker->done_frame == frame) {
                    memcpy(up_pixels, worker->done_rgba, (size_t)up_w * (size_t)up_h * 4);
                    used_up = 1;
                }
                SDL_UnlockMutex(worker->mutex);
                if (used_up) {
                    SDL_Rect dst_rect = {0, TV_MOVIE_ACTIVE_Y * scale, up_w, up_h};
                    if (!SDL_UpdateTexture(up_tex, &dst_rect, up_pixels, up_w * 4)) goto done;
                    active_tex = up_tex;
                }
            }
            if (!used_up) {
                if (frame == queued_frame && next_rgba) {
                    if (!SDL_UpdateTexture(orig_tex, NULL, next_rgba, 320 * 4)) goto done;
                } else {
                    if (!tv_movie_frame(movie, frame, rgba)
                        || !SDL_UpdateTexture(orig_tex, NULL, rgba, 320 * 4)) goto done;
                }
                active_tex = orig_tex;
            }
            if (thread && frame + 1 < movie->count && queued_frame != frame + 1) {
                if (tv_movie_frame(movie, frame + 1, next_rgba)) {
                    movie_submit_upscale(worker, frame + 1, next_rgba);
                    queued_frame = frame + 1;
                }
            }
            shown = frame;
        }
        if (!tv_movie_draw(renderer, active_tex) || !SDL_RenderPresent(renderer)) goto done;
        SDL_Delay(1);
    }
done:
    if (thread) {
        SDL_LockMutex(worker->mutex);
        worker->stop = 1;
        SDL_SignalCondition(worker->cond_req);
        SDL_UnlockMutex(worker->mutex);
        SDL_WaitThread(thread, NULL);
    }
    if (worker) {
        if (worker->cond_done) SDL_DestroyCondition(worker->cond_done);
        if (worker->cond_req) SDL_DestroyCondition(worker->cond_req);
        if (worker->mutex) SDL_DestroyMutex(worker->mutex);
        free(worker->done_rgba);
        free(worker);
    }
    if (!ok) fprintf(stderr, "Cannot play TVI movie: %s\n", SDL_GetError());
    SDL_DestroyAudioStream(audio);
    SDL_DestroyTexture(up_tex);
    SDL_DestroyTexture(orig_tex);
    free(up_pixels);
    free(next_rgba);
    free(rgba);
    return ok;
}
