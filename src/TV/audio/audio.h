#ifndef TV_AUDIO_H
#define TV_AUDIO_H

#include "flight.h"

typedef struct TvAudio TvAudio;

TvAudio *tv_audio_load(const char *startup_path);
int tv_audio_start_music(TvAudio *audio, const char *path, const char *level);
int tv_audio_start_boss_music(TvAudio *audio, const char *path, const char *music, int *changed);
int tv_audio_start_menu_music(TvAudio *audio, const char *path);
int tv_audio_set_volume(TvAudio *audio, int sound, int music);
int tv_audio_pause(TvAudio *audio, int paused);
int tv_audio_render_samples(TvAudio *audio, Sint16 *samples, size_t frames);
void tv_audio_pause_effects(TvAudio *audio, int paused);
void tv_audio_stop_effects(TvAudio *audio);
void tv_audio_play_projectile(TvAudio *audio, int type, double x, double z,
                              const TvFlightCamera *camera);
void tv_audio_play_hit(TvAudio *audio);
void tv_audio_play_player_shot(TvAudio *audio);
void tv_audio_play_ion_shot(TvAudio *audio);
void tv_audio_play_rtl_shot(TvAudio *audio);
void tv_audio_play_missile(TvAudio *audio);
void tv_audio_play_pickup(TvAudio *audio);
void tv_audio_play_scrape(TvAudio *audio);
void tv_audio_play_electric(TvAudio *audio);
void tv_audio_play_departure(TvAudio *audio);
void tv_audio_play_warning(TvAudio *audio);
void tv_audio_afterburner(TvAudio *audio, int active);
void tv_audio_free(TvAudio *audio);

#endif
