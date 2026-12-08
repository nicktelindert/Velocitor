/* Development helper: render the procedural explosion frames to PNG files so
   they can be compared with the original sprites dumped by
   dump_explosions.c. Usage: preview_explosions OUTPUT_DIR */
#include "explosion_frames.h"

#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    static const char *const names[] = {"BLAST", "BIGEX", "BILLOW"};
    const char *out_dir = argc > 1 ? argv[1] : "build/explosions-procedural";
    SDL_Surface **frames = tv_explosion_frames_generate();
    if (!frames) { fprintf(stderr, "Cannot generate explosion frames\n"); return 1; }
    int ok = 1;
    for (int i = 0; i < TV_EXPLOSION_KINDS * TV_EXPLOSION_FRAMES; ++i) {
        char path[512];
        png_image image = {.version = PNG_IMAGE_VERSION,
                           .width = (png_uint_32)frames[i]->w,
                           .height = (png_uint_32)frames[i]->h,
                           .format = PNG_FORMAT_RGBA};
        snprintf(path, sizeof(path), "%s/%s%d.png", out_dir, names[i / TV_EXPLOSION_FRAMES],
                 i % TV_EXPLOSION_FRAMES + 1);
        if (!png_image_write_to_file(&image, path, 0, frames[i]->pixels, 0, NULL)) {
            fprintf(stderr, "Cannot write %s: %s\n", path, image.message);
            png_image_free(&image);
            ok = 0;
            break;
        }
        png_image_free(&image);
    }
    tv_explosion_frames_free(frames);
    return ok ? 0 : 1;
}
