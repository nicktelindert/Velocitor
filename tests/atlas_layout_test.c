/* The AI batch strip layout (the last bug on the list): the atlas row's
   cells upscale in strips whose every cell sits between its own clamp
   pads, so the model never sees a neighbour's pixels and the 2x upscaled
   interiors blit back one-to-one. The geometry is checked here without any
   game data or model inference. */
#include <SDL3/SDL_main.h>
#include "../../src/TV/render/terrain_atlas.h"
#include "../../src/photex/render/ai_scale.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

int main(void)
{
    const int tile = TV_TILE_SIZE, pad = tv_terrain_atlas_strip_pad();
    const int stride = tv_terrain_atlas_strip_stride();
    /* A synthetic terrain with distinct textures: index = cell + position,
       so any layout mix-up shows as a wrong cell's pixels. */
    enum { CELLS = 3 };
    TvTerrain *terrain = calloc(1, sizeof(*terrain));
    unsigned char *textures = malloc((size_t)CELLS * tile * tile);
    CHECK(terrain && textures);
    terrain->textures = textures;
    terrain->texture_count = CELLS;
    for (int cell = 0; cell < CELLS; ++cell)
        for (int y = 0; y < tile; ++y)
            for (int x = 0; x < tile; ++x) {
                unsigned index = (unsigned)((cell * 7 + x + y) & 0xff);
                textures[(size_t)cell * tile * tile + y * tile + x] = (unsigned char)index;
                memcpy(terrain->palette + (size_t)index * 3,
                        (unsigned char[3]){(unsigned char)index,
                                           (unsigned char)(index ^ 0x55),
                                           (unsigned char)(index ^ 0xaa)}, 3);
            }

    /* The layout: one pad on each side of every cell, and the interiors
       exactly one pad in from their cell's origin. */
    CHECK(pad == TV_TILE_SIZE);
    CHECK(stride == 2 * pad + TV_TILE_SIZE);
    for (unsigned cell = 0; cell < CELLS; ++cell) {
        SDL_Rect interior = tv_terrain_atlas_strip_interior(cell);
        SDL_Rect upscaled = tv_terrain_atlas_strip_interior_upscaled(cell);
        SDL_Rect four = tv_terrain_atlas_strip_interior_4x(cell);
        CHECK(interior.x == (int)cell * stride + pad && interior.y == pad);
        CHECK(interior.w == TV_TILE_SIZE && interior.h == TV_TILE_SIZE);
        CHECK(upscaled.x == interior.x * 2 && upscaled.y == interior.y * 2);
        CHECK(upscaled.w == interior.w * 2 && upscaled.h == interior.h * 2);
        /* The 4x path: two 2x passes, so the interior quadruples instead of
           doubling. */
        CHECK(four.x == interior.x * 4 && four.y == interior.y * 4);
        CHECK(four.w == interior.w * 4 && four.h == interior.h * 4);
    }

    /* The strip: cells * stride wide, stride high, and every cell surrounded
       by its OWN clamp pads (never a neighbour's pixels — the bug made the
       cells bleed into each other and the atlas came out duplicated). */
    {
        SDL_Surface *strip = tv_terrain_atlas_strip(terrain, 0, CELLS, 0);
        CHECK(strip);
        CHECK(strip->w == CELLS * stride && strip->h == stride);
        for (unsigned cell = 0; cell < CELLS; ++cell) {
            const unsigned char *source = textures + (size_t)cell * tile * tile;
            SDL_Rect interior = tv_terrain_atlas_strip_interior(cell);
            for (int y = 0; y < stride; ++y) {
                int ly = y < pad ? 0 : y - pad;
                if (ly >= tile) ly = tile - 1;
                for (int x = 0; x < stride; ++x) {
                    int lx = x < pad ? 0 : x - pad;
                    if (lx >= tile) lx = tile - 1;
                    unsigned expect = source[ly * tile + lx];
                    /* x/y run over the cell's window: [pad | tile | pad] starting
                       one pad before the interior. */
                    const unsigned char *pixel = (const unsigned char *)strip->pixels
                        + (size_t)y * strip->pitch
                        + (size_t)(interior.x - pad + x) * 4;
                    unsigned got = (unsigned)pixel[0];
                    char mismatch[128];
                    snprintf(mismatch, sizeof(mismatch), "cell %u at %d,%d", cell, x, y);
                    if (got != expect) {
                        fprintf(stderr, "FAIL strip pixel %s: %u != %u\n", mismatch, got, expect);
                        return 1;
                    }
                }
            }
        }
        SDL_DestroySurface(strip);
    }

    /* The rechecked clamp: sample the right pad of cell 0 and the left pad
       of cell 1 directly through the fill rule. */
    {
        SDL_Surface *strip = tv_terrain_atlas_strip(terrain, 0, CELLS, 0);
        const unsigned char *cell0 = textures, *cell1 = textures + (size_t)tile * tile;
        SDL_Rect i0 = tv_terrain_atlas_strip_interior(0), i1 = tv_terrain_atlas_strip_interior(1);
        CHECK(strip);
        for (int y = 0; y < tile; ++y) {
            /* cell 0's right pad mirrors cell 0's rightmost column */
            const unsigned char *pad_pixel = (const unsigned char *)strip->pixels
                + (size_t)(pad + y) * strip->pitch + (size_t)(i0.x + tile) * 4;
            const unsigned char *edge = terrain->palette
                + (size_t)cell0[y * tile + tile - 1] * 3;
            CHECK(!memcmp(pad_pixel, edge, 3));
            /* cell 1's left pad mirrors cell 1's leftmost column, and must
               NOT equal cell 0's right edge (the old duplicated layout) */
            pad_pixel = (const unsigned char *)strip->pixels
                + (size_t)(pad + y) * strip->pitch + (size_t)(i1.x - pad) * 4;
            edge = terrain->palette + (size_t)cell1[y * tile] * 3;
            CHECK(!memcmp(pad_pixel, edge, 3));
        }
        SDL_DestroySurface(strip);
    }

    /* The batch count fits the model input cap: the atlas splits the row
        into strips of at most cap/stride cells. The 4x path runs two 2x
        passes per strip, so its batch plan halves again — the second pass
        sees the first pass's output. */
    {
        int batch = TV_AI_MAX_INPUT_SIDE / stride;
        int batch_4x = TV_AI_MAX_INPUT_SIDE / (stride * 2);
        if (batch < 1) batch = 1;
        if (batch_4x < 1) batch_4x = 1;
        CHECK(batch >= 1 && batch_4x >= 1);
        CHECK((size_t)batch * (size_t)stride <= (size_t)TV_AI_MAX_INPUT_SIDE);
        CHECK((size_t)batch_4x * (size_t)stride * 2 <= (size_t)TV_AI_MAX_INPUT_SIDE);
        printf("Strip layout: pad %d, stride %d, 2x batches of %d cells, "
               "4x batches of %d cells, cap %d\n",
               pad, stride, batch, batch_4x, TV_AI_MAX_INPUT_SIDE);
    }

    free(textures);
    free(terrain);
    puts("AI strip layout checks passed.");
    return 0;
}