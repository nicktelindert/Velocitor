#include "campaign.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int tv_campaign_load(const char *directory, TvCampaign *campaign)
{
    static const char *const names[TV_CAMPAIGN_MAIN_EPISODES] = {
        "SHARE.VOX", "RETAIL1.VOX", "RETAIL2.VOX"
    };
    size_t i, length = strlen(directory);
    const char *sep = length && directory[length - 1] != '/' && directory[length - 1] != '\\' ? "/" : "";
    char *path = malloc(length + 32);
    *campaign = (TvCampaign){0};
    if (!path) {
        fprintf(stderr, "Cannot allocate campaign path\n");
        return 0;
    }
    for (i = 0; i < TV_CAMPAIGN_MAIN_EPISODES; ++i) {
        sprintf(path, "%s%s%s", directory, sep, names[i]);
        if (!tv_vox_read(path, &campaign->episodes[i]) || !campaign->episodes[i].entry_count) {
            fprintf(stderr, "Cannot load campaign episode: %s\n", path);
            free(path);
            tv_campaign_free(campaign);
            return 0;
        }
    }
    /* Optional secret episode (GEIGER.VOX / Hidden Planet). */
    sprintf(path, "%s%sGEIGER.VOX", directory, sep);
    if (tv_vox_read(path, &campaign->episodes[TV_CAMPAIGN_HIDDEN_EPISODE])
        && campaign->episodes[TV_CAMPAIGN_HIDDEN_EPISODE].entry_count > 0) {
        campaign->has_hidden = 1;
    } else {
        sprintf(path, "%s%sgeiger.vox", directory, sep);
        if (tv_vox_read(path, &campaign->episodes[TV_CAMPAIGN_HIDDEN_EPISODE])
            && campaign->episodes[TV_CAMPAIGN_HIDDEN_EPISODE].entry_count > 0) {
            campaign->has_hidden = 1;
        }
    }
    free(path);
    return 1;
}

void tv_campaign_free(TvCampaign *campaign)
{
    size_t i;
    for (i = 0; i < TV_CAMPAIGN_MAX_EPISODES; ++i) tv_vox_free(&campaign->episodes[i]);
    *campaign = (TvCampaign){0};
}

const TvVoxEntry *tv_campaign_current(const TvCampaign *campaign)
{
    if (campaign->episode >= TV_CAMPAIGN_MAX_EPISODES
        || campaign->level >= campaign->episodes[campaign->episode].entry_count)
        return NULL;
    return &campaign->episodes[campaign->episode].entries[campaign->level];
}

int tv_campaign_has_next(const TvCampaign *campaign)
{
    if (!tv_campaign_current(campaign)) return 0;
    if (campaign->level + 1 < campaign->episodes[campaign->episode].entry_count) return 1;
    /* Main episodes chain 0 -> 1 -> 2; hidden and custom episodes are standalone. */
    if (campaign->custom_standalone) return 0;
    return campaign->episode + 1 < TV_CAMPAIGN_MAIN_EPISODES;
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
