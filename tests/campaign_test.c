#include "campaign.h"
#include "terrain.h"
#include "tunnel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    TvVoxEntry entries[3] = {{.level_name = "first"}, {.level_name = "second"}, {.level_name = "last"}};
    TvCampaign campaign = {.episodes = {
        {.entries = entries, .entry_count = 1},
        {.entries = entries + 1, .entry_count = 1},
        {.entries = entries + 2, .entry_count = 1}}};
    CHECK(!strcmp(tv_campaign_current(&campaign)->level_name, "first"));
    CHECK(tv_campaign_has_next(&campaign) && tv_campaign_next(&campaign));
    CHECK(campaign.episode == 1 && !campaign.level);
    CHECK(!strcmp(tv_campaign_current(&campaign)->level_name, "second"));
    CHECK(tv_campaign_next(&campaign) && !tv_campaign_has_next(&campaign));
    CHECK(!strcmp(tv_campaign_current(&campaign)->level_name, "last"));
    CHECK(!tv_campaign_next(&campaign) && campaign.episode == 2);
    tv_campaign_restart(&campaign);
    CHECK(!campaign.episode && !campaign.level);
    campaign = (TvCampaign){0};
    CHECK(!tv_campaign_current(&campaign) && !tv_campaign_next(&campaign));
    if (argc > 1 && !strcmp(argv[1], "--real-data")) {
        size_t count = 0, portals = 0;
        TvTerrain *terrain = calloc(1, sizeof(*terrain));
        CHECK(terrain && tv_campaign_load("TV", &campaign));
        do {
            const TvVoxEntry *entry = tv_campaign_current(&campaign);
            TvTunnelPortals tunnels = {0};
            CHECK(entry && tv_terrain_load_level("TV/CDROM.POD", entry->level_name, terrain));
            CHECK(tv_tunnel_portals_load("TV/CDROM.POD", entry->level_name, &tunnels));
            printf("%s: %zu portals\n", entry->level_name, tunnels.count);
            portals += tunnels.count;
            tv_tunnel_portals_free(&tunnels);
            tv_terrain_free(terrain);
            ++count;
        } while (tv_campaign_next(&campaign));
        CHECK(count == 26 && portals > 0);
        CHECK(!strcmp(tv_campaign_current(&campaign)->level_name, "mcore.lvl"));
        tv_campaign_restart(&campaign);
        CHECK(!strcmp(tv_campaign_current(&campaign)->level_name, "artic.lvl"));
        tv_campaign_free(&campaign);
        CHECK(!tv_campaign_current(&campaign));
        free(terrain);
    }
    return 0;
}
