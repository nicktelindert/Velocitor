#ifndef TV_OBJECTS_H
#define TV_OBJECTS_H

#include "mission.h"

typedef struct {
    int32_t speed, turn, fire_interval, shot_damage, shot_type;
} TvObjectMotionWeapon;

typedef struct {
    int32_t logic, flags, radius, offset_x, offset_y, offset_z;
    char model[32], destroyed_model[32], description[256];
    TvObjectMotionWeapon motion_weapon;
    int32_t attributes[4], firing_vertices[9], hit_parameters[17];
    int32_t attack_retreat[4], second_weapon[4];
    char sound_effects[2][256];
} TvObjectDefinition;

typedef struct {
    int32_t definition, strength, x, y, z, pitch, roll, yaw;
    int32_t initial_strength;
    int destroyed;
} TvObject;

typedef struct {
    TvObjectDefinition *definitions;
    size_t definition_count;
    TvObject *objects;
    size_t object_count;
} TvObjects;

size_t tv_objects_definition_bytes(unsigned char *bytes, size_t size);
int tv_objects_load(const char *pod_path, const char *level, TvObjects *objects);
int tv_objects_validate_targets(const TvObjects *objects, const TvMission *mission);
void tv_objects_free(TvObjects *objects);

#endif
