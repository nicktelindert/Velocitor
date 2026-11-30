#ifndef TV_AUDIO_H
#define TV_AUDIO_H

#include "flight.h"

typedef struct TvAudio TvAudio;

TvAudio *tv_audio_load(const char *startup_path);
void tv_audio_play_projectile(TvAudio *audio, int type, double x, double z,
                              const TvFlightCamera *camera);
void tv_audio_play_hit(TvAudio *audio);
void tv_audio_free(TvAudio *audio);

#endif
