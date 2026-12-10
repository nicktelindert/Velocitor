#define _POSIX_C_SOURCE 200809L
/* Darwin hides the mkdtemp prototype once _POSIX_C_SOURCE is defined. */
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "test_recording.h"

#ifndef _WIN32

/* The recorder drives ffmpeg through a pipe with POSIX process control; the
   Windows build below compiles a stub instead so velocitor_check links. */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

enum { RECORD_FPS = 60, AUDIO_FRAMES = 44100 / RECORD_FPS, VIDEO_QUEUE_SIZE = 4 };

struct TvTestRecording {
    SDL_Renderer *renderer;
    TvAudio *audio;
    SDL_AudioStream *playback;
    Uint64 next_frame;
    int width, height, pipe_fd, frames;
    pid_t encoder;
    FILE *audio_file;
    unsigned char *pixels;
    char *output;
    char directory[4096], video_path[4128], audio_path[4128];
    struct sigaction old_sigpipe;
    int signal_saved;
    SDL_Thread *writer;
    SDL_Mutex *mutex;
    SDL_Condition *condition;
    SDL_Surface *queue[VIDEO_QUEUE_SIZE];
    int queue_head, queue_count, writer_done, writer_failed;
};

static int SDLCALL write_video_frames(void *userdata)
{
    TvTestRecording *r = userdata;
    size_t size = (size_t)r->width * r->height * 4;
    for (;;) {
        SDL_LockMutex(r->mutex);
        while (!r->queue_count && !r->writer_done) SDL_WaitCondition(r->condition, r->mutex);
        if (!r->queue_count) { SDL_UnlockMutex(r->mutex); return 0; }
        SDL_Surface *surface = r->queue[r->queue_head];
        r->queue[r->queue_head] = NULL;
        r->queue_head = (r->queue_head + 1) % VIDEO_QUEUE_SIZE;
        --r->queue_count;
        SDL_BroadcastCondition(r->condition);
        SDL_UnlockMutex(r->mutex);

        const unsigned char *pixels = surface->pixels;
        int ok = 1;
        if (surface->format != SDL_PIXELFORMAT_BGRA32 || surface->pitch != r->width * 4) {
            ok = SDL_ConvertPixels(surface->w, surface->h, surface->format,
                                   surface->pixels, surface->pitch,
                                   SDL_PIXELFORMAT_BGRA32, r->pixels, r->width * 4);
            pixels = r->pixels;
        }
        if (!ok) {
            fprintf(stderr, "Cannot convert video frame: %s\n", SDL_GetError());
        } else {
            size_t offset = 0;
            while (offset < size) {
                ssize_t written = write(r->pipe_fd, pixels + offset, size - offset);
                if (written < 0 && errno == EINTR) continue;
                if (written <= 0) {
                    fprintf(stderr, "Cannot write video frame: %s\n", strerror(errno));
                    ok = 0;
                    break;
                }
                offset += (size_t)written;
            }
        }
        SDL_DestroySurface(surface);
        if (!ok) {
            SDL_LockMutex(r->mutex);
            r->writer_failed = 1;
            SDL_BroadcastCondition(r->condition);
            SDL_UnlockMutex(r->mutex);
            return 1;
        }
    }
}

static int child_status(pid_t pid, const char *label)
{
    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno == EINTR) continue;
        fprintf(stderr, "Cannot wait for %s: %s\n", label, strerror(errno));
        return 0;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        fprintf(stderr, "Cannot start ffmpeg; ensure it is installed and available on PATH\n");
        return 0;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status)) {
        fprintf(stderr, "%s failed (status %d)\n", label, status);
        return 0;
    }
    return 1;
}

