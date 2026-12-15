#ifndef TV_MISSION_H
#define TV_MISSION_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int type;
    int32_t x, y, z;
    char description[128];
    char destination[64];
    size_t target_count;
    int32_t *target_ids;
    int32_t boss_id;
    char boss_music[32];
    int32_t pitch, roll, yaw;
} TvWaypoint;

typedef struct {
    char *briefing;
    TvWaypoint *waypoints;
    size_t waypoint_count;
} TvMission;

int tv_mission_load(const char *pod_path, const char *level, TvMission *mission);
void tv_mission_free(TvMission *mission);
const char *tv_waypoint_type_name(int type);
double tv_world_to_map(int32_t coordinate);
double tv_world_offset_to_map(int32_t coordinate, int32_t offset);

#endif
