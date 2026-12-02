#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int main(int argc, char **argv)
{
    const char *input = NULL, *output = NULL, *model = NULL, *scale = NULL, *model_scale = NULL;
    const char *mode = getenv("TV_AI_FIXTURE_MODE");
    png_image image = {.version = PNG_IMAGE_VERSION};
    for (int i = 1; i + 1 < argc; ++i) {
        if (!strcmp(argv[i], "-i")) input = argv[++i];
        else if (!strcmp(argv[i], "-o")) output = argv[++i];
        else if (!strcmp(argv[i], "-n")) model = argv[++i];
        else if (!strcmp(argv[i], "-s")) scale = argv[++i];
        else if (!strcmp(argv[i], "-z")) model_scale = argv[++i];
    }
    if (!input || !output || !mode) { fprintf(stderr, "Missing AI failure fixture arguments\n"); return 1; }
    if (!model || strcmp(model, "clearreality-v1") || !scale || strcmp(scale, "4")
        || !model_scale || strcmp(model_scale, "4")) {
        fprintf(stderr, "Incorrect ClearReality runtime arguments\n"); return 1;
    }
    if (!strcmp(mode, "exit")) return 42;
    if (!strcmp(mode, "wait")) {
        const char *path = getenv("TV_AI_FIXTURE_STARTED");
        FILE *marker = path ? fopen(path, "wb") : NULL;
        if (!marker) { fprintf(stderr, "Cannot create inference-start marker\n"); return 1; }
        if (fputs("started\n", marker) < 0 || fclose(marker)) return 1;
        struct timespec delay = {.tv_sec = 10};
        nanosleep(&delay, NULL);
    }
    if (!png_image_begin_read_from_file(&image, input)) { fprintf(stderr, "%s\n", image.message); return 1; }
    unsigned width = image.width * 4, height = image.height * 4;
    png_image_free(&image);
    if (!strcmp(mode, "dimensions")) ++width;
    unsigned char *pixels = calloc((size_t)width * height, 4);
    if (!pixels) { fprintf(stderr, "Cannot allocate failure fixture\n"); return 1; }
    image = (png_image){.version = PNG_IMAGE_VERSION, .width = width, .height = height, .format = PNG_FORMAT_RGBA};
    int ok = png_image_write_to_file(&image, output, 0, pixels, 0, NULL);
    if (!ok) fprintf(stderr, "%s\n", image.message);
    png_image_free(&image); free(pixels);
    return ok ? 0 : 1;
}