static int check_encoder(int video)
{
    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "Cannot check recording encoders: %s\n", strerror(errno));
        return 0;
    }
    if (!pid) {
        int input = open("/dev/null", O_RDONLY);
        if (input < 0 || (input != STDIN_FILENO && dup2(input, STDIN_FILENO) < 0)) _exit(127);
        if (input != STDIN_FILENO) close(input);
        if (video)
            execlp("ffmpeg", "ffmpeg", "-nostdin", "-loglevel", "error",
                   "-f", "rawvideo", "-pixel_format", "bgra", "-video_size", "2x2",
                   "-framerate", "60", "-i", "pipe:0", "-an", "-c:v", "libvpx-vp9",
                   "-pix_fmt", "yuv420p", "-f", "null", "-", (char *)NULL);
        else
            execlp("ffmpeg", "ffmpeg", "-nostdin", "-loglevel", "error",
                   "-f", "s16le", "-ar", "44100", "-ac", "2", "-i", "pipe:0",
                   "-c:a", "libopus", "-f", "null", "-", (char *)NULL);
        _exit(127);
    }
    if (!child_status(pid, video ? "VP9 encoder check" : "Opus encoder check")) {
        fprintf(stderr, "Recording requires ffmpeg with libvpx-vp9 and libopus encoders\n");
        return 0;
    }
    return 1;
}

static void discard(TvTestRecording *recording, int remove_files)
{
    if (recording->signal_saved) sigaction(SIGPIPE, &recording->old_sigpipe, NULL);
    if (remove_files) {
        if (recording->audio_path[0]) unlink(recording->audio_path);
        if (recording->video_path[0]) unlink(recording->video_path);
        if (recording->directory[0]) rmdir(recording->directory);
    }
    free(recording->pixels);
    free(recording->output);
    SDL_DestroyAudioStream(recording->playback);
    for (int i = 0; i < VIDEO_QUEUE_SIZE; ++i) SDL_DestroySurface(recording->queue[i]);
    SDL_DestroyCondition(recording->condition);
    SDL_DestroyMutex(recording->mutex);
    free(recording);
}

