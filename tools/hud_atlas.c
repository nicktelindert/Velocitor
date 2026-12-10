/* hud_atlas: generates assets/hud/atlas.png, the texture atlas for the
   widescreen HUD. The radar ring is drawn in the status bar's own style:
   the dark segmented metal panels with the seams, the bevel highlights and
   the rivets, the light from the top left, and a transparent dial interior.
   Anti-aliased by pixel coverage. Regenerate with: hud_atlas [atlas.png] */
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define SIZE 256
#define OUTER (SIZE / 2.0 - 2)
#define INNER (OUTER - 30)
#define SEGMENTS 8

static int write_png(const char *path, const unsigned char *rgba)
{
    FILE *file = fopen(path, "wb");
    png_structp png;
    png_infop info;
    int ok = 0;
    if (!file) return 0;
    png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info || setjmp(png_jmpbuf(png))) goto done;
    png_init_io(png, file);
    png_set_IHDR(png, info, SIZE, SIZE, 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    for (int y = 0; y < SIZE; ++y) png_write_row(png, rgba + (size_t)y * SIZE * 4);
    png_write_end(png, info);
    ok = 1;
done:
    if (png) png_destroy_write_struct(&png, info ? &info : NULL);
    fclose(file);
    return ok;
}

int main(int argc, char **argv)
{
    static unsigned char rgba[SIZE * SIZE * 4];
    const char *path = argc > 1 ? argv[1] : "assets/hud/atlas.png";
    const double step = 2 * 3.141592653589793 / SEGMENTS;
    const double ring_mid = (INNER + OUTER) / 2;
    int x, y;
    for (y = 0; y < SIZE; ++y) for (x = 0; x < SIZE; ++x) {
        double dx = x + .5 - SIZE / 2.0, dy = y + .5 - SIZE / 2.0;
        double distance = sqrt(dx * dx + dy * dy);
        /* The pixel coverage of the ring band [INNER, OUTER]: anti-aliased
           edges on both sides of the band. */
        double coverage = fmin(OUTER - distance, distance - INNER);
        unsigned char *px = rgba + ((size_t)y * SIZE + x) * 4;
        double shade, angle, local;
        if (coverage <= -.5) continue;
        angle = atan2(dy, dx);
        /* The dark metallic base with the light from the top left. */
        shade = 100 - 35 * (dx + dy) / (distance ? distance : 1) * .7071;
        local = remainder(angle, step);
        if (fabs(local) > step / 2 - .045)
            shade -= 50;                       /* the dark seam between the panels */
        else if (local < -step / 2 + .1)
            shade += 26;                       /* the bevel at the panel's leading edge */
        else if (fabs(local) < .028
                 && fabs(distance - ring_mid) < 3)
            shade += 48;                       /* the rivet at the panel's centre */
        /* The lit outer rim and the recessed inner rim. */
        if (distance > OUTER - 3.5) shade += 32;
        if (distance < INNER + 3.5) shade -= 32;
        px[0] = px[1] = px[2] = (unsigned char)fmax(0, fmin(255, shade));
        px[3] = (unsigned char)(255 * fmax(0, fmin(1, coverage + .5)));
    }
    if (!write_png(path, rgba)) {
        fprintf(stderr, "Cannot write %s\n", path);
        return 1;
    }
    printf("Wrote %s (%dx%d radar ring)\n", path, SIZE, SIZE);
    return 0;
}
