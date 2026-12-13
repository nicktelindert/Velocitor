#include "enemy_shots.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int tv_game_add_enemy_shot(TvEnemyShots *list, const TvFighter *fighter, TvTank *tank,
                           const TvObjectDefinition *def)
{
    size_t i;
    TvFighterShot *next;
    for (i = 0; i < list->count; ++i) {
        if (!list->shots[i].active) {
            if (tank) tv_tank_shot_init(&list->shots[i], tank, def);
            else tv_fighter_shot_init(&list->shots[i], fighter, def);
            return 1;
        }
    }
    if (list->count == SIZE_MAX / sizeof(*next)) {
        fprintf(stderr, "Too many fighter projectiles\n");
        return 0;
    }
    next = realloc(list->shots, (list->count + 1) * sizeof(*next));
    if (!next) {
        fprintf(stderr, "Cannot allocate fighter projectile\n");
        return 0;
    }
    list->shots = next;
    if (tank) tv_tank_shot_init(&list->shots[list->count], tank, def);
    else tv_fighter_shot_init(&list->shots[list->count], fighter, def);
    ++list->count;
    return 1;
}

int tv_game_step_fighters(TvFighter *fighters, TvTank *tanks, TvObjects *objects,
                          const TvTerrain *terrain, const TvFlightCamera *camera,
                          double player_speed, TvEnemyShots *shots, TvPlayerHealth *health,
                          TvAudio *audio, double dt, TvFlightCollision collision, void *collision_context,
                          int boss_active)
{
    size_t i;
    for (i = 0; i < shots->count; ++i) {
        TvFighterShot *shot = &shots->shots[i];
        int hit = tv_fighter_shot_step_collide(shot, terrain, camera, health, dt,
                                               collision, collision_context);
        if (shot->proximity_pending) {
            if (audio) tv_audio_play_projectile(audio, shot->type, shot->x, shot->z, camera);
            shot->proximity_pending = 0;
        }
        if (hit) {
            printf("Hit! Shields: %.1f%%\n", health->shields * 100.0 / 65535.0);
            if (audio) tv_audio_play_hit(audio);
        }
    }
    for (i = 0; i < objects->object_count; ++i) {
        const TvObjectDefinition *def = &objects->definitions[objects->objects[i].definition];
        if (objects->objects[i].strength <= 0 || (def->attack_retreat[2] && !boss_active)) continue;
        /* Logic 21 (C-Nome Factory boss, GAME.EXE 0x27470): periodically
           spawns logic-19 C-Nome walkers by recycling defeated walker slots. */
        if (def->logic == 21 && fighters && terrain && dt > 0) {
            double fx = tv_world_offset_to_map(objects->objects[i].x, def->offset_x);
            double fz = tv_world_offset_to_map(objects->objects[i].z, def->offset_z);
            double dx = fx - camera->x, dz = fz - camera->z;
            dx -= floor((dx + 128.0) / 256.0) * 256.0;
            dz -= floor((dz + 128.0) / 256.0) * 256.0;
            if (hypot(dx, dz) < 5.0) {
                fighters[i].aux_timer += dt;
                if (fighters[i].aux_timer >= 4.0) {
                    fighters[i].aux_timer -= 4.0;
                    for (size_t j = 0; j < objects->object_count; ++j) {
                        TvObject *slot = &objects->objects[j];
                        const TvObjectDefinition *sdef = &objects->definitions[slot->definition];
                        if (sdef->logic != 19 || slot->strength > 0) continue;
                        slot->x = objects->objects[i].x;
                        slot->z = objects->objects[i].z;
                        slot->strength = slot->initial_strength > 0 ? slot->initial_strength : 4096;
                        slot->destroyed = 0;
                        tv_fighter_init(&fighters[j], slot, sdef, terrain);
                        break;
                    }
                }
            }
            continue;
        }
        if (fighters && tv_fighter_step(&fighters[i], def, i, terrain, camera, dt)
            && !tv_game_add_enemy_shot(shots, &fighters[i], NULL, def)) return 0;
        if (tanks && tv_tank_step(&tanks[i], def, camera, player_speed, dt)
            && !tv_game_add_enemy_shot(shots, NULL, &tanks[i], def)) return 0;
    }
    return 1;
}
