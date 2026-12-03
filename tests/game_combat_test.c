#include "game_combat.h"
#include "enemy_shots.h"
#include "player_collision.h"
#include "cave.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

struct TvAudio { int pac, ion, rtl, missile, hits, projectiles; };
struct TvEffects { int steps, impacts, destroyed; };

void tv_audio_play_player_shot(TvAudio *audio) { ++audio->pac; }
void tv_audio_play_ion_shot(TvAudio *audio) { ++audio->ion; }
void tv_audio_play_rtl_shot(TvAudio *audio) { ++audio->rtl; }
void tv_audio_play_missile(TvAudio *audio) { ++audio->missile; }
void tv_audio_play_hit(TvAudio *audio) { ++audio->hits; }
void tv_audio_play_projectile(TvAudio *audio, int32_t type, double x, double z, const TvFlightCamera *camera)
{
    (void)type; (void)x; (void)z; (void)camera;
    ++audio->projectiles;
}
void tv_effects_step(TvEffects *effects, double dt) { if (dt > 0) ++effects->steps; }
void tv_effects_add(TvEffects *effects, const TvWeaponImpact *impact)
{
    ++effects->impacts;
    effects->destroyed += impact->destroyed;
}

static int player_collisions(void)
{
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    TvObjects empty = {0};
    TvFlightCamera from = {.y = 1}, camera;
    TvPlayerHealth health;
    CHECK(terrain);
    for (int fast = 0; fast < 2; ++fast) {
        health = (TvPlayerHealth){.shields = 65535};
        camera = (TvFlightCamera){.y = -1, .pitch = -1.5707963267948966};
        CHECK(tv_player_collide_world(terrain, 0, TV_PLAYER_COLLISION_RADIUS, &empty, NULL,
                                       &from, &camera, &health, fast ? 3.0345 : .25));
        CHECK(health.shields == (fast ? 0 : 61439));
        CHECK(camera.y >= TV_PLAYER_COLLISION_RADIUS && camera.pitch > 1.5);
    }
    health = (TvPlayerHealth){.shields = 10000, .invulnerable = 1};
    CHECK(tv_player_collision_damage(&health, 3) && health.shields == 10000);
    health.invulnerable = 0;
    CHECK(!tv_player_collision_damage(&health, 3) && health.shields == 10000);
    health.grace = 0; health.invincibility_time = 1;
    CHECK(tv_player_collision_damage(&health, 3) && health.shields == 10000);
    health.grace = health.invincibility_time = 0;
    health.invisibility_time = 1;
    CHECK(tv_player_collision_damage(&health, .5) && health.shields == 0);

    from = (TvFlightCamera){.y = .031};
    camera = (TvFlightCamera){.y = .029, .z = .04, .pitch = -.05};
    health = (TvPlayerHealth){.shields = 65535};
    CHECK(tv_player_collide_world(terrain, 0, TV_PLAYER_COLLISION_RADIUS, &empty, NULL,
                                   &from, &camera, &health, .25));
    CHECK(health.shields > 61439 && health.shields < 65535);
    from = (TvFlightCamera){.y = 15};
    camera = (TvFlightCamera){.y = 16, .pitch = 1.5707963267948966};
    health = (TvPlayerHealth){.shields = 65535};
    CHECK(tv_player_collide_world(terrain, 1, TV_PLAYER_COLLISION_RADIUS, &empty, NULL,
                                   &from, &camera, &health, .25));
    CHECK(health.shields == 61439 && camera.pitch < -1.5
          && camera.y <= tv_cave_ceiling(terrain, 0, 0) - TV_PLAYER_COLLISION_RADIUS);

    TvModelVertex vertices[] = {{.x = -8, .y = 0, .z = -1}, {.x = 8, .y = 32, .z = 1}};
    TvModel model = {.scale = 1, .vertex_count = 2, .vertices = vertices};
    TvObjectDefinition definition = {.logic = 9};
    TvObject object = {.strength = 1};
    TvObjects objects = {.objects = &object, .object_count = 1,
        .definitions = &definition, .definition_count = 1};
    TvWeaponTarget target = {0};
    tv_weapon_target_bounds(&target, &model, 9);
    from = (TvFlightCamera){.y = 1, .z = 254};
    camera = (TvFlightCamera){.y = 1, .z = 2};
    health = (TvPlayerHealth){.shields = 65535};
    CHECK(tv_player_collide_world(terrain, 0, TV_PLAYER_COLLISION_RADIUS, &objects, &target,
                                   &from, &camera, &health, .5));
    CHECK(health.shields == 49151 && camera.z > 255 && fabs(fabs(camera.yaw) - 3.141592653589793) < 1e-8);
    from.y = 2.5;
    camera = (TvFlightCamera){.y = 2.5, .z = 2};
    CHECK(!tv_player_collide_world(terrain, 0, TV_PLAYER_COLLISION_RADIUS, &objects, &target,
                                    &from, &camera, &health, 3));
    object.strength = 0; object.destroyed = 1;
    from.y = 1;
    camera = (TvFlightCamera){.y = 1, .z = 2};
    CHECK(!tv_player_collide_world(terrain, 0, TV_PLAYER_COLLISION_RADIUS, &objects, &target,
                                    &from, &camera, &health, 3));
    definition.logic = 0; object.destroyed = 0;
    health = (TvPlayerHealth){.shields = 65535, .invulnerable = 1};
    CHECK(tv_player_collide_world(terrain, 0, TV_PLAYER_COLLISION_RADIUS, &objects, &target,
                                   &from, &camera, &health, 3));
    CHECK(health.shields == 65535 && camera.z > 255);
    TvTargetContact contact;
    TvFlightCamera edge = {.x = -.53, .y = 1};
    TvFlightCamera away = {.x = -1, .y = 1};
    CHECK(!tv_weapon_target_contact(&target, &edge, &away, 0, .03, &contact));
    away = (TvFlightCamera){.x = -.53, .y = 1, .z = .01};
    CHECK(!tv_weapon_target_contact(&target, &edge, &away, 0, .03, &contact));
    away.x = 0;
    CHECK(tv_weapon_target_contact(&target, &edge, &away, 0, .03, &contact));
    CHECK(contact.fraction == 0 && contact.normal[0] == -1);
    edge.x = -.52;
    CHECK(tv_weapon_target_contact(&target, &edge, &away, 0, .03, &contact));
    CHECK(fabs(contact.depth - .01) < 1e-8);
    TvWeaponTarget plane = target;
    plane.body_half_z = 0;
    edge = (TvFlightCamera){.y = 1, .z = -1};
    away = (TvFlightCamera){.y = 1, .z = 1};
    CHECK(tv_weapon_target_contact(&plane, &edge, &away, 0, .03, &contact));
    CHECK(fabs(contact.fraction - .485) < 1e-8 && contact.normal[2] == -1);
    object.strength = 1; object.destroyed = 0;
    target.x = 255.95; target.yaw = .6; target.pitch = .2;
    from = (TvFlightCamera){.x = 254, .y = 1};
    camera = (TvFlightCamera){.x = 1, .y = 1, .yaw = 1.5707963267948966};
    health = (TvPlayerHealth){.shields = 65535};
    CHECK(tv_player_collide_world(terrain, 0, TV_PLAYER_COLLISION_RADIUS, &objects, &target,
                                   &from, &camera, &health, .5));
    CHECK(health.shields < 65535 && health.shields > 0 && camera.x > 254 && camera.x < 256);

    terrain->heights[256] = terrain->heights[257] = 128;
    from = (TvFlightCamera){.x = .5, .y = 2, .z = 255.5};
    camera = (TvFlightCamera){.x = .5, .y = 2, .z = 1.5};
    health = (TvPlayerHealth){.shields = 65535};
    CHECK(tv_player_collide_world(terrain, 0, TV_PLAYER_COLLISION_RADIUS, &empty, NULL,
                                   &from, &camera, &health, 1));
    CHECK(health.shields < 65535 && camera.y >= tv_terrain_height(terrain, camera.x, camera.z) + TV_PLAYER_COLLISION_RADIUS);
    free(terrain);
    return 0;
}

