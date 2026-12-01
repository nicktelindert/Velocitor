#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double seconds(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time)) { perror("clock_gettime"); exit(1); }
    return time.tv_sec + time.tv_nsec / 1e9;
}

static uint64_t card_memory(const char *path)
{
    uint64_t bytes;
    FILE *file = fopen(path, "r");
    if (!file) { perror(path); exit(1); }
    if (fscanf(file, "%" SCNu64, &bytes) != 1) {
        fprintf(stderr, "Cannot read GPU memory counter %s\n", path); fclose(file); exit(1);
    }
    fclose(file);
    return bytes;
}

static uint64_t client_memory(pid_t pid, int *available)
{
    char path[128], line[256];
    struct dirent *entry;
    uint64_t maximum = 0;
    snprintf(path, sizeof(path), "/proc/%ld/fdinfo", (long)pid);
    DIR *directory = opendir(path);
    if (!directory) return 0;
    while ((entry = readdir(directory))) {
        FILE *file;
        uint64_t bytes;
        char unit[8];
        snprintf(path, sizeof(path), "/proc/%ld/fdinfo/%.16s", (long)pid, entry->d_name);
        file = fopen(path, "r");
        if (!file) continue;
        while (fgets(line, sizeof(line), file)) {
            if (sscanf(line, "drm-memory-vram: %" SCNu64 " %7s", &bytes, unit) == 2) {
                if (!strcmp(unit, "KiB")) bytes *= 1024;
                else if (strcmp(unit, "B")) continue;
                if (bytes > maximum) maximum = bytes;
                *available = 1;
            }
        }
        fclose(file);
    }
    closedir(directory);
    return maximum;
}

int main(int argc, char **argv)
{
    pid_t pid, result;
    int status = 0, available = 0;
    uint64_t baseline, peak, client_peak = 0;
    double start;
    struct timespec delay = {.tv_nsec = 5000000};
    FILE *output;
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <metrics.csv> <GPU-vram-used-counter> <command> [arguments...]\n", argv[0]);
        return 1;
    }
    output = fopen(argv[1], "wb");
    if (!output) { perror(argv[1]); return 1; }
    baseline = peak = card_memory(argv[2]);
    start = seconds();
    pid = fork();
    if (pid < 0) { perror("fork"); fclose(output); return 1; }
    if (!pid) {
        fclose(output);
        execvp(argv[3], argv + 3);
        perror(argv[3]); _exit(127);
    }
    do {
        uint64_t used = card_memory(argv[2]), client = client_memory(pid, &available);
        if (used > peak) peak = used;
        if (client > client_peak) client_peak = client;
        do result = waitpid(pid, &status, WNOHANG); while (result < 0 && errno == EINTR);
        if (result < 0) { perror("waitpid"); fclose(output); return 1; }
        if (!result) nanosleep(&delay, NULL);
    } while (!result);
    int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    int ok = fprintf(output, "elapsed_seconds,exit_code,client_vram_available,largest_client_peak_bytes,"
                    "device_baseline_bytes,device_peak_bytes,device_peak_delta_bytes\n"
                    "%.6f,%d,%d,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
                    seconds() - start, exit_code, available, client_peak, baseline, peak, peak - baseline) > 0;
    if (fclose(output)) ok = 0;
    if (!ok) { fprintf(stderr, "Cannot save AI profiling metrics\n"); return 1; }
    return exit_code;
}
