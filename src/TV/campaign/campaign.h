#ifndef TV_CAMPAIGN_H
#define TV_CAMPAIGN_H

#include "tv_data.h"

enum {
    TV_CAMPAIGN_MAIN_EPISODES = 3,
    TV_CAMPAIGN_HIDDEN_EPISODE = 3,
    TV_CAMPAIGN_MAX_EPISODES = 4
};

typedef struct {
    TvVox episodes[TV_CAMPAIGN_MAX_EPISODES];
    int has_hidden;
    int custom_standalone;
    size_t episode, level;
} TvCampaign;

int tv_campaign_load(const char *directory, TvCampaign *campaign);
void tv_campaign_free(TvCampaign *campaign);
const TvVoxEntry *tv_campaign_current(const TvCampaign *campaign);
int tv_campaign_has_next(const TvCampaign *campaign);
int tv_campaign_next(TvCampaign *campaign);
void tv_campaign_restart(TvCampaign *campaign);

#endif