TvTestRecording *tv_test_recording_open(const char *output, SDL_Renderer *renderer, TvAudio *audio,
                                        int interactive)
{
    TvTestRecording *r = calloc(1, sizeof(*r));
    int fds[2] = {-1, -1};
    char dimensions[40];
    const char *temporary = getenv("TMPDIR");
    struct stat existing;
    struct sigaction ignore = {.sa_handler = SIG_IGN};
    if (!r) { fprintf(stderr, "Cannot allocate video recorder\n"); return NULL; }
    r->pipe_fd = -1;
    r->renderer = renderer;
    r->audio = audio;
    size_t output_length = strlen(output);
    if (output_length < 5 || SDL_strcasecmp(output + output_length - 5, ".webm")) {
        fprintf(stderr, "Video output must have a .webm extension: %s\n", output); goto fail;
    }
    if (lstat(output, &existing) == 0) {
        fprintf(stderr, "Video output already exists: %s\n", output); goto fail;
    }
    if (errno != ENOENT) {
        fprintf(stderr, "Cannot check video output %s: %s\n", output, strerror(errno)); goto fail;
    }
    if (!check_encoder(1) || !check_encoder(0)) goto fail;
    r->output = strdup(output);
    if (!r->output || !audio || !SDL_GetCurrentRenderOutputSize(renderer, &r->width, &r->height)
        || r->width <= 0 || r->height <= 0 || (r->width & 1) || (r->height & 1)
        || r->width > INT_MAX / 4
        || (size_t)r->width > SIZE_MAX / 4 / (size_t)r->height) {
        fprintf(stderr, "Cannot initialize video dimensions, audio or output path\n"); goto fail;
    }
    r->pixels = malloc((size_t)r->width * r->height * 4);
    if (!r->pixels) { fprintf(stderr, "Cannot allocate video frame\n"); goto fail; }
    r->mutex = SDL_CreateMutex();
    r->condition = SDL_CreateCondition();
    if (!r->mutex || !r->condition) {
        fprintf(stderr, "Cannot initialize video frame queue: %s\n", SDL_GetError()); goto fail;
    }
    if (!temporary || !*temporary) temporary = "/tmp";
    if (snprintf(r->directory, sizeof(r->directory), "%s/velocitor-record-XXXXXX", temporary)
        >= (int)sizeof(r->directory)) {
        fprintf(stderr, "Video temporary path is too long\n");
        r->directory[0] = 0; goto fail;
    }
    if (!mkdtemp(r->directory)) {
        fprintf(stderr, "Cannot create video temporary directory: %s\n", strerror(errno));
        r->directory[0] = 0; goto fail;
    }
    snprintf(r->video_path, sizeof(r->video_path), "%s/video.webm", r->directory);
    snprintf(r->audio_path, sizeof(r->audio_path), "%s/audio.pcm", r->directory);
    r->audio_file = fopen(r->audio_path, "wb");
    if (!r->audio_file || pipe(fds) < 0) {
        fprintf(stderr, "Cannot create video streams: %s\n", strerror(errno)); goto fail;
    }
    if (sigaction(SIGPIPE, &ignore, &r->old_sigpipe) < 0) {
        fprintf(stderr, "Cannot configure video pipe: %s\n", strerror(errno)); goto fail;
    }
    r->signal_saved = 1;
    snprintf(dimensions, sizeof(dimensions), "%dx%d", r->width, r->height);
    r->encoder = fork();
    if (r->encoder < 0) { fprintf(stderr, "Cannot start ffmpeg: %s\n", strerror(errno)); goto fail; }
    if (!r->encoder) {
        close(fds[1]);
        if (fds[0] != STDIN_FILENO) {
            if (dup2(fds[0], STDIN_FILENO) < 0) _exit(127);
            close(fds[0]);
        }
        execlp("ffmpeg", "ffmpeg", "-nostdin", "-loglevel", "error", "-n",
               "-f", "rawvideo", "-pixel_format", "bgra", "-video_size", dimensions,
               "-framerate", "60", "-i", "pipe:0", "-an", "-c:v", "libvpx-vp9",
               "-deadline", "realtime", "-cpu-used", "6", "-row-mt", "1",
               "-crf", "30", "-b:v", "0", "-pix_fmt", "yuv420p", r->video_path, (char *)NULL);
        _exit(127);
    }
    close(fds[0]); fds[0] = -1;
    r->pipe_fd = fds[1]; fds[1] = -1;
    if (!tv_audio_pause(audio, 1)) goto fail;
    if (interactive) {
        const SDL_AudioSpec spec = {.freq = 44100, .format = SDL_AUDIO_S16, .channels = 2};
        r->playback = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (!r->playback || !SDL_ResumeAudioStreamDevice(r->playback)) {
            fprintf(stderr, "Cannot start recording audio playback: %s\n", SDL_GetError()); goto fail;
        }
    }
    r->writer = SDL_CreateThread(write_video_frames, "recording writer", r);
    if (!r->writer) { fprintf(stderr, "Cannot start video writer: %s\n", SDL_GetError()); goto fail; }
    printf("Recording temporary video and audio in %s\n", r->directory);
    fflush(stdout);
    return r;
fail:
    if (fds[0] >= 0) close(fds[0]);
    if (fds[1] >= 0) close(fds[1]);
    if (r->pipe_fd >= 0) close(r->pipe_fd);
    if (r->encoder > 0) child_status(r->encoder, "Video encoder");
    if (r->audio_file) fclose(r->audio_file);
    discard(r, 1);
    return NULL;
}