static int difficulty_rules(void)
{
    TvFlightCamera player = {0};
    TvPlayerHealth health = {.shields = 65535, .difficulty = TV_DIFFICULTY_EASY};
    TvFighterShot shot = {.active = 1, .damage = 8192};
    CHECK(tv_fighter_shot_step_player(&shot, NULL, &player, &health, .01));
    CHECK(health.shields == 61438);
    health.grace = 0;
    CHECK(tv_player_collision_damage(&health, .5) && health.shields == 53245);
    for (int difficulty = TV_DIFFICULTY_NORMAL; difficulty <= TV_DIFFICULTY_TERMINAL; ++difficulty) {
        TvObject placements[] = {{.strength = 101}, {.strength = 0}, {.strength = -1}, {.strength = INT32_MAX}};
        TvObjects objects = {.objects = placements, .object_count = 4};
        tv_game_apply_difficulty(&objects, (TvDifficulty)difficulty);
        CHECK(placements[0].strength == (difficulty == TV_DIFFICULTY_HARD ? 151 :
              difficulty == TV_DIFFICULTY_TERMINAL ? 202 : 101));
        CHECK(placements[0].initial_strength == placements[0].strength
            && placements[1].strength == 0 && placements[2].strength == -1 && placements[3].strength == INT32_MAX);
        if (difficulty == TV_DIFFICULTY_EASY) continue;
        health = (TvPlayerHealth){.shields = 65535, .difficulty = (TvDifficulty)difficulty};
        shot = (TvFighterShot){.active = 1, .damage = 8192};
        CHECK(tv_fighter_shot_step_player(&shot, NULL, &player, &health, .01));
        CHECK(health.shields == 57343);
    }
    return 0;
}

