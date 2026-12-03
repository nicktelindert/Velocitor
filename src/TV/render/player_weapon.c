#include "player_weapon.h"
#include "game_combat.h"

#include <math.h>

int tv_draw_player_projectiles(SDL_Renderer *renderer, TvModelScene *models,
                               const TvTerrain *terrain, const TvFlightCamera *view,
                               const TvPlayerWeapon *weapon)
{
    size_t i;
    for (i = 0; i < TV_PLAYER_SHOT_LIMIT; ++i) {
        const TvPlayerShot *p = &weapon->shots[i];
        size_t model;
        if (!p->active) continue;
        model = p->ion ? TV_PROJECTILE_ION : p->gun == TV_GUN_RTL ? TV_PROJECTILE_RTL
              : p->gun >= TV_GUN_MAM && p->gun <= TV_GUN_SWT ? TV_PROJECTILE_MISSILE : TV_PROJECTILE_PAC;
        if (!tv_model_scene_draw_projectile(models, renderer, terrain, view, model, p->x, p->y, p->z,
                                             p->ion ? view->yaw : p->yaw, p->ion ? view->pitch : p->pitch,
                                             p->ion ? 0 : p->roll))
            return 0;
    }
    return 1;
}

int tv_draw_player_sight(SDL_Renderer *renderer, const TvFlightCamera *player,
                         const TvFlightCamera *eye, const TvModel *sight,
                         const unsigned char palette[768], int sight_enabled, double time)
{
    TvFlightCamera view = *eye;
    double cy = cos(player->yaw), sy = sin(player->yaw);
    double cp = cos(player->pitch), sp = sin(player->pitch);
    double cr = cos(player->roll), sr = sin(player->roll);
    size_t i, k;
    if (!sight_enabled) return 1;
    {
        unsigned phase = ((unsigned)(time * 20.0) + 20) % 62;
        unsigned index = 32 + (phase <= 31 ? phase : 62 - phase);
        SDL_Color color = {palette[index * 3], palette[index * 3 + 1], palette[index * 3 + 2], 255};
        for (i = 0; i < sight->face_count; ++i) {
            const TvModelFace *face = &sight->faces[i];
            TvFlightVertex points[8];
            for (k = 0; k < face->corner_count; ++k) {
                const TvModelVertex *v = &sight->vertices[face->corners[k].vertex];
                double x = (double)v->x / sight->scale / 16.0;
                double y = (double)v->y / sight->scale / 16.0;
                double z = (double)v->z / sight->scale / 16.0;
                double rx = x * cr - y * sr, ry = x * sr + y * cr;
                double py = ry * cp + z * sp, pz = z * cp - ry * sp;
                points[k] = (TvFlightVertex){player->x + rx * cy + pz * sy,
                    player->y + py, player->z - rx * sy + pz * cy, 0, 0};
            }
            if (!tv_flight_polygon(renderer, NULL, &view, points, face->corner_count, color))
                return 0;
        }
    }
    return 1;
}

int tv_draw_player_weapon(SDL_Renderer *renderer, TvModelScene *models, const TvTerrain *terrain,
                          const TvFlightCamera *player, int third_person,
                          const TvPlayerWeapon *weapon, const TvModel *sight,
                          const unsigned char palette[768], int sight_enabled, double time)
{
    TvFlightCamera view = third_person ? tv_flight_chase_camera(player) : *player;
    return tv_draw_player_projectiles(renderer, models, terrain, &view, weapon)
        && tv_draw_player_sight(renderer, player, &view, sight, palette, sight_enabled, time);
}