static int record_frame(TvTestRecording *r, const Sint16 *samples)
{
    int width, height;
    SDL_Surface *surface;
    if (!SDL_GetCurrentRenderOutputSize(r->renderer, &width, &height)
        || width != r->width || height != r->height) {
        fprintf(stderr, "Cannot read video frame or output size changed: %s\n", SDL_GetError());
        return 0;
    }
    surface = SDL_RenderReadPixels(r->renderer, NULL);
    if (!surface) {
        fprintf(stderr, "Cannot read video frame: %s\n", SDL_GetError()); return 0;
    }
    if (surface->w != r->width || surface->h != r->height) {
        fprintf(stderr, "Video frame dimensions changed\n"); SDL_DestroySurface(surface); return 0;
    }
    if (fwrite(samples, sizeof(*samples), AUDIO_FRAMES * 2, r->audio_file) != AUDIO_FRAMES * 2) {
        fprintf(stderr, "Cannot write recorded audio\n"); SDL_DestroySurface(surface); return 0;
    }
    if (r->playback && !SDL_PutAudioStreamData(r->playback, samples, AUDIO_FRAMES * 2 * sizeof(*samples))) {
        fprintf(stderr, "Cannot play recorded audio: %s\n", SDL_GetError());
        SDL_DestroySurface(surface); return 0;
    }
    SDL_LockMutex(r->mutex);
    while (r->queue_count == VIDEO_QUEUE_SIZE && !r->writer_failed)
        SDL_WaitCondition(r->condition, r->mutex);
    if (r->writer_failed) {
        SDL_UnlockMutex(r->mutex);
        SDL_DestroySurface(surface);
        fprintf(stderr, "Video writer failed\n");
        return 0;
    }
    r->queue[(r->queue_head + r->queue_count) % VIDEO_QUEUE_SIZE] = surface;
    ++r->queue_count;
    SDL_SignalCondition(r->condition);
    SDL_UnlockMutex(r->mutex);
    ++r->frames;
    return 1;
}

int tv_test_recording_frame(TvTestRecording *r)
{
    Sint16 samples[AUDIO_FRAMES * 2];
    return tv_audio_render_samples(r->audio, samples, AUDIO_FRAMES) && record_frame(r, samples);
}

void tv_test_recording_wait(TvTestRecording *r)
{
    if (r->playback) {
        const Uint64 interval = SDL_NS_PER_SECOND / RECORD_FPS;
        Uint64 now = SDL_GetTicksNS();
        if (!r->next_frame || now > r->next_frame + interval) r->next_frame = now;
        r->next_frame += interval;
        if (r->next_frame > now) SDL_DelayPrecise(r->next_frame - now);
    }
}

int tv_test_recording_movie(TvTestRecording *r, TvMovie *movie, int volume,
                            long *frames, long frame_limit)
{
    SDL_Texture *texture = SDL_CreateTexture(r->renderer, SDL_PIXELFORMAT_RGBA32,
                                             SDL_TEXTUREACCESS_STREAMING, 320, 200);
    unsigned char *rgba = malloc(320 * 200 * 4);
    const unsigned char *audio;
    size_t audio_size, count = tv_movie_frames(movie);
    int result = 0;
    audio = tv_movie_audio(movie, &audio_size);
    if (!texture || !rgba || volume < 0 || volume > 100
        || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR)) goto done;
    for (size_t frame = 0; frame < count * 4; ++frame) {
        SDL_Event event;
        Sint16 samples[AUDIO_FRAMES * 2];
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) { result = 3; goto done; }
            if ((event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat
                && (event.key.key == SDLK_ESCAPE || event.key.key == SDLK_SPACE
                    || event.key.key == SDLK_RETURN || event.key.key == SDLK_F1))
                || (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)) {
                result = 1; goto done;
            }
        }
        if (!(frame % 4) && (!tv_movie_frame(movie, frame / 4, rgba)
            || !SDL_UpdateTexture(texture, NULL, rgba, 320 * 4))) goto done;
        for (size_t i = 0; i < AUDIO_FRAMES; ++i) {
            size_t source = (frame * AUDIO_FRAMES + i) / 4;
            Sint16 sample = source < audio_size ? (Sint16)(((int)audio[source] - 128) * 256 * volume / 100) : 0;
            samples[i * 2] = samples[i * 2 + 1] = sample;
        }
        if (!tv_movie_draw(r->renderer, texture)
            || !record_frame(r, samples) || !SDL_RenderPresent(r->renderer)) goto done;
        tv_test_recording_wait(r);
        if (frame_limit && ++*frames >= frame_limit) { result = 2; goto done; }
    }
    result = 1;
