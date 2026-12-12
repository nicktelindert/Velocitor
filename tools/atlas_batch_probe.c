/* atlas_batch_probe: verify the AI batch strip layout against a per-cell
   standalone upscale on real level data (run locally with game data; the
   pipeline has none and never runs this). The strip's interiors must equal
   the standalone cells exactly — the duplicated-atlas bug made them differ.
   Usage: atlas_batch_probe [pod] [level] */
#include <SDL3/SDL_main.h>
#include "../src/TV/render/terrain_atlas.h"
#include "../src/TV/render/flight_view.h"
#include "../src/photex/render/ai_scale.h"
#include "../src/photex/world/terrain.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    const char *pod = argc > 1 ? argv[1] : "TV/CDROM.POD";
    const char *level = argc > 2 ? argv[2] : "ARTIC.LVL";
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    const int tile = TV_TILE_SIZE, pad = tv_terrain_atlas_strip_pad();
    const int stride = tv_terrain_atlas_strip_stride();
    size_t mismatches = 0, checked = 0;
    unsigned cell;
    CHECK(terrain);
    CHECK(tv_terrain_load_level(pod, level, terrain));
    printf("Level %s: %u textures\n", level, terrain->texture_count);

    /* Every cell upscales twice: alone (its own padded window, exactly what
       a standalone cell would see) and inside a full row batch. The interiors
       must match byte for byte, or the strip layout bleeds cells again. */
    {
        unsigned cells = terrain->texture_count;
        unsigned batch = (unsigned)(TV_AI_MAX_INPUT_SIDE / stride);
        if (batch < 1) batch = 1;
        printf("%u cells, %u per batch (stride %d, cap %d)\n",
               cells, batch, stride, TV_AI_MAX_INPUT_SIDE);
        for (cell = 0; cell < cells; ++cell) {
            /* Batched: this cell inside its batch strip, exactly as the atlas
               builds it (up to `batch` cells per model input). */
            unsigned first = cell - cell % batch;
            unsigned in_batch = cells - first < batch ? cells - first : batch;
            SDL_Surface *strip = tv_terrain_atlas_strip(terrain, first, in_batch, 0);
            SDL_Surface *upscaled = strip ? tv_ai_scale_level_2x(strip) : NULL;
            /* Standalone: this cell alone in its own padded window. */
            SDL_Surface *alone = tv_terrain_atlas_strip(terrain, cell, 1, 0);
            SDL_Surface *alone_upscaled = alone ? tv_ai_scale_level_2x(alone) : NULL;
            SDL_Rect strip_rect, alone_rect;
            if (!upscaled || !alone_upscaled) {
                puts("AI upscaler unavailable; nothing to compare");
                SDL_DestroySurface(upscaled);
                SDL_DestroySurface(strip);
                SDL_DestroySurface(alone_upscaled);
                SDL_DestroySurface(alone);
                return 0;
            }
            strip_rect = tv_terrain_atlas_strip_interior_upscaled(cell - first);
            alone_rect = tv_terrain_atlas_strip_interior_upscaled(0);
            for (int y = 0; y < tile * 2; ++y)
                for (int x = 0; x < tile * 2; ++x) {
                    size_t strip_at = (size_t)(strip_rect.y + y) * upscaled->pitch
                        + (size_t)(strip_rect.x + x) * 4;
                    size_t alone_at = (size_t)(alone_rect.y + y) * alone_upscaled->pitch
                        + (size_t)(alone_rect.x + x) * 4;
                    ++checked;
                    if (memcmp((char *)upscaled->pixels + strip_at,
                               (char *)alone_upscaled->pixels + alone_at, 3)) {
                        if (mismatches < 8)
                            printf("cell %u at %d,%d: strip %02x%02x%02x alone %02x%02x%02x\n",
                                   cell, x, y,
                                   ((char *)upscaled->pixels)[strip_at],
                                   ((char *)upscaled->pixels)[strip_at + 1],
                                   ((char *)upscaled->pixels)[strip_at + 2],
                                   ((char *)alone_upscaled->pixels)[alone_at],
                                   ((char *)alone_upscaled->pixels)[alone_at + 1],
                                   ((char *)alone_upscaled->pixels)[alone_at + 2]);
                        ++mismatches;
                    }
                }
            SDL_DestroySurface(upscaled);
            SDL_DestroySurface(strip);
            SDL_DestroySurface(alone_upscaled);
            SDL_DestroySurface(alone);
        }
    }
    printf("%zu pixels checked, %zu mismatches\n", checked, mismatches);
    if (mismatches) {
        fprintf(stderr, "The batch strip differs from the standalone cells\n");
        return 1;
    }
    puts("AI batch strip matches the standalone cell upscaling.");
    free(terrain);
    return 0;
}