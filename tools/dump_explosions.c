/* Development helper: dump the original explosion frames from STARTUP.POD as
   PNG files so the procedural replacements can be compared against the
   original art. Usage: dump_explosions STARTUP.POD VGA.ACT OUTPUT_DIR */
#include "tv_data.h"

#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int dump(const char *pod_path, const TvPod *pod, const TvPodEntry *entry,
                const unsigned char *palette, const char *out_dir, const char *name)
{
    unsigned char pixels[4096], rgba[4096 * 4];
    char path[512];
    png_image image = {.version = PNG_IMAGE_VERSION, .width = 64, .height = 64,
                       .format = PNG_FORMAT_RGBA};
    if (!tv_pod_read_entry(pod_path, entry, pixels, sizeof(pixels))) return 0;
    for (size_t i = 0; i < sizeof(pixels); ++i) {
        unsigned char index = pixels[i];
        rgba[i * 4] = palette[index * 3];
        rgba[i * 4 + 1] = palette[index * 3 + 1];
        rgba[i * 4 + 2] = palette[index * 3 + 2];
        rgba[i * 4 + 3] = index ? 255 : 0;
    }
    snprintf(path, sizeof(path), "%s/%s.png", out_dir, name);
    if (!png_image_write_to_file(&image, path, 0, rgba, 0, NULL)) {
        fprintf(stderr, "Cannot write %s: %s\n", path, image.message);
        png_image_free(&image);
        return 0;
    }
    png_image_free(&image);
    return 1;
}

int main(int argc, char **argv)
{
    static const char *const names[] = {"BLAST", "BIGEX", "BILLOW"};
    const char *pod_path = argc > 1 ? argv[1] : "TV/STARTUP.POD";
    const char *out_dir = argc > 2 ? argv[2] : "build/explosions";
    TvPod pod = {0};
    unsigned char palette[768];
    const TvPodEntry *entry;
    int ok = 1;
    if (!tv_pod_read(pod_path, &pod)) return 1;
    entry = tv_pod_find(&pod, "ART\\VGA.ACT");
    if (!entry || !tv_pod_read_entry(pod_path, entry, palette, sizeof(palette))) {
        fprintf(stderr, "Cannot read VGA.ACT\n"); tv_pod_free(&pod); return 1;
    }
    for (int kind = 0; kind < 3; ++kind) for (int i = 0; i < 16; ++i) {
        char name[33], file[33];
        snprintf(name, sizeof(name), "ART\\%s%d.RAW", names[kind], i + 1);
        entry = tv_pod_find(&pod, name);
        if (!entry) { fprintf(stderr, "Missing %s\n", name); ok = 0; continue; }
        snprintf(file, sizeof(file), "%s%d", names[kind], i + 1);
        if (!dump(pod_path, &pod, entry, palette, out_dir, file)) ok = 0;
    }
    tv_pod_free(&pod);
    return ok ? 0 : 1;
}
