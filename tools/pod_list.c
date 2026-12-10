/* Diagnostic: list every entry of a POD archive with its size, so the
   available original resources (fonts, frames, artwork) can be inventoried.
   Usage: pod_list [pod ...] */
#include "tv_data.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        TvPod pod = {0};
        if (!tv_pod_read(argv[i], &pod)) { fprintf(stderr, "Cannot open %s\n", argv[i]); return 1; }
        printf("%s: %zu entries\n", argv[i], pod.entry_count);
        for (size_t e = 0; e < pod.entry_count; ++e)
            printf("  %-28s %8u\n", pod.entries[e].name, (unsigned)pod.entries[e].size);
        tv_pod_free(&pod);
    }
    return 0;
}
