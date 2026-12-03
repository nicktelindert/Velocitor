#include "campaign.h"
#include "terrain.h"
#include "tunnel.h"
#include "objects.h"

#include <stdio.h>
#include <math.h>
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
            double original_corner = tv_terrain_height(terrain, 0, 0);
            CHECK(tv_terrain_smooth(terrain));
            CHECK(terrain->smooth_enabled && terrain->smooth_heights);
            CHECK(tv_terrain_height(terrain, 0, 0) == original_corner);
            CHECK(isfinite(tv_terrain_height(terrain, 0.375, 0.625)));
            CHECK(!terrain->atmosphere.enabled);
            CHECK(tv_terrain_load_fog("TV/CDROM.POD", entry->level_name, terrain));
            const unsigned char sky[4096] = {0};
            tv_terrain_skylight(terrain, sky, terrain->palette);
            CHECK(terrain->atmosphere.enabled);
            CHECK(terrain->atmosphere.height >= 0 && terrain->atmosphere.height <= 255.0 / 32);
            for (int c = 0; c < 3; ++c)
                CHECK(isfinite(terrain->atmosphere.color[c]) && terrain->atmosphere.color[c] >= 0
                    && terrain->atmosphere.color[c] <= 1);
            CHECK(tv_tunnel_portals_load("TV/CDROM.POD", entry->level_name, &tunnels));
            TvObjects objects = {0};
            CHECK(tv_objects_load("TV/CDROM.POD", entry->level_name, &objects));
            tv_objects_free(&objects);
            for (size_t i = 0; i < tunnels.count; ++i) {
                CHECK(tv_objects_load("TV/CDROM.POD", tunnels.portals[i].level, &objects));
                tv_objects_free(&objects);
            }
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
