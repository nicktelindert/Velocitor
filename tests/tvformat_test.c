#include "tv_data.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static int test_vox(void)
{
    TvVox vox = {0};

    CHECK(tv_vox_read("TV/GEIGER.VOX", &vox));
    CHECK(vox.entry_count == 1);
    CHECK(strcmp(vox.title, "Hidden Mission") == 0);
    CHECK(vox.entries[0].episode == 0);
    CHECK(vox.entries[0].sector == 0);
    CHECK(strcmp(vox.entries[0].level_name, "geiger.lvl") == 0);
    tv_vox_free(&vox);

    CHECK(tv_vox_read("TV/SHARE.VOX", &vox));
    CHECK(vox.entry_count == 9);
    CHECK(strcmp(vox.title, "Episode One: Tactical Strike") == 0);
    CHECK(vox.entries[8].episode == 3);
    CHECK(vox.entries[8].sector == 3);
    CHECK(strcmp(vox.entries[8].level_name, "alien6.lvl") == 0);
    tv_vox_free(&vox);
    return 0;
}

static int test_pod(void)
{
    TvPod pod = {0};

    CHECK(tv_pod_read("TV/CDROM.POD", &pod));
    CHECK(pod.entry_count == 2349);
    CHECK(strcmp(pod.entries[0].left.name, "ART\\1.RAW") == 0);
    CHECK(strcmp(pod.entries[0].right.name, "BUGHUNT.ACT") == 0);
    tv_pod_free(&pod);

    CHECK(tv_pod_read("TV/STARTUP.POD", &pod));
    CHECK(pod.entry_count == 340);
    CHECK(strcmp(pod.entries[0].left.name, "ART\\ALSHPTXT.RAW") == 0);
    tv_pod_free(&pod);
    return 0;
}

int main(void)
{
    if (test_vox() != 0) {
        return 1;
    }
    if (test_pod() != 0) {
        return 1;
    }
    puts("PASS");
    return 0;
}
