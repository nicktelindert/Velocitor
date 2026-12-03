#include "game_combat.h"

#include <stdio.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

struct TvAudio { int pac, ion, rtl, missile; };
struct TvEffects { int steps, impacts, destroyed; };

void tv_audio_play_player_shot(TvAudio *audio) { ++audio->pac; }
void tv_audio_play_ion_shot(TvAudio *audio) { ++audio->ion; }
void tv_audio_play_rtl_shot(TvAudio *audio) { ++audio->rtl; }
void tv_audio_play_missile(TvAudio *audio) { ++audio->missile; }
void tv_effects_step(TvEffects *effects, double dt) { if (dt > 0) ++effects->steps; }
void tv_effects_add(TvEffects *effects, const TvWeaponImpact *impact)
{
    ++effects->impacts;
    effects->destroyed += impact->destroyed;
}

int main(void)
{
    TvFlightCamera camera = {0};
    TvAudio audio = {0};
    TvPlayerWeapon weapon = {.ion_ammo = 2, .selected = TV_GUN_ION};
    tv_game_fire_weapon(&weapon, &camera, 0, 1, 1, 0.1, &audio);
    CHECK(weapon.ion_ammo == 1 && audio.ion == 1 && !audio.pac);
    tv_game_fire_weapon(&weapon, &camera, 0, 0, 1, 0.1, &audio);
    tv_game_fire_weapon(&weapon, &camera, 0, 1, 1, 0.1, NULL);
    CHECK(!weapon.ion_ammo && audio.ion == 1 && weapon.selected == TV_GUN_PAC);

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
