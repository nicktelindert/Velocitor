#include "game_combat.h"

#include <stdlib.h>

const char *const tv_game_projectile_models[TV_PROJECTILE_MODELS] = {
    "BRADMIS.BIN",
    "FRAG1.BIN",
    "FRAG2.BIN",
    "FRAG3.BIN",
    "CHUNK.BIN"
};

void tv_game_apply_difficulty(TvObjects *objects, TvDifficulty difficulty)
{
    for (size_t i = 0; i < objects->object_count; ++i) {
        TvObject *object = &objects->objects[i];
        int64_t strength = object->strength;
        if (strength <= 0) continue;
        if (difficulty == TV_DIFFICULTY_HARD) strength = strength * 3 / 2;
        else if (difficulty == TV_DIFFICULTY_TERMINAL) strength *= 2;
        object->strength = object->initial_strength = strength > INT32_MAX ? INT32_MAX : (int32_t)strength;
    }
}

void tv_game_fire_weapon(TvPlayerWeapon *weapon, const TvFlightCamera *camera,
                         double speed, int firing, int alive, double dt, TvAudio *audio)
{
    TvGun gun = weapon->selected;
    if (!tv_weapon_fire(weapon, camera, speed, firing, alive, dt) || !audio) return;
    if (gun == TV_GUN_ION) tv_audio_play_ion_shot(audio);
    else if (gun == TV_GUN_RTL) tv_audio_play_rtl_shot(audio);
    else if (gun >= TV_GUN_MAM && gun <= TV_GUN_SWT) tv_audio_play_missile(audio);
    else if (gun == TV_GUN_PAC) tv_audio_play_player_shot(audio);
}

static int spawn_drops(TvPickups *pickups, const TvPlayerWeapon *weapon,
                       const TvObjects *objects, const TvWeaponTarget *targets,
                       const double radii[TV_PICKUP_TYPES], const TvTerrain *terrain)
{
    size_t i;
    for (i = 0; i < weapon->impact_count; ++i) {
        const TvWeaponImpact *impact = &weapon->impacts[i];
        const TvObjectDefinition *def;
        const TvWeaponTarget *target;
        if (!impact->destroyed || impact->destroyed_wreck) continue;
        def = &objects->definitions[objects->objects[impact->object_index].definition];
        target = &targets[impact->object_index];
        if (!tv_pickups_drop(pickups, def, target->x, target->y, target->z, radii,
                             terrain != NULL, terrain, (unsigned)rand(), (unsigned)rand())) return 0;
    }
    return 1;
}

int tv_game_process_impacts(TvPlayerWeapon *weapon, TvPlayerHealth *health, TvPickups *pickups,
                            TvObjects *objects, TvFighter *fighters, TvTank *tanks,
                            const TvWeaponTarget *targets, const double radii[TV_PICKUP_TYPES],
                            const TvTerrain *terrain, const TvFlightCamera *camera,
                            TvEffects *effects, double dt, double *bomb_flash)
{
    size_t i, cursor = 0;
    if (!spawn_drops(pickups, weapon, objects, targets, radii, terrain)) return 0;
    tv_effects_step(effects, dt);
    for (i = 0; i < weapon->impact_count; ++i) tv_effects_add(effects, &weapon->impacts[i]);
    if (!weapon->bomb_pending) return 1;
    weapon->bomb_pending = 0;
    do {
        cursor = tv_weapon_bomb(weapon, health, objects, fighters, tanks, targets, terrain, camera, cursor);
        if (!spawn_drops(pickups, weapon, objects, targets, radii, terrain)) return 0;
        for (i = 0; i < weapon->impact_count; ++i) tv_effects_add(effects, &weapon->impacts[i]);
    } while (cursor < objects->object_count);
    *bomb_flash = 0.125 * TV_GAME_SECOND;
    return 1;
}