int main(void)
{
    CHECK(!player_collisions());
    CHECK(!difficulty_rules());
    TvFlightCamera camera = {0};
    TvAudio audio = {0};
    TvPlayerWeapon weapon = {.ion_ammo = 2, .selected = TV_GUN_ION};
    tv_game_fire_weapon(&weapon, &camera, 0, 1, 1, 0.1, &audio);
    CHECK(weapon.ion_ammo == 1 && audio.ion == 1 && !audio.pac);
    tv_game_fire_weapon(&weapon, &camera, 0, 0, 1, 0.1, &audio);
    tv_game_fire_weapon(&weapon, &camera, 0, 1, 1, 0.1, NULL);
    CHECK(!weapon.ion_ammo && audio.ion == 1 && weapon.selected == TV_GUN_PAC);

    {
        TvTerrain *terrain = calloc(1, sizeof(*terrain));
        TvObjectDefinition def = {.logic = 1, .offset_y = 1048576,
            .motion_weapon = {.turn = 65536, .fire_interval = 32768, .shot_damage = 8192},
            .second_weapon = {0, 0, 0, 2097152}, .attack_retreat = {32, 16, 1, 0}};
        TvObject object = {.strength = 65535};
        TvObjects objects = {.objects = &object, .object_count = 1,
                             .definitions = &def, .definition_count = 1};
        TvModel model = {.scale = 1};
        TvTank tank;
        TvEnemyShots shots = {0};
        TvPlayerHealth health = {.shields = 65535};
        TvFlightCamera player = {.y = 1, .z = 1};
        CHECK(terrain && tv_tank_init(&tank, &object, &def, terrain, &model));
        CHECK(tv_game_step_fighters(NULL, &tank, &objects, terrain, &player, 0, &shots,
                                    &health, &audio, 1, NULL, NULL, 0));
        CHECK(!shots.count && tank.pose.fire_clock == 0);
        CHECK(tv_game_step_fighters(NULL, &tank, &objects, terrain, &player, 0, &shots,
                                    &health, &audio, 1, NULL, NULL, 1));
        CHECK(shots.count == 1 && shots.shots[0].active);
        object.strength = 0;
        CHECK(tv_game_step_fighters(NULL, &tank, &objects, terrain, &player, 0, &shots,
                                    &health, &audio, .5, NULL, NULL, 0));
        CHECK(shots.count == 1 && !shots.shots[0].active);
        CHECK(health.shields == 65535 - 8192 && audio.hits == 1);
        free(shots.shots);
        free(terrain);
    }

    {
        TvObjectDefinition def = {.attributes = {0, 0, 100, 6}};
        TvObject items[] = {{.strength = 0}, {.strength = 65536}, {.strength = 65536}};
        TvObjects objects = {.definitions = &def, .definition_count = 1,
                             .objects = items, .object_count = 3};
        TvWeaponTarget targets[] = {{0}, {.x = 1}, {.x = 2, .invulnerable = 1}};
        TvPickups pickups = {0};
        TvPlayerHealth health = {.shields = 123};
        TvEffects effects = {0};
        double radii[TV_PICKUP_TYPES] = {[6] = 0.2};
        double flash = 0;
        weapon = (TvPlayerWeapon){.bomb_pending = 1, .impact_count = 1};
        weapon.impacts[0] = (TvWeaponImpact){.destroyed = 1, .object_index = 0};
        CHECK(tv_game_process_impacts(&weapon, &health, &pickups, &objects, NULL, NULL,
                                      targets, radii, NULL, &camera, &effects, 0.1, &flash));
        CHECK(!weapon.bomb_pending && health.shields == 65535 && flash > 0);
        CHECK(!items[1].strength && items[2].strength == 65536);
        CHECK(pickups.count == 2 && pickups.items[0].type == 6 && pickups.items[1].type == 6);
        CHECK(effects.steps == 1 && effects.impacts == 3 && effects.destroyed == 2);
        tv_pickups_free(&pickups);
    }
    return 0;
}
