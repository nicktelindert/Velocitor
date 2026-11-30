#ifndef TV_OBJECTS_H
#define TV_OBJECTS_H

#include "mission.h"

typedef struct {
    int32_t logic, flags, radius, offset_x, offset_y, offset_z;
    char model[32], destroyed_model[32], description[256];
} TvObjectDefinition;

typedef struct {
    int32_t definition, strength, x, y, z, pitch, roll, yaw;
} TvObject;

typedef struct {
    TvObjectDefinition *definitions;
    size_t definition_count;
    TvObject *objects;
    size_t object_count;
} TvObjects;

int tv_objects_load(const char *pod_path, const char *level, TvObjects *objects);
int tv_objects_validate_targets(const TvObjects *objects, const TvMission *mission);
void tv_objects_free(TvObjects *objects);

#endif
