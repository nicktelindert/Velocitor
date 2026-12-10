#include <SDL3/SDL_main.h>
#include "render_readback.h"
#include "../src/TV/ui/notice.c"

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(int argc, char **argv)
{
    unsigned char index[FONT_COUNT * 2], font[FONT_COUNT * FONT_HEIGHT], palette[768];
    Glyph glyphs[FONT_COUNT];
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    TvNotice notice = {0};
    unsigned char pixel[4];
    size_t i;
    memset(font, 0, sizeof(font));
    for (i = 0; i < FONT_COUNT; ++i) {
        index[2 * i] = '1';
        index[2 * i + 1] = '\n';
        font[i * FONT_HEIGHT + 10] = 80;
    }
    for (i = 0; i < 256; ++i) {
        palette[3 * i] = (unsigned char)i;
        palette[3 * i + 1] = (unsigned char)(i + 1);
        palette[3 * i + 2] = (unsigned char)(i + 2);
    }
    CHECK(parse_font(index, sizeof(index), sizeof(font), glyphs));
    CHECK(glyphs[94].offset == 94 * FONT_HEIGHT);
    CHECK(!parse_font(index, sizeof(index) - 2, sizeof(font), glyphs));
    CHECK(!parse_font(index, sizeof(index), sizeof(font) - 1, glyphs));
    index[0] = '-';
    CHECK(!parse_font(index, sizeof(index), sizeof(font), glyphs));
    index[0] = '1';
    CHECK(parse_font(index, sizeof(index), sizeof(font), glyphs));
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    surface = SDL_CreateSurface(320, 200, SDL_PIXELFORMAT_RGBA32);
    CHECK(surface != NULL);
    renderer = SDL_CreateSoftwareRenderer(surface);
    CHECK(renderer != NULL);
    notice.target = make_message(renderer, "Target Destroyed", glyphs, font, palette, &notice.target_width);
    notice.checkpoint = make_message(renderer, "Checkpoint", glyphs, font, palette, &notice.checkpoint_width);
    CHECK(notice.target && notice.checkpoint);
    CHECK(notice.target_width == 16 && notice.checkpoint_width == 10);
    /* The stretch presentation keeps the banner placement the pixel checks
       below expect on this 320x200 target. */
    notice.ui_stretch = 1;
    CHECK(SDL_SetRenderDrawColor(renderer, 100, 110, 120, 255));
    CHECK(SDL_RenderClear(renderer));
    CHECK(tv_notice_draw(&notice, renderer, TV_ROUTE_TARGET_DESTROYED));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){167, 60, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 10 && pixel[1] == 11 && pixel[2] == 12);
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){168, 59, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0);
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){152, 50, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 100 && pixel[1] == 110 && pixel[2] == 120);
    CHECK(tv_notice_draw(&notice, renderer, TV_ROUTE_NO_NOTICE));
    CHECK(SDL_SetRenderDrawColor(renderer, 100, 110, 120, 255));
    CHECK(SDL_RenderClear(renderer));
    CHECK(tv_notice_draw(&notice, renderer, TV_ROUTE_CHECKPOINT));
    CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){164, 60, 1, 1}, pixel, 4));
    CHECK(pixel[0] == 10 && pixel[1] == 11 && pixel[2] == 12);
    SDL_DestroyTexture(notice.target);
    SDL_DestroyTexture(notice.checkpoint);
    if (argc > 1 && strcmp(argv[1], "--real-data") == 0) {
        TvNotice *real = tv_notice_load("TV/STARTUP.POD", renderer);
        TvPod pod = {0};
        const TvPodEntry *entry;
        unsigned char real_palette[768];
        CHECK(real != NULL && real->target_width == 194 && real->checkpoint_width == 121);
        CHECK(real->complete && real->complete_width > 100 && real->complete_width < 320);
        CHECK(real->boss && real->boss_ahead);
        /* The stretch presentation keeps the banner placement the pixel
           checks below expect on this 320x200 target. */
        tv_notice_set_ui_stretch(real, 1);
        CHECK(tv_notice_draw(real, renderer, TV_ROUTE_BOSS_DESTROYED));
        CHECK(tv_notice_draw(real, renderer, TV_ROUTE_BOSS_AHEAD));
        CHECK(tv_notice_draw(real, renderer, TV_ROUTE_MISSION_COMPLETE));
        for (int message = TV_ROUTE_RTL; message <= TV_ROUTE_DAM; ++message)
            CHECK(tv_notice_draw(real, renderer, (TvRouteNotice)message));
        CHECK(tv_pod_read("TV/STARTUP.POD", &pod));
        entry = tv_pod_find(&pod, "ART\\VGA.ACT");
        CHECK(entry && tv_pod_read_entry("TV/STARTUP.POD", entry, real_palette, sizeof(real_palette)));
        CHECK(SDL_SetRenderDrawColor(renderer, 255, 0, 255, 255));
        CHECK(SDL_RenderClear(renderer));
        CHECK(tv_notice_draw(real, renderer, TV_ROUTE_TARGET_DESTROYED));
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){65, 50, 1, 1}, pixel, 4));
        CHECK(pixel[0] == real_palette[3] && pixel[1] == real_palette[4] && pixel[2] == real_palette[5]);
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){64, 49, 1, 1}, pixel, 4));
        CHECK(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0);
        CHECK(tv_render_read_rgba(renderer, &(SDL_Rect){10, 50, 1, 1}, pixel, 4));
        CHECK(pixel[0] == 255 && pixel[1] == 0 && pixel[2] == 255);
        tv_pod_free(&pod);
        tv_notice_free(real);
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    SDL_Quit();
    return 0;
}
