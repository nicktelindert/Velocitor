#include "mission.h"
#include "text_resource.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_xyz(char *s, int32_t *x, int32_t *y, int32_t *z)
{
    char *comma1 = strchr(s, ','), *comma2;
    if (!comma1) return 0;
    *comma1++ = '\0';
    comma2 = strchr(comma1, ',');
    if (!comma2) return 0;
    *comma2++ = '\0';
    return tv_parse_int32(s, x) && tv_parse_int32(comma1, y) && tv_parse_int32(comma2, z);
}

static int parse_nav(TextFile *nav, TvMission *mission)
{
    char line[256];
    int32_t count, type, n;
    size_t i, j;
    if (!tv_next_line(nav, line, sizeof(line)) || !tv_parse_int32(line, &count)
        || count < 0 || count > 4096) {
        fprintf(stderr, "Invalid navigation point count\n");
        return 0;
    }
    if (count) {
        mission->waypoints = calloc((size_t)count, sizeof(*mission->waypoints));
        if (!mission->waypoints) {
            fprintf(stderr, "Cannot allocate navigation points\n");
            return 0;
        }
    }
    mission->waypoint_count = (size_t)count;
    for (i = 0; i < mission->waypoint_count; ++i) {
        TvWaypoint *w = &mission->waypoints[i];
        if (!tv_next_line(nav, line, sizeof(line)) || !tv_parse_int32(line, &type)
            || !tv_next_line(nav, line, sizeof(line)) || !parse_xyz(line, &w->x, &w->y, &w->z)
            || !tv_next_line(nav, w->description, sizeof(w->description))) goto invalid;
        w->type = type;
        switch (type) {
        case 5: {
            size_t saved;
            char music_name[33];
            if (!tv_next_line(nav, line, sizeof(line)) || !tv_parse_int32(line, &w->boss_id)
                || !tv_next_line(nav, w->boss_music, sizeof(w->boss_music))
                || !tv_resource_name(music_name, "MUSIC\\", w->boss_music)
                || !tv_next_line(nav, line, sizeof(line))) goto invalid;
            saved = nav->position;
            if (!tv_next_line(nav, line, sizeof(line))) {
                if (saved < nav->size && nav->data[saved] == '!') goto invalid;
                nav->position = saved;
                break;
            }
            if (line[0] != '!') {
                nav->position = saved;
                break;
            }
            if (strcmp(line, "!NewH")) goto invalid;
            /* The optional list uses the same count/slot representation as target points. */
        }
        /* fall through */
        case 0:
            if (!tv_next_line(nav, line, sizeof(line)) || !tv_parse_int32(line, &n)
                || n < 0 || n > 4096) goto invalid;
            w->target_count = (size_t)n;
            if (n) {
                w->target_ids = calloc((size_t)n, sizeof(*w->target_ids));
                if (!w->target_ids) {
                    fprintf(stderr, "Cannot allocate target IDs\n");
                    return 0;
                }
            }
            for (j = 0; j < w->target_count; ++j)
                if (!tv_next_line(nav, line, sizeof(line))
                    || !tv_parse_int32(line, &w->target_ids[j])) goto invalid;
            break;
        case 1:
            if (!tv_next_line(nav, w->destination, sizeof(w->destination))
                || !tv_next_line(nav, line, sizeof(line))) goto invalid;
            break;
        case 4:
            if (!tv_next_line(nav, line, sizeof(line))
                || !tv_next_line(nav, line, sizeof(line))) goto invalid;
            break;
        case 6:
            if (!tv_next_line(nav, line, sizeof(line))
                || !parse_xyz(line, &w->pitch, &w->roll, &w->yaw)) goto invalid;
            break;
        case 2:
        case 3:
            break;
        default:
            fprintf(stderr, "Unsupported navigation point type %d at point %zu\n", w->type, i + 1);
            return 0;
        }
    }
    return 1;
invalid:
    fprintf(stderr, "Invalid navigation point %zu\n", i + 1);
    return 0;
}

int tv_mission_load(const char *path, const char *level_name, TvMission *mission)
{
    TvPod pod = {0};
    TextFile level = {0}, briefing = {0}, nav = {0};
    char name[33], line[256], briefing_name[33] = {0}, nav_name[33] = {0};
    size_t i, out = 0;
    int ok = 0;
    if (!path || !level_name || !mission) return 0;
    memset(mission, 0, sizeof(*mission));
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot read POD index: %s\n", path);
        goto done;
    }
    if (!tv_resource_name(name, "LEVELS\\", level_name)
        || !tv_read_text(path, &pod, name, &level)) goto done;
    for (i = 0; i < 14; ++i) {
        if (!tv_next_line(&level, line, sizeof(line))) {
            fprintf(stderr, "Invalid level descriptor at line %zu\n", i + 1);
            goto done;
        }
        if (i == 1 && !tv_resource_name(briefing_name, "DATA\\", line)) goto done;
        if (i == 13 && !tv_resource_name(nav_name, "DATA\\", line)) goto done;
    }
    if (!tv_read_text(path, &pod, nav_name, &nav)) goto done;
    if (strcmp(briefing_name, "DATA\\NULL.TXT")) {
        if (!tv_read_text(path, &pod, briefing_name, &briefing)) goto done;
        if (!tv_next_line(&briefing, line, sizeof(line))
            || !tv_next_line(&briefing, line, sizeof(line))) {
            /* Legacy/headerless custom briefing: treat entire text as body. */
            briefing.position = 0;
        }
    }
    mission->briefing = malloc(briefing.size - briefing.position + 1);
    if (!mission->briefing) {
        fprintf(stderr, "Cannot allocate mission briefing\n");
        goto done;
    }
    for (i = briefing.position; i < briefing.size; ++i) {
        unsigned char c = briefing.data[i];
        if (c == 0x1a) break;
        if (c != '\r') mission->briefing[out++] = (char)c;
    }
    mission->briefing[out] = '\0';
    if (!parse_nav(&nav, mission)) goto done;
    ok = 1;
done:
    free(level.data);
    free(briefing.data);
    free(nav.data);
    tv_pod_free(&pod);
    if (!ok) tv_mission_free(mission);
    return ok;
}

void tv_mission_free(TvMission *mission)
{
    size_t i;
    if (!mission) return;
    for (i = 0; i < mission->waypoint_count; ++i) free(mission->waypoints[i].target_ids);
    free(mission->waypoints);
    free(mission->briefing);
    memset(mission, 0, sizeof(*mission));
}

const char *tv_waypoint_type_name(int type)
{
    switch (type) {
    case 0: return "target";
    case 1: return "tunnel entrance";
    case 2: return "checkpoint";
    case 3: return "mission goal";
    case 4: return "tunnel exit";
    case 5: return "boss";
    case 6: return "start";
    default: return "unknown";
    }
}

double tv_world_to_map(int32_t coordinate)
{
    return (double)((uint32_t)coordinate & 0x0fffffffU) / 1048576.0;
}

double tv_world_offset_to_map(int32_t coordinate, int32_t offset)
{
    return (double)(((uint32_t)coordinate + (uint32_t)offset) & 0x0fffffffU) / 1048576.0;
}
