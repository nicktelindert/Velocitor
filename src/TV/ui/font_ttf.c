/* Modern menu font: rasterizes a bundled TrueType face (Anton, an Impact
   style heavy condensed design) through FreeType into the same glyph atlas
   format the original bitmap font uses. Coverage bytes keep the palette-ramp
   ink interpretation of font_text() intact, so the menu keeps its original
   colours while the letterforms turn modern. The HUD and cockpit text are
   untouched and stay on their own fonts. */
#include "font_ttf.h"
#include "frontend_internal.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TV_FONT_DETAIL 4
#define TV_FONT_ROWS (FONT_HEIGHT * TV_FONT_DETAIL)

/* Measures how far a glyph rises above and sinks below the baseline. */
static int glyph_extent(FT_Face face, unsigned long codepoint, int *above, int *below)
{
    if (FT_Load_Char(face, codepoint, FT_LOAD_RENDER)) return 0;
    *above = face->glyph->bitmap_top;
    *below = (int)face->glyph->bitmap.rows - face->glyph->bitmap_top;
    return 1;
}

static int maximum(int a, int b) { return a > b ? a : b; }

int tv_font_ttf_load(TvFrontend *f, const char *path)
{
    FT_Library library = NULL;
    FT_Face face = NULL;
    unsigned short widths[TV_FRONT_GLYPHS];
    size_t offsets[TV_FRONT_GLYPHS];
    unsigned char *atlas = NULL;
    size_t total = 0;
    int above = 0, below = 0, cap = 0, descend = 0, baseline, size, i, ok = 0;

    if (!f || !path || FT_Init_FreeType(&library)) return 0;
    if (FT_New_Face(library, path, 0, &face)) goto done;

    /* Fit cap height plus descender into the fixed 23px logical cell so the
       menu layout metrics stay identical to the original bitmap font. */
    if (FT_Set_Pixel_Sizes(face, 0, 100)) goto done;
    if (!glyph_extent(face, 'H', &above, &below)) goto done;
    cap = maximum(cap, above);
    descend = maximum(descend, below);
    if (!glyph_extent(face, '(', &above, &below)) goto done;
    cap = maximum(cap, above);
    descend = maximum(descend, below);
    if (!glyph_extent(face, 'g', &above, &below)) goto done;
    descend = maximum(descend, below);
    if (cap < 1 || descend < 0 || cap + descend > 400) goto done;
    size = (int)((100.0 * TV_FONT_ROWS) / (cap + descend) + 0.5);
    if (size < 20 || size > 400) goto done;
    if (FT_Set_Pixel_Sizes(face, 0, size)) goto done;

    /* First pass: logical advances and exact atlas size. */
    for (i = 0; i < TV_FRONT_GLYPHS; ++i) {
        int advance, logical;
        if (FT_Load_Char(face, FONT_FIRST + i, FT_LOAD_RENDER)) goto done;
        advance = (int)((face->glyph->advance.x + 32) >> 6);
        if (advance < TV_FONT_DETAIL) advance = TV_FONT_DETAIL;
        logical = (advance + TV_FONT_DETAIL / 2) / TV_FONT_DETAIL;
        widths[i] = (unsigned short)logical;
        offsets[i] = total;
        total += (size_t)logical * TV_FONT_DETAIL * TV_FONT_ROWS;
    }

    atlas = malloc(total);
    if (!atlas) goto done;

    /* Second pass: baseline from the tallest probe, then copy coverage. */
    if (!glyph_extent(face, 'H', &above, &below)) goto done;
    baseline = above;
    if (!glyph_extent(face, '(', &above, &below)) goto done;
    baseline = maximum(baseline, above);
    below = maximum(below, below);
    if (!glyph_extent(face, 'g', &above, &below)) goto done;
    below = maximum(below, below);
    if (baseline < 1 || baseline + below > TV_FONT_ROWS) goto done;

    for (i = 0; i < TV_FRONT_GLYPHS; ++i) {
        int cell = (int)widths[i] * TV_FONT_DETAIL, x0, y0, row, col;
        if (FT_Load_Char(face, FONT_FIRST + i, FT_LOAD_RENDER)) goto done;
        memset(atlas + offsets[i], 0, (size_t)cell * TV_FONT_ROWS);
        x0 = face->glyph->bitmap_left;
        y0 = baseline - face->glyph->bitmap_top;
        for (row = 0; row < (int)face->glyph->bitmap.rows; ++row) {
            const unsigned char *source = face->glyph->bitmap.buffer
                + (size_t)row * face->glyph->bitmap.pitch;
            int y = y0 + row;
            if (y < 0 || y >= TV_FONT_ROWS) continue;
            for (col = 0; col < (int)face->glyph->bitmap.width; ++col) {
                int x = x0 + col;
                if (x < 0 || x >= cell) continue;
                atlas[offsets[i] + (size_t)y * cell + x] = source[col];
            }
        }
    }

    free(f->font_data_4x);
    f->font_data_4x = atlas;
    atlas = NULL;
    memcpy(f->glyph_width, widths, sizeof(widths));
    memcpy(f->glyph_offset_4x, offsets, sizeof(offsets));
    ok = 1;
done:
    free(atlas);
    if (face) FT_Done_Face(face);
    if (library) FT_Done_FreeType(library);
    if (!ok && f) {
        free(f->font_data_4x);
        f->font_data_4x = NULL;
    }
    return ok;
}
