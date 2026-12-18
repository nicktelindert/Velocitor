#include "objects.h"
#include "text_resource.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int split_ints(char **cursor, int32_t *values, size_t count)
{
    size_t i;
    for (i = 0; i < count; ++i) {
        char *end = strchr(*cursor, ',');
        if (i + 1 < count && !end) return 0;
        if (end) *end = '\0';
        if (!tv_parse_int32(*cursor, &values[i])) return 0;
        if (end) *cursor = end + 1;
        else *cursor += strlen(*cursor);
    }
    return 1;
}

static int read_count(TextFile *file, int32_t *count)
{
    char line[256];
    return tv_next_line(file, line, sizeof(line)) && tv_parse_int32(line, count)
        && *count >= 0 && *count <= 16384;
}

static int read_ints(TextFile *file, int32_t *values, size_t count)
{
    char line[512], *cursor = line;
    const char *p;
    size_t commas = 0;
    if (!tv_next_line(file, line, sizeof(line))) return 0;
    for (p = line; *p; ++p) if (*p == ',') ++commas;
    return commas == count - 1 && split_ints(&cursor, values, count) && !*cursor;
}

static int next_marker(TextFile *file, const char *marker)
{
    char line[512];
    size_t position = file->position;
    if (tv_next_line(file, line, sizeof(line)) && strcmp(line, marker) == 0) return 1;
    file->position = position;
    return 0;
}

static int read_legacy_ints(TextFile *file, int32_t *values, size_t count, size_t legacy)
{
    size_t position = file->position;
    if (read_ints(file, values, count)) return (int)count;
    file->position = position;
    return read_ints(file, values, legacy) ? (int)legacy : 0;
}

static int parse_definition(TextFile *file, TvObjectDefinition *definition)
{
    char line[512], *cursor, *comma;
    int32_t values[6];
    if (!tv_next_line(file, line, sizeof(line))) return 0;
    cursor = line;
    if (!split_ints(&cursor, values, 6)) return 0;
    comma = strchr(cursor, ',');
    if (!comma) return 0;
    *comma++ = '\0';
    if (!*cursor || !*comma || strlen(cursor) >= sizeof(definition->model)
        || strlen(comma) >= sizeof(definition->destroyed_model)) return 0;
    definition->logic = values[0]; definition->flags = values[1];
    definition->radius = values[2]; definition->offset_x = values[3];
    definition->offset_y = values[4]; definition->offset_z = values[5];
    strcpy(definition->model, cursor);
    strcpy(definition->destroyed_model, comma);

    if (!read_ints(file, values, 5)) return 0;
    definition->motion_weapon = (TvObjectMotionWeapon){
        values[0], values[1], values[2], values[3], values[4]
    };
    definition->attack_retreat[0] = 32;
    definition->attack_retreat[1] = 16;
    strcpy(definition->sound_effects[0], "null");
    strcpy(definition->sound_effects[1], "null");
    if (!read_ints(file, definition->attributes, 4)) return 0;
    int fields = read_legacy_ints(file, definition->firing_vertices, 9, 5);
    if (!fields || definition->firing_vertices[0] < 0
        || definition->firing_vertices[0] >= fields) return 0;
    if (next_marker(file, ";NewHit")) {
        fields = read_legacy_ints(file, definition->hit_parameters, 17, 9);
        if (!fields || definition->hit_parameters[0] < 0
            || definition->hit_parameters[0] > (fields - 1) / 2) return 0;
    }
    if (next_marker(file, "!NewAtakRet") && !read_ints(file, definition->attack_retreat, 4)) return 0;
    if (!tv_next_line(file, definition->description, sizeof(definition->description))) return 0;
    if (next_marker(file, "#New2ndweapon")) {
        if (!read_ints(file, definition->second_weapon, 4)) return 0;
    } else {
        int64_t shot_speed = (int64_t)definition->motion_weapon.speed * 2;
        if (shot_speed < INT32_MIN || shot_speed > INT32_MAX) return 0;
        definition->second_weapon[3] = (int32_t)shot_speed;
    }
    if (next_marker(file, "%SFX")
        && (!tv_next_line(file, definition->sound_effects[0], sizeof(definition->sound_effects[0]))
            || !tv_next_line(file, definition->sound_effects[1], sizeof(definition->sound_effects[1]))))
        return 0;
    return 1;
}

size_t tv_objects_definition_bytes(unsigned char *bytes, size_t size)
{
    TextFile file = {bytes, size, 0};
    int32_t count;
    if (!read_count(&file, &count)) return 0;
    for (int32_t i = 0; i < count; ++i) {
        TvObjectDefinition def = {0};
        if (!parse_definition(&file, &def)) return 0;
    }
    return file.position;
}

int tv_objects_load(const char *path, const char *level_name, TvObjects *objects)
{
    TvPod pod = {0};
    TextFile level = {0}, data = {0};
    char name[33], line[512], *cursor;
    int32_t count, values[8];
    size_t i;
    int ok = 0;
    if (!path || !level_name || !objects) return 0;
    memset(objects, 0, sizeof(*objects));
    if (!tv_pod_read(path, &pod)) {
        fprintf(stderr, "Cannot read POD index: %s\n", path);
        goto done;
    }
    if (!tv_resource_name(name, "LEVELS\\", level_name)
        || !tv_read_text(path, &pod, name, &level)) goto done;
    for (i = 0; i <= 12; ++i)
        if (!tv_next_line(&level, line, sizeof(line))) {
            fprintf(stderr, "Invalid level descriptor at line %zu\n", i + 1);
            goto done;
        }
    if (!tv_resource_name(name, "DATA\\", line) || !tv_read_text(path, &pod, name, &data))
        goto done;
    if (!read_count(&data, &count)) {
        fprintf(stderr, "Invalid object definition count\n");
        goto done;
    }
    objects->definition_count = (size_t)count;
    if (count) {
        objects->definitions = calloc((size_t)count, sizeof(*objects->definitions));
        if (!objects->definitions) {
            fprintf(stderr, "Cannot allocate object definitions\n");
            goto done;
        }
    }
    for (i = 0; i < objects->definition_count; ++i) {
        if (!parse_definition(&data, &objects->definitions[i])) {
            fprintf(stderr, "Invalid or unsupported object definition at index %zu\n", i);
            goto done;
        }
    }
    if (!read_count(&data, &count)) {
        fprintf(stderr, "Invalid object placement count\n");
        goto done;
    }
    objects->object_count = (size_t)count;
    if (count) {
        objects->objects = calloc((size_t)count, sizeof(*objects->objects));
        if (!objects->objects) {
            fprintf(stderr, "Cannot allocate object placements\n");
            goto done;
        }
    }
    for (i = 0; i < objects->object_count; ++i) {
        TvObject *object = &objects->objects[i];
        size_t commas = 0;
        const char *p;
        if (!tv_next_line(&data, line, sizeof(line))) goto invalid_object;
        for (p = line; *p; ++p) if (*p == ',') ++commas;
        if (commas != 7) goto invalid_object;
        cursor = line;
        if (!split_ints(&cursor, values, 8) || *cursor
            || values[0] < 0 || (size_t)values[0] >= objects->definition_count)
            goto invalid_object;
        object->definition = values[0]; object->strength = values[1];
        object->initial_strength = values[1];
        object->x = values[2]; object->y = values[3]; object->z = values[4];
        object->pitch = values[5]; object->roll = values[6]; object->yaw = values[7];
    }
    ok = 1;
    goto done;
invalid_object:
    fprintf(stderr, "Invalid object placement at index %zu\n", i);
done:
    free(level.data);
    free(data.data);
    tv_pod_free(&pod);
    if (!ok) tv_objects_free(objects);
    return ok;
}

int tv_objects_validate_targets(const TvObjects *objects, const TvMission *mission)
{
    size_t i, j;
    if (!objects || !mission) return 0;
    for (i = 0; i < mission->waypoint_count; ++i) {
        if (mission->waypoints[i].type == 5
            && (mission->waypoints[i].boss_id < 0
                || (size_t)mission->waypoints[i].boss_id >= objects->object_count)) {
            fprintf(stderr, "Invalid boss object ID %d at waypoint %zu\n",
                    (int)mission->waypoints[i].boss_id, i + 1);
            return 0;
        }
        for (j = 0; j < mission->waypoints[i].target_count; ++j) {
            int32_t id = mission->waypoints[i].target_ids[j];
            if (id < 0 || (size_t)id >= objects->object_count) {
                fprintf(stderr, "Invalid target object ID %d at waypoint %zu\n", (int)id, i + 1);
                return 0;
            }
    }
        }
    return 1;
}

void tv_objects_free(TvObjects *objects)
{
    if (!objects) return;
    free(objects->definitions);
    free(objects->objects);
    memset(objects, 0, sizeof(*objects));
}
