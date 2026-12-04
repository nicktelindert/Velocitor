#ifndef TV_TEST_RECORDING_H
#define TV_TEST_RECORDING_H

#include "audio.h"
#include "movie.h"

typedef struct TvTestRecording TvTestRecording;

TvTestRecording *tv_test_recording_open(const char *output, SDL_Renderer *renderer, TvAudio *audio,
                                        int interactive);
int tv_test_recording_frame(TvTestRecording *recording);
void tv_test_recording_wait(TvTestRecording *recording);
/* Returns 1 on completion/skip, 2 at the frame limit, 3 on window close, 0 on error. */
int tv_test_recording_movie(TvTestRecording *recording, TvMovie *movie, int volume,
                            long *frames, long frame_limit);
int tv_test_recording_close(TvTestRecording *recording);

#endif
