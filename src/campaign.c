#include "campaign.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int tv_campaign_load(const char *directory, TvCampaign *campaign)
{
    const char *names[] = {"SHARE.VOX", "RETAIL1.VOX", "RETAIL2.VOX"};
    size_t i;
    char *path = malloc(strlen(directory) + 32);
    *campaign = (TvCampaign){0};
    if (!path) {
        fprintf(stderr, "Cannot allocate campaign path\n");
        return 0;
    }
    for (i = 0; i < 3; ++i) {
        size_t length = strlen(directory);
        sprintf(path, "%s%s%s", directory, length && directory[length - 1] != '/' ? "/" : "", names[i]);
        if (!tv_vox_read(path, &campaign->episodes[i]) || !campaign->episodes[i].entry_count) {
            fprintf(stderr, "Cannot load campaign episode: %s\n", path);
            free(path);
            tv_campaign_free(campaign);
            return 0;
        }
    }
    free(path);
    return 1;
}

void tv_campaign_free(TvCampaign *campaign)
{
    size_t i;
    for (i = 0; i < 3; ++i) tv_vox_free(&campaign->episodes[i]);
    *campaign = (TvCampaign){0};
}

const TvVoxEntry *tv_campaign_current(const TvCampaign *campaign)
{
    if (campaign->episode >= 3 || campaign->level >= campaign->episodes[campaign->episode].entry_count)
        return NULL;
    return &campaign->episodes[campaign->episode].entries[campaign->level];
}

int tv_campaign_has_next(const TvCampaign *campaign)
{
    return tv_campaign_current(campaign) &&
        (campaign->level + 1 < campaign->episodes[campaign->episode].entry_count || campaign->episode + 1 < 3);
}

int tv_campaign_next(TvCampaign *campaign)
{
    if (!tv_campaign_has_next(campaign)) return 0;
    if (++campaign->level == campaign->episodes[campaign->episode].entry_count) {
        ++campaign->episode;
        campaign->level = 0;
    }
    return 1;
}

void tv_campaign_restart(TvCampaign *campaign)
{
    campaign->episode = campaign->level = 0;
}
