#ifndef TV_CAMPAIGN_H
#define TV_CAMPAIGN_H

#include "tv_data.h"

typedef struct {
    TvVox episodes[3];
    size_t episode, level;
} TvCampaign;

int tv_campaign_load(const char *directory, TvCampaign *campaign);
void tv_campaign_free(TvCampaign *campaign);
const TvVoxEntry *tv_campaign_current(const TvCampaign *campaign);
int tv_campaign_has_next(const TvCampaign *campaign);
int tv_campaign_next(TvCampaign *campaign);
void tv_campaign_restart(TvCampaign *campaign);

#endif