done:
    if (!result) fprintf(stderr, "Cannot record TVI movie: %s\n", SDL_GetError());
    SDL_DestroyTexture(texture);
    free(rgba);
    return result;
}

int tv_test_recording_close(TvTestRecording *r)
{
    int ok = 1, temp_fd = -1;
    pid_t mux;
    char *temp;
    if (!r) return 1;
    SDL_LockMutex(r->mutex);
    r->writer_done = 1;
    SDL_SignalCondition(r->condition);
    SDL_UnlockMutex(r->mutex);
    int writer_status;
    SDL_WaitThread(r->writer, &writer_status);
    if (writer_status) { fprintf(stderr, "Video writer failed\n"); ok = 0; }
    if (close(r->pipe_fd) < 0) {
        fprintf(stderr, "Cannot close video stream: %s\n", strerror(errno)); ok = 0;
    }
    if (fclose(r->audio_file)) {
        fprintf(stderr, "Cannot finish recorded audio: %s\n", strerror(errno)); ok = 0;
    }
    if (!child_status(r->encoder, "Video encoder")) ok = 0;
    if (!r->frames) { fprintf(stderr, "Recording contains no frames\n"); ok = 0; }
    temp = malloc(strlen(r->output) + sizeof(".tmp.XXXXXX"));
    if (!temp) { fprintf(stderr, "Cannot allocate video output path\n"); ok = 0; }
    if (ok) {
        sprintf(temp, "%s.tmp.XXXXXX", r->output);
        temp_fd = mkstemp(temp);
        if (temp_fd < 0 || close(temp_fd)) {
            fprintf(stderr, "Cannot create video output: %s\n", strerror(errno));
            ok = 0;
        }
    }
    if (ok) {
        mux = fork();
        if (mux < 0) { fprintf(stderr, "Cannot start video muxer: %s\n", strerror(errno)); ok = 0; }
        else if (!mux) {
            execlp("ffmpeg", "ffmpeg", "-nostdin", "-loglevel", "error", "-y",
                   "-i", r->video_path, "-f", "s16le", "-ar", "44100", "-ac", "2",
                   "-i", r->audio_path, "-c:v", "copy", "-c:a", "libopus", "-b:a", "128k",
                   "-shortest", "-f", "webm", temp, (char *)NULL);
            _exit(127);
        } else if (!child_status(mux, "Video muxer")) ok = 0;
    }
    if (ok && link(temp, r->output) < 0) {
        fprintf(stderr, "Cannot publish video %s: %s\n", r->output, strerror(errno)); ok = 0;
    }
    if (temp_fd >= 0) unlink(temp);
    if (ok) printf("Recorded %d frames to %s\n", r->frames, r->output);
    else fprintf(stderr, "Recording could not be finalized. Recovery files preserved:\n"
                 "Video: %s\nAudio: %s (signed 16-bit little-endian, 44100 Hz, stereo)\n",
                 r->video_path, r->audio_path);
    free(temp);
    discard(r, ok);
    return ok;
}

#else /* _WIN32 */

TvTestRecording *tv_test_recording_open(const char *output, SDL_Renderer *renderer, TvAudio *audio,
                                        int interactive)
{
    (void)output; (void)renderer; (void)audio; (void)interactive;
    fprintf(stderr, "Video recording is not supported on this platform\n");
    return NULL;
}

int tv_test_recording_frame(TvTestRecording *recording)
{
    (void)recording;
    return 1;
}

void tv_test_recording_wait(TvTestRecording *recording)
{
    (void)recording;
}

int tv_test_recording_movie(TvTestRecording *recording, TvMovie *movie, int volume,
                            long *frames, long frame_limit)
{
    (void)recording; (void)movie; (void)volume; (void)frames; (void)frame_limit;
    fprintf(stderr, "Video recording is not supported on this platform\n");
    return 0;
}

int tv_test_recording_close(TvTestRecording *recording)
{
    (void)recording;
    return 1;
}

#endif
