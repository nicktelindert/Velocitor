#include "texture.h"
#include "gpu_scene.h"

#include <vulkan/vulkan.h>
#include <png.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct TexturePair {
    SDL_Texture *original, *enhanced;
    struct TexturePair *next;
} TexturePair;

static struct {
    char *directory, *runtime, *models;
    int enhanced, authorized, ready, blocked;
    uint64_t model_hash;
    size_t completed;
    TvTextureProgress progress;
    void *context;
    TexturePair *pairs;
} state;

static uint64_t pixel_hash(const void *data, size_t size)
{
    const unsigned char *bytes = data;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash;
}

static char *join_path(const char *directory, const char *name)
{
    size_t size = strlen(directory) + strlen(name) + 2;
    char *path = malloc(size);
    if (path) snprintf(path, size, "%s/%s", directory, name);
    else fprintf(stderr, "Cannot allocate AI texture path\n");
    return path;
}

static int write_atomic(const char *path, const void *header, size_t header_size,
                         const void *source, size_t source_size, const void *pixels, size_t size)
{
    char *temporary = malloc(strlen(path) + sizeof(".XXXXXX"));
    FILE *file;
    int fd, ok;
    if (!temporary) { fprintf(stderr, "Cannot allocate AI cache filename\n"); return 0; }
    sprintf(temporary, "%s.XXXXXX", path);
    fd = mkstemp(temporary);
    file = fd >= 0 ? fdopen(fd, "wb") : NULL;
    if (!file) {
        fprintf(stderr, "Cannot create AI texture cache %s: %s\n", path, strerror(errno));
        if (fd >= 0) { close(fd); unlink(temporary); }
        free(temporary); return 0;
    }
    ok = fwrite(header, 1, header_size, file) == header_size
        && (!source_size || fwrite(source, 1, source_size, file) == source_size)
        && (!size || fwrite(pixels, 1, size, file) == size);
    if (fclose(file)) ok = 0;
    if (ok && rename(temporary, path)) ok = 0;
    if (!ok) {
        fprintf(stderr, "Cannot save AI texture cache %s: %s\n", path, strerror(errno));
        unlink(temporary);
    }
    free(temporary);
    return ok;
}

static int save_setting(const char *name, const char *value)
{
    char *path = join_path(state.directory, name);
    int ok = path && write_atomic(path, value, strlen(value), NULL, 0, NULL, 0);
    free(path);
    return ok;
}

static int read_setting(const char *name, int *enabled)
{
    char option[32], *path = join_path(state.directory, name);
    FILE *file;
    int ok = 1;
    if (!path) return 0;
    file = fopen(path, "rb");
    if (file) {
        ok = fgets(option, sizeof(option), file)
            && (!strcmp(option, "original\n") || !strcmp(option, "ai-clearreality\n")
                || !strcmp(option, "ai-x4plus\n"))
            && fgetc(file) == EOF && !ferror(file);
        if (ok) *enabled = strcmp(option, "original\n") != 0;
        else fprintf(stderr, "Invalid AI texture setting %s\n", path);
        fclose(file);
    } else if (errno != ENOENT) {
        fprintf(stderr, "Cannot read AI texture setting %s: %s\n", path, strerror(errno)); ok = 0;
    }
    free(path);
    return ok;
}

int tv_texture_init(const char *directory)
{
    const char *runtime = getenv("TV_AI_RUNTIME"), *models = getenv("TV_AI_MODELS");
    if (state.directory || !directory || !*directory) {
        fprintf(stderr, "Invalid AI texture initialization\n"); return 0;
    }
    if (mkdir(directory, 0700) && errno != EEXIST) {
        fprintf(stderr, "Cannot create AI cache directory %s: %s\n", directory, strerror(errno)); return 0;
    }
    state.directory = SDL_strdup(directory);
    state.runtime = runtime ? SDL_strdup(runtime) : join_path(directory, "ai-clearreality/upscayl-bin");
    state.models = models ? SDL_strdup(models) : join_path(directory, "ai-clearreality/models");
    if (!state.directory || !state.runtime || !state.models
        || !read_setting("textures-ai.cfg", &state.enhanced)
        || !read_setting("ai-consent.cfg", &state.authorized)) {
        fprintf(stderr, "Cannot initialize AI texture configuration\n");
        tv_texture_shutdown(); return 0;
    }
    return 1;
}

int tv_texture_enabled(void) { return state.ready && state.enhanced && !state.blocked; }
int tv_texture_available(void) { return state.ready && !state.blocked; }

int tv_texture_disable_enhanced(const char *reason)
{
    fprintf(stderr, "Enhanced textures unavailable: %s\n", reason);
    state.enhanced = 0;
    if (state.blocked) return 1;
    state.blocked = 1;
    while (state.pairs) {
        TexturePair *next = state.pairs->next;
        SDL_DestroyTexture(state.pairs->enhanced);
        free(state.pairs);
        state.pairs = next;
    }
    SDL_PumpEvents();
    if (SDL_HasEvent(SDL_EVENT_QUIT)) return 0;
    return SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Enhanced textures unavailable",
        "Could not load enhanced textures. Original textures will be used.\n"
        "Check the application log and ai-inference.log for details. The next launch will retry.", NULL);
}

static int hash_file(const char *path, uint64_t *hash)
{
    unsigned char buffer[8192];
    size_t count, total = 0;
    FILE *file = fopen(path, "rb");
    if (!file) { fprintf(stderr, "Cannot open AI runtime/model %s: %s\n", path, strerror(errno)); return 0; }
    while ((count = fread(buffer, 1, sizeof(buffer), file))) {
        for (size_t i = 0; i < count; ++i) *hash = (*hash ^ buffer[i]) * UINT64_C(1099511628211);
        total += count;
    }
    int ok = total && !ferror(file);
    fclose(file);
    if (!ok) fprintf(stderr, "Cannot hash AI runtime/model %s\n", path);
    return ok;
}

static int runtime_check(void)
{
    char *bin = join_path(state.models, "clearreality-v1.bin");
    char *param = join_path(state.models, "clearreality-v1.param");
    uint64_t hash = UINT64_C(14695981039346656037);
    int ok = bin && param && !access(state.runtime, X_OK)
        && hash_file(state.runtime, &hash) && hash_file(bin, &hash) && hash_file(param, &hash);
    if (!ok) fprintf(stderr, "AI runtime/models unavailable. Install ClearRealityV1 and Upscayl; see README.\n");
    free(bin); free(param);
    if (ok) state.model_hash = hash;
    return ok;
}

static int device_check(void)
{
    VkInstance instance = VK_NULL_HANDLE;
    VkApplicationInfo application = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "Velocitor AI check", .apiVersion = VK_API_VERSION_1_1};
    VkInstanceCreateInfo create = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &application};
    VkPhysicalDevice *devices = NULL;
    uint32_t count = 0;
    int ok = 0;
    if (vkCreateInstance(&create, NULL, &instance) != VK_SUCCESS
        || vkEnumeratePhysicalDevices(instance, &count, NULL) != VK_SUCCESS || !count) goto done;
    devices = calloc(count, sizeof(*devices));
    if (!devices || vkEnumeratePhysicalDevices(instance, &count, devices) != VK_SUCCESS) goto done;
    /* The CLI receives -g 0 explicitly, so inspect that same Vulkan device. */
    VkPhysicalDeviceProperties properties;
    VkPhysicalDeviceMemoryProperties memory;
    vkGetPhysicalDeviceProperties(devices[0], &properties);
    vkGetPhysicalDeviceMemoryProperties(devices[0], &memory);
    uint64_t largest = 0;
    for (uint32_t i = 0; i < memory.memoryHeapCount; ++i)
        if ((memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            && memory.memoryHeaps[i].size > largest) largest = memory.memoryHeaps[i].size;
    uint32_t extension_count = 0;
    VkExtensionProperties *extensions = NULL;
    int budget_supported = 0;
    if (vkEnumerateDeviceExtensionProperties(devices[0], NULL, &extension_count, NULL) != VK_SUCCESS) goto done;
    extensions = calloc(extension_count, sizeof(*extensions));
    if (!extensions && extension_count) { fprintf(stderr, "Cannot inspect AI device extensions\n"); goto done; }
    if (vkEnumerateDeviceExtensionProperties(devices[0], NULL, &extension_count, extensions) != VK_SUCCESS) {
        free(extensions); goto done;
    }
    for (uint32_t i = 0; i < extension_count; ++i)
        if (!strcmp(extensions[i].extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) budget_supported = 1;
    free(extensions);
    uint64_t available = largest;
    if (budget_supported) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
        VkPhysicalDeviceMemoryProperties2 info = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &budget};
        vkGetPhysicalDeviceMemoryProperties2(devices[0], &info);
        available = 0;
        for (uint32_t i = 0; i < info.memoryProperties.memoryHeapCount; ++i) {
            uint64_t free_bytes = budget.heapBudget[i] > budget.heapUsage[i] ? budget.heapBudget[i] - budget.heapUsage[i] : 0;
            if ((info.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && free_bytes > available)
                available = free_bytes;
        }
    }
    printf("Vulkan AI textures: %s; device-local heap %" PRIu64 " MiB; ClearRealityV1 tile32\n",
           properties.deviceName, largest / (1024 * 1024));
    if (budget_supported) printf("AI Vulkan memory budget currently available: %" PRIu64 " MiB\n", available / (1024 * 1024));
    else puts("AI Vulkan memory budget unavailable; the heap size is not a free-memory measurement.");
    /* This is an allocation estimate with headroom, not a universal model minimum. */
    ok = properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU && available >= UINT64_C(384) * 1024 * 1024;
done:
    if (!ok) fprintf(stderr, "No hardware Vulkan device with sufficient estimated AI workspace on GPU 0\n");
    free(devices);
    if (instance) vkDestroyInstance(instance, NULL);
    return ok;
}

int tv_texture_authorize(void)
{
    if (!state.directory || !runtime_check() || !device_check()) return 0;
    if (!save_setting("ai-consent.cfg", "ai-clearreality\n")) return 0;
    state.authorized = state.ready = 1;
    return 1;
}

int tv_texture_select(int enhanced)
{
    if (!state.directory || (enhanced && !tv_texture_available())) {
        fprintf(stderr, "AI textures are unavailable; install the runtime and opt in at startup\n"); return 0;
    }
    if (!save_setting("textures-ai.cfg", enhanced ? "ai-clearreality\n" : "original\n")) return 0;
    state.enhanced = !!enhanced;
    return 1;
}

int tv_texture_start(SDL_Window *window, TvTextureProgress progress, void *context)
{
    state.progress = progress;
    state.context = context;
    if (!state.directory) return 0;
    if (access(state.runtime, X_OK)) {
        if (state.authorized || state.enhanced) {
            fprintf(stderr, "Previously configured AI runtime is missing: %s\n", state.runtime); return 0;
        }
        puts("AI runtime not installed; using Original textures (see README for local setup).");
        return 1;
    }
    if (!state.authorized) {
        const SDL_MessageBoxButtonData buttons[] = {
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "Original for now"},
            {0, 1, "Enable Enhanced"}
        };
        const SDL_MessageBoxData dialog = {.flags = SDL_MESSAGEBOX_INFORMATION, .window = window,
            .title = "Optional enhanced textures", .message =
            "Use ClearReality-upscaled terrain, buildings and models?\n"
            "ClearRealityV1 runs locally via Vulkan; terrain adds 50% procedural detail.\n"
            "Preparation can take several minutes; Esc cancels. No game data is uploaded.\n"
            "A conservative 384 MiB of available GPU workspace is required;\n"
            "actual allocation varies. This is additional to the game.\n"
            "Original textures remain available. No AI model stays loaded during flight.",
            .numbuttons = 2, .buttons = buttons};
        int selected = 0;
        if (!SDL_ShowMessageBox(&dialog, &selected)) return 0;
        if (selected != 1) { state.enhanced = 0; return 1; }
        if (!tv_texture_authorize() || !tv_texture_select(1)) return 0;
    } else if (!runtime_check() || !device_check()) return 0;
    state.ready = 1;
    return 1;
}

static int cancelled(void)
{
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)) {
            if (event.type == SDL_EVENT_QUIT && SDL_PushEvent(&event) != 1)
                fprintf(stderr, "Cannot preserve quit request after AI cancellation: %s\n", SDL_GetError());
            fprintf(stderr, "AI texture preparation cancelled\n"); return 1;
        }
    }
    return 0;
}

static int inference(const unsigned char *rgb, int width, int height, unsigned char *rgba)
{
    char *temporary = join_path(state.directory, "ai-work-XXXXXX");
    char *input = NULL, *output = NULL, *log = NULL;
    png_image image = {.version = PNG_IMAGE_VERSION, .width = (png_uint_32)width,
        .height = (png_uint_32)height, .format = PNG_FORMAT_RGB};
    int ok = 0, status = 0;
    pid_t pid, result;
    if (!temporary || !mkdtemp(temporary)) {
        fprintf(stderr, "Cannot create AI working directory: %s\n", strerror(errno)); free(temporary); return 0;
    }
    input = join_path(temporary, "input.png");
    output = join_path(temporary, "output.png");
    log = join_path(state.directory, "ai-inference.log");
    if (!input || !output || !log) goto done;
    if (!png_image_write_to_file(&image, input, 0, rgb, 0, NULL)) {
        fprintf(stderr, "Cannot write AI input: %s\n", image.message); goto done;
    }
    int log_fd = open(log, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (log_fd < 0) { fprintf(stderr, "Cannot open AI inference log: %s\n", strerror(errno)); goto done; }
    fflush(NULL);
    pid = fork();
    if (!pid) {
        if (dup2(log_fd, STDERR_FILENO) < 0 || dup2(log_fd, STDOUT_FILENO) < 0) _exit(126);
        close(log_fd);
        execl(state.runtime, state.runtime, "-i", input, "-o", output, "-m", state.models,
              "-n", "clearreality-v1", "-z", "4", "-s", "4", "-t", "32", "-j", "1:1:1", "-g", "0", (char *)NULL);
        static const char message[] = "Cannot execute Vulkan AI runtime\n";
        (void)write(STDERR_FILENO, message, sizeof(message) - 1); _exit(127);
    }
    close(log_fd);
    if (pid < 0) { fprintf(stderr, "Cannot launch AI runtime: %s\n", strerror(errno)); goto done; }
    Uint64 start = SDL_GetTicks();
    for (;;) {
        do result = waitpid(pid, &status, WNOHANG); while (result < 0 && errno == EINTR);
        if (result == pid) break;
        if (result < 0) { fprintf(stderr, "Cannot wait for AI runtime: %s\n", strerror(errno)); goto done; }
        if (cancelled() || SDL_GetTicks() - start > 300000) {
            fprintf(stderr, "AI preparation cancelled or exceeded 300 seconds per texture\n");
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            goto done;
        }
        SDL_Delay(10);
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status)) {
        fprintf(stderr, "Vulkan AI inference failed (status %d); see %s\n", status, log); goto done;
    }
    memset(&image, 0, sizeof(image)); image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&image, output)) {
        fprintf(stderr, "Cannot read AI output: %s\n", image.message); goto done;
    }
    if (image.width != (unsigned)width * 4 || image.height != (unsigned)height * 4) {
        fprintf(stderr, "AI output dimensions are not exactly 4x\n"); goto done;
    }
    image.format = PNG_FORMAT_RGBA;
    if (!png_image_finish_read(&image, NULL, rgba, 0, NULL)) {
        fprintf(stderr, "Cannot decode AI output: %s\n", image.message); goto done;
    }
    unsigned char minimum = 255, maximum = 0, in_min = 255, in_max = 0;
    for (int i = 0; i < width * height * 3; ++i) {
        if (rgb[i] < in_min) in_min = rgb[i];
        if (rgb[i] > in_max) in_max = rgb[i];
    }
    for (int i = 0; i < width * height * 16; ++i) for (int c = 0; c < 3; ++c) {
        unsigned char value = rgba[i * 4 + c];
        if (value < minimum) minimum = value;
        if (value > maximum) maximum = value;
    }
    if (in_max - in_min > 8 && maximum - minimum < 2) {
        fprintf(stderr, "AI returned blank/uniform output for a nonuniform input\n"); goto done;
    }
    ok = 1;
done:
    png_image_free(&image);
    if (input) unlink(input);
    if (output) unlink(output);
    if (rmdir(temporary)) fprintf(stderr, "Cannot remove AI working directory %s: %s\n", temporary, strerror(errno));
    free(input); free(output); free(log); free(temporary);
    return ok;
}

static int make_input(const unsigned char *source, int width, int height,
                       const unsigned char palette[768], int masked, unsigned char *rgb)
{
    size_t count = (size_t)width * height, head = 0, tail = 0;
    int *nearest = malloc(count * sizeof(*nearest));
    size_t *queue = malloc(count * sizeof(*queue));
    if (!nearest || !queue) {
        fprintf(stderr, "Cannot allocate AI alpha-edge padding\n"); free(nearest); free(queue); return 0;
    }
    for (size_t i = 0; i < count; ++i) {
        nearest[i] = !masked || source[i] ? (int)i : -1;
        if (nearest[i] >= 0) queue[tail++] = i;
    }
    /* Fill transparent RGB from the nearest opaque texel, keeping alpha separate. */
    while (head < tail) {
        size_t i = queue[head++];
        int x = (int)(i % width), y = (int)(i / width);
        const int dx[] = {-1, 1, 0, 0}, dy[] = {0, 0, -1, 1};
        for (int k = 0; k < 4; ++k) {
            int nx = x + dx[k], ny = y + dy[k];
            if (nx < 0 || nx >= width || ny < 0 || ny >= height) continue;
            size_t next = (size_t)ny * width + nx;
            if (nearest[next] >= 0) continue;
            nearest[next] = nearest[i]; queue[tail++] = next;
        }
    }
    for (size_t i = 0; i < count; ++i)
        memcpy(rgb + i * 3, palette + source[nearest[i] < 0 ? i : (size_t)nearest[i]] * 3, 3);
    free(nearest); free(queue);
    return 1;
}

static double source_component(const unsigned char *source, int width, int height,
                                const unsigned char palette[768], int x, int y, int c)
{
    double sx = (x + .5) / 4 - .5, sy = (y + .5) / 4 - .5;
    int x0 = (int)floor(sx), y0 = (int)floor(sy);
    double fx = sx - x0, fy = sy - y0, value = 0;
    for (int dy = 0; dy < 2; ++dy) for (int dx = 0; dx < 2; ++dx) {
        int xx = x0 + dx, yy = y0 + dy;
        if (xx < 0) xx = 0;
        if (yy < 0) yy = 0;
        if (xx >= width) xx = width - 1;
        if (yy >= height) yy = height - 1;
        value += palette[source[yy * width + xx] * 3 + c] * (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy);
    }
    return value;
}

static int boundary_weight(int x, int y, int width, int height)
{
    int edge = x < y ? x : y;
    if (width - 1 - x < edge) edge = width - 1 - x;
    if (height - 1 - y < edge) edge = height - 1 - y;
    return edge < 8 ? (8 - edge) * 100 / 8 : 0;
}

static void finish_pixels(const unsigned char *source, int width, int height, const unsigned char palette[768],
                           int masked, unsigned char *rgba)
{
    for (int y = 0; y < height * 4; ++y) for (int x = 0; x < width * 4; ++x) {
        unsigned index = source[y / 4 * width + x / 4];
        unsigned char *pixel = rgba + ((size_t)y * width * 4 + x) * 4;
        pixel[3] = masked && !index ? 0 : 255;
        if (!pixel[3]) memcpy(pixel, palette, 3);
    }
}

unsigned char *tv_texture_enhance(const unsigned char *source, int width, int height,
                                  const unsigned char palette[768], int masked)
{
    /* Game textures measure at most 256x256; the frontend artwork adds the
       320x200 VGA screens such as the instructions and controls pages. */
    enum { ENHANCE_MAX = 640 };
    char name[192], *path = NULL;
    unsigned char *output = NULL, *key = NULL, *saved_key = NULL, *rgb = NULL;
    uint32_t header[16] = {0}, saved[16];
    FILE *file;
    int valid = 0;
    if (!tv_texture_available() || !source || !palette || width < 1 || height < 1
        || width > ENHANCE_MAX || height > ENHANCE_MAX
        || (masked != 0 && masked != 1)) {
        fprintf(stderr, "Invalid AI texture request (%dx%d)\n", width, height); return NULL;
    }
    size_t count = (size_t)width * height, key_size = count + 768, size = count * 16 * 4;
    output = malloc(size); key = malloc(key_size); saved_key = malloc(key_size);
    if (!output || !key || !saved_key) { fprintf(stderr, "Cannot allocate AI texture cache buffers\n"); goto fail; }
    memcpy(key, source, count); memcpy(key + count, palette, 768);
    uint64_t hash = pixel_hash(key, key_size);
    snprintf(name, sizeof(name), "ai-clearreality-v2-t32-%016" PRIx64 "-%dx%d-%d00-%016" PRIx64 ".bin",
             state.model_hash, width, height, masked, hash);
    path = join_path(state.directory, name);
    if (!path) goto fail;
    header[0] = 0x49415654; header[1] = 2; header[2] = (uint32_t)width; header[3] = (uint32_t)height;
    header[4] = (uint32_t)masked;
    header[7] = (uint32_t)hash; header[8] = (uint32_t)(hash >> 32);
    header[9] = (uint32_t)state.model_hash; header[10] = (uint32_t)(state.model_hash >> 32);
    file = fopen(path, "rb");
    if (file) {
        valid = fread(saved, 1, sizeof(saved), file) == sizeof(saved)
            && !memcmp(saved, header, 11 * sizeof(uint32_t))
            && fread(saved_key, 1, key_size, file) == key_size && !memcmp(saved_key, key, key_size)
            && fread(output, 1, size, file) == size && fgetc(file) == EOF && !ferror(file);
        if (valid) valid = pixel_hash(output, size) == ((uint64_t)saved[12] << 32 | saved[11]);
        fclose(file);
        if (!valid) fprintf(stderr, "Invalid AI texture cache %s; regenerating\n", path);
    } else if (errno != ENOENT) {
        fprintf(stderr, "Cannot read AI texture cache %s: %s\n", path, strerror(errno)); goto fail;
    }
    if (!valid) {
        if (cancelled() || (state.progress && !state.progress(state.context, state.completed, 0))) goto fail;
        rgb = malloc(count * 3);
        if (!rgb) { fprintf(stderr, "Cannot allocate AI RGB input\n"); goto fail; }
        if (!make_input(source, width, height, palette, masked, rgb)
            || !inference(rgb, width, height, output)) goto fail;
        finish_pixels(source, width, height, palette, masked, output);
        hash = pixel_hash(output, size);
        header[11] = (uint32_t)hash; header[12] = (uint32_t)(hash >> 32);
        if (!write_atomic(path, header, sizeof(header), key, key_size, output, size)) goto fail;
    }
    ++state.completed;
    free(path); free(key); free(saved_key); free(rgb);
    return output;
fail:
    free(output); free(path); free(key); free(saved_key); free(rgb);
    return NULL;
}

void tv_texture_fog(const unsigned char *rgba, unsigned char *output, size_t count,
                     const unsigned char palette[768], const unsigned char remap[256])
{
    int identity = 1;
    for (int i = 0; i < 256; ++i) if (remap[i] != i) { identity = 0; break; }
    if (identity) {
        if (output != rgba) memcpy(output, rgba, count * 4);
        return;
    }
    /* Transfer the palette fog transform to RGB detail using a small color LUT. */
    static unsigned char lookup[32 * 32 * 32], saved_palette[768];
    static int initialized;
    if (!initialized || memcmp(saved_palette, palette, 768)) {
        for (unsigned cell = 0; cell < sizeof(lookup); ++cell) {
            unsigned best = UINT32_MAX, index = 0;
            for (unsigned j = 0; j < 256; ++j) {
                int r = (int)(cell / 1024) * 8 + 4 - palette[j * 3];
                int g = (int)(cell / 32 % 32) * 8 + 4 - palette[j * 3 + 1];
                int b = (int)(cell % 32) * 8 + 4 - palette[j * 3 + 2];
                unsigned distance = (unsigned)(r * r + g * g + b * b);
                if (distance < best) { best = distance; index = j; }
            }
            lookup[cell] = (unsigned char)index;
        }
        memcpy(saved_palette, palette, 768); initialized = 1;
    }
    double gain[3];
    for (int c = 0; c < 3; ++c) {
        double mean = 0, mapped_mean = 0, variance = 0, mapped_variance = 0;
        for (int j = 0; j < 256; ++j) {
            mean += palette[j * 3 + c] / 256.0;
            mapped_mean += palette[remap[j] * 3 + c] / 256.0;
        }
        for (int j = 0; j < 256; ++j) {
            double a = palette[j * 3 + c] - mean, b = palette[remap[j] * 3 + c] - mapped_mean;
            variance += a * a; mapped_variance += b * b;
        }
        gain[c] = variance > 0 ? fmin(1, sqrt(mapped_variance / variance)) : 0;
    }
    for (size_t i = 0; i < count; ++i) {
        const unsigned char *pixel = rgba + i * 4;
        size_t cell = (size_t)(pixel[0] >> 3) * 1024 + (pixel[1] >> 3) * 32 + (pixel[2] >> 3);
        unsigned index = lookup[cell], mapped = remap[index];
        for (int c = 0; c < 3; ++c) {
            int value = (int)lround((pixel[c] - palette[index * 3 + c]) * gain[c]) + palette[mapped * 3 + c];
            output[i * 4 + c] = (unsigned char)(value < 0 ? 0 : value > 255 ? 255 : value);
        }
        output[i * 4 + 3] = pixel[3];
    }
}

static uint32_t grass_random(uint32_t *seed)
{
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return *seed;
}

static float *grass_detail(void)
{
    enum { SIDE = 256 };
    float *detail = calloc(SIDE * SIDE, sizeof(*detail));
    uint32_t seed = UINT32_C(0x47524153);
    if (!detail) {
        fprintf(stderr, "Cannot allocate procedural grass detail\n"); return NULL;
    }
    for (int i = 0; i < SIDE * SIDE; ++i)
        detail[i] = ((int)(grass_random(&seed) % 1024) - 512) / 4096.0f;
    /* A toroidal field of short, differently oriented blades has no preferred tile edge. */
    for (int blade = 0; blade < 12000; ++blade) {
        double x = grass_random(&seed) % SIDE, y = grass_random(&seed) % SIDE;
        double angle = (grass_random(&seed) % 65536) * (6.283185307179586 / 65536.0);
        int length = 2 + (int)(grass_random(&seed) % 5);
        float shade = ((int)(grass_random(&seed) % 1024) - 400) / 1800.0f;
        for (int step = 0; step < length; ++step) {
            int xx = ((int)lround(x + cos(angle) * step) % SIDE + SIDE) % SIDE;
            int yy = ((int)lround(y + sin(angle) * step) % SIDE + SIDE) % SIDE;
            detail[yy * SIDE + xx] += shade * (1.0f - (float)step / (length + 1));
        }
    }
    return detail;
}

typedef enum {
    TERRAIN_TECH, TERRAIN_GRASS_SNOW, TERRAIN_GRASS_ROCK, TERRAIN_LAVA,
    TERRAIN_SAND, TERRAIN_WETLAND, TERRAIN_VEGETATED_TECH, TERRAIN_ROCK_TECH,
    TERRAIN_SAND_TECH, TERRAIN_ARTWORK
} TerrainStyle;

static int texture_series(const char *name, const char *prefix)
{
    size_t length = strlen(prefix);
    if (strncasecmp(name, prefix, length)) return 0;
    name += length;
    if (*name < '0' || *name > '9') return 0;
    while (*name >= '0' && *name <= '9') ++name;
    return !strcasecmp(name, ".RAW");
}

static TerrainStyle terrain_style(const char *name)
{
    if (!strncasecmp(name, "ART\\", 4)) name += 4;
    if (texture_series(name, "MARK")) return TERRAIN_GRASS_SNOW;
    if (texture_series(name, "CANYON")) return TERRAIN_GRASS_ROCK;
    if (texture_series(name, "LAVA")) return TERRAIN_LAVA;
    if (!strcasecmp(name, "GOODSAND.RAW")) return TERRAIN_SAND;
    if (texture_series(name, "TEXT")) return TERRAIN_WETLAND;
    if (texture_series(name, "TRI")) return TERRAIN_ARTWORK;
    if (!strncasecmp(name, "ICEBASE", 7) || !strncasecmp(name, "CANBASE", 7)
        || !strncasecmp(name, "MINETEX", 7) || !strncasecmp(name, "MBASE", 5)
        || !strncasecmp(name, "MINWRA", 6) || !strncasecmp(name, "GBUB", 4)
        || !strncasecmp(name, "BUG", 3) || !strncasecmp(name, "NINEBUG", 7)
        || !strncasecmp(name, "BOSBASE", 7) || !strcasecmp(name, "CNOMTNL.RAW")
        || !strcasecmp(name, "CANHOLE.RAW") || !strcasecmp(name, "ICEHOLE.RAW"))
        return TERRAIN_VEGETATED_TECH;
    if (!strncasecmp(name, "ASTRO", 5) || !strncasecmp(name, "ASTRAN", 6)
        || !strncasecmp(name, "ATBASE", 6)) return TERRAIN_ROCK_TECH;
    if (!strncasecmp(name, "DESERT", 6) || !strncasecmp(name, "FORT-", 5)
        || !strncasecmp(name, "SKELETN", 7) || !strncasecmp(name, "SPINE", 5)
        || !strncasecmp(name, "GRAVE", 5)) return TERRAIN_SAND_TECH;
    return TERRAIN_TECH;
}

static double terrain_lattice(int x, int y, int cells)
{
    uint32_t seed = UINT32_C(0x54455252) ^ (uint32_t)(x & (cells - 1)) * UINT32_C(0x9e3779b9)
        ^ (uint32_t)(y & (cells - 1)) * UINT32_C(0x85ebca6b) ^ (uint32_t)cells * UINT32_C(0xc2b2ae35);
    seed = (seed ^ (seed >> 16)) * UINT32_C(0x7feb352d);
    seed = (seed ^ (seed >> 15)) * UINT32_C(0x846ca68b);
    return ((seed ^ (seed >> 16)) & 65535) / 32767.5 - 1;
}

/* Power-of-two lattice periods divide the 256px tile in both directions. */
static double terrain_noise(int x, int y, int cells)
{
    double sx = x * cells / 256.0, sy = y * cells / 256.0;
    int ix = (int)sx, iy = (int)sy;
    double fx = sx - ix, fy = sy - iy;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    double a = terrain_lattice(ix, iy, cells) * (1 - fx) + terrain_lattice(ix + 1, iy, cells) * fx;
    double b = terrain_lattice(ix, iy + 1, cells) * (1 - fx) + terrain_lattice(ix + 1, iy + 1, cells) * fx;
    return a * (1 - fy) + b * fy;
}

static double unit_weight(double value) { return fmax(0, fmin(1, value)); }

static unsigned char *terrain_procedural(const TvTerrain *terrain, size_t index)
{
    if (!terrain || !terrain->textures || index >= terrain->texture_count || index >= TV_MAX_TEXTURES) {
        fprintf(stderr, "Invalid procedural terrain texture index\n"); return NULL;
    }
    TerrainStyle style = terrain_style(terrain->texture_names[index]);
    int flat_grass = !strcasecmp(terrain->texture_names[index], "ART\\MARK0.RAW");
    int vegetation = style == TERRAIN_GRASS_SNOW || style == TERRAIN_GRASS_ROCK
        || style == TERRAIN_WETLAND || style == TERRAIN_VEGETATED_TECH;
    float *blades = vegetation ? grass_detail() : NULL;
    unsigned char *rgba = malloc(256 * 256 * 4);
    if (!rgba || (vegetation && !blades)) {
        fprintf(stderr, "Cannot allocate procedural terrain texture\n"); free(blades); free(rgba); return NULL;
    }
    const unsigned char *indices = terrain->textures + index * 4096;
    const unsigned char *native = terrain->texture_sources[index];
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        double base[3], original[3];
        double edge = boundary_weight(x, y, 256, 256) / 100.0;
        for (int c = 0; c < 3; ++c) {
            original[c] = source_component(indices, 64, 64, terrain->palette, x, y, c);
            base[c] = native ? terrain->palette[native[y * 256 + x] * 3 + c] : original[c];
        }
        double r = base[0], g = base[1], b = base[2];
        double fine = terrain_noise(x, y, 128), grain = terrain_noise(x, y, 64);
        double medium = terrain_noise(x, y, 32), coarse = terrain_noise(x, y, 16);
        double rock = .22 * grain + .16 * medium + .10 * coarse
            - .10 * fmax(0, 1 - fabs(medium + .35 * coarse) * 16);
        double sand = .09 * grain + .07 * sin(y * (6.283185307179586 / 16) + coarse * 3);
        double detail = .018 * fine;
        if (style == TERRAIN_GRASS_SNOW || style == TERRAIN_GRASS_ROCK || style == TERRAIN_WETLAND)
            detail = rock;
        else if (style == TERRAIN_SAND) detail = sand;
        else if (style == TERRAIN_LAVA) {
            double molten = unit_weight((r - fmax(g * 1.3, b * 2)) / 48);
            detail = rock * (1 - molten) + (.10 * medium + .06 * fine) * molten;
        } else if (style == TERRAIN_ROCK_TECH || style == TERRAIN_SAND_TECH
                   || style == TERRAIN_VEGETATED_TECH) {
            double earth = unit_weight(fmin(r - b * 1.2, g - b * 1.15) / 28);
            detail += ((style == TERRAIN_SAND_TECH ? sand : rock) - detail) * earth;
        }
        if (vegetation) {
            double grass = flat_grass ? 1 : unit_weight((g - fmax(r, b) * 1.06) / 24);
            double blade = fmax(-.45, fmin(.55, blades[y * 256 + x]));
            detail += (blade - detail) * grass;
        }
        if (style == TERRAIN_GRASS_SNOW && !flat_grass) {
            double snow = unit_weight((fmin(r, fmin(g, b)) - 130) / 65);
            detail += (.10 * coarse + .08 * fine - detail) * snow;
        } else if (style == TERRAIN_WETLAND) {
            double water = unit_weight(fmin(g - r * 1.4, b - r * 1.35) / 32);
            detail += (.035 * coarse + .025 * sin(x * (6.283185307179586 / 32) + coarse) - detail) * water;
        } else if (style == TERRAIN_ARTWORK) detail = 0;
        if (native) detail *= .6;
        for (int c = 0; c < 3; ++c) {
            double value = base[c] * (1 + detail) * (1 - edge) + original[c] * edge;
            rgba[(y * 256 + x) * 4 + c] = (unsigned char)lround(fmax(0, fmin(255, value)));
        }
        rgba[(y * 256 + x) * 4 + 3] = 255;
    }
    free(blades);
    return rgba;
}

int tv_texture_terrain_detail(const TvTerrain *terrain, size_t index, unsigned char *rgba)
{
    if (!rgba) { fprintf(stderr, "Missing terrain detail pixels\n"); return 0; }
    unsigned char *procedural = terrain_procedural(terrain, index);
    if (!procedural) return 0;
    const unsigned char *indices = terrain->textures + index * 4096;
    const unsigned char *native = terrain->texture_sources[index];
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        double edge = boundary_weight(x, y, 256, 256) / 100.0;
        double numerator = 0, denominator = 0, brightness = 0;
        size_t offset = (size_t)(y * 256 + x) * 4;
        for (int c = 0; c < 3; ++c) {
            double original = source_component(indices, 64, 64, terrain->palette, x, y, c);
            double base = native ? terrain->palette[native[y * 256 + x] * 3 + c] : original;
            base = base * (1 - edge) + original * edge;
            numerator += base * procedural[offset + c];
            denominator += base * base;
            brightness += base;
        }
        /* Extract luminance detail only, matching the approved 50% comparison. */
        double detail = brightness < 24 || edge == 1 ? 0
            : fmax(-.45, fmin(.55, numerator / fmax(1, denominator) - 1));
        for (int c = 0; c < 3; ++c)
            rgba[offset + c] = (unsigned char)lround(fmax(0, fmin(255, rgba[offset + c] * (1 + .5 * detail))));
        rgba[offset + 3] = 255;
    }
    free(procedural);
    return 1;
}

unsigned char *tv_texture_terrain(const TvTerrain *terrain, size_t index)
{
    if (!terrain || !terrain->textures || index >= terrain->texture_count || index >= TV_MAX_TEXTURES) {
        fprintf(stderr, "Invalid enhanced terrain texture index\n"); return NULL;
    }
    if (state.progress && (cancelled() || !state.progress(state.context, state.completed, 0))) {
        fprintf(stderr, "Enhanced terrain preparation cancelled\n"); return NULL;
    }
    const unsigned char *indices = terrain->textures + index * 4096;
    const unsigned char *native = terrain->texture_sources[index];
    unsigned char *ai = tv_texture_enhance(native ? native : indices, native ? 256 : 64,
                                          native ? 256 : 64, terrain->palette, 0);
    if (!ai) return NULL;
    unsigned char *rgba = native ? malloc(256 * 256 * 4) : ai;
    if (!rgba) { fprintf(stderr, "Cannot allocate enhanced terrain tile\n"); free(ai); return NULL; }
    if (native) {
        /* Keep the atlas at 256px per tile, but infer from the full native source. */
        for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
            for (int c = 0; c < 3; ++c) {
                unsigned sum = 0;
                for (int dy = 0; dy < 4; ++dy) for (int dx = 0; dx < 4; ++dx)
                    sum += ai[((y * 4 + dy) * 1024 + x * 4 + dx) * 4 + c];
                rgba[(y * 256 + x) * 4 + c] = (unsigned char)((sum + 8) / 16);
            }
            rgba[(y * 256 + x) * 4 + 3] = 255;
        }
        free(ai);
    }
    /* Preserve joins with neighbouring tiles, including mixed-resolution sources. */
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
        double edge = boundary_weight(x, y, 256, 256) / 100.0;
        if (!edge) continue;
        for (int c = 0; c < 3; ++c) {
            size_t offset = (size_t)(y * 256 + x) * 4 + c;
            double original = source_component(indices, 64, 64, terrain->palette, x, y, c);
            rgba[offset] = (unsigned char)lround(rgba[offset] * (1 - edge) + original * edge);
        }
    }
    if (!tv_texture_terrain_detail(terrain, index, rgba)) { free(rgba); return NULL; }
    return rgba;
}

int tv_texture_pair(SDL_Texture *original, SDL_Texture *enhanced)
{
    TexturePair *pair;
    if (!original || !enhanced) { fprintf(stderr, "Invalid enhanced texture pair\n"); return 0; }
    pair = malloc(sizeof(*pair));
    if (!pair) { fprintf(stderr, "Cannot allocate enhanced texture pair\n"); return 0; }
    *pair = (TexturePair){original, enhanced, state.pairs};
    state.pairs = pair;
    return 1;
}

SDL_Texture *tv_texture_resolve(SDL_Texture *original)
{
    if (tv_texture_enabled())
        for (TexturePair *pair = state.pairs; pair; pair = pair->next)
            if (pair->original == original) return pair->enhanced;
    return original;
}

void tv_texture_destroy(SDL_Texture *original)
{
    TexturePair **pair = &state.pairs;
    while (*pair && (*pair)->original != original) pair = &(*pair)->next;
    if (*pair) {
        TexturePair *old = *pair;
        *pair = old->next;
        SDL_DestroyTexture(old->enhanced);
        free(old);
    }
    SDL_DestroyTexture(original);
}

SDL_Texture *tv_texture_indexed(SDL_Renderer *renderer, const unsigned char *source, int width, int height,
                                const unsigned char palette[768], int masked, int wrap)
{
    SDL_Texture *original = NULL, *enhanced = NULL;
    SDL_Surface *surface = NULL;
    unsigned char *scaled = NULL;
    int passes = tv_texture_available() ? 2 : 1, original_ready = 0;
    (void)wrap;
    for (int pass = 0; pass < passes; ++pass) {
        int factor = pass ? 4 : 1;
        if (pass) {
            scaled = tv_texture_enhance(source, width, height, palette, masked);
            if (!scaled) goto fail;
        }
        surface = SDL_CreateSurface(width * factor, height * factor, SDL_PIXELFORMAT_RGBA32);
        if (!surface) goto fail;
        for (int y = 0; y < surface->h; ++y) {
            unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
            if (pass) memcpy(row, scaled + (size_t)y * surface->w * 4, (size_t)surface->w * 4);
            else for (int x = 0; x < surface->w; ++x) {
                unsigned index = source[y * width + x];
                memcpy(row + x * 4, palette + index * 3, 3);
                row[x * 4 + 3] = masked && index == 0 ? 0 : 255;
            }
        }
        SDL_Texture *texture = tv_gpu_texture_from_surface(renderer, surface);
        SDL_DestroySurface(surface); surface = NULL;
        if (pass) enhanced = texture; else original = texture;
        if (!texture || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)
            || (masked && !SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND))) goto fail;
        if (!pass) original_ready = 1;
    }
    free(scaled);
    if (enhanced && !tv_texture_pair(original, enhanced)) {
        SDL_DestroyTexture(enhanced); SDL_DestroyTexture(original); return NULL;
    }
    return original;
fail:
    fprintf(stderr, "Cannot create AI/indexed texture (%dx%d): %s\n", width, height, SDL_GetError());
    SDL_DestroySurface(surface); free(scaled);
    if (original_ready) {
        SDL_DestroyTexture(enhanced);
        if (tv_texture_disable_enhanced("Cannot allocate or generate an AI texture")) return original;
        SDL_DestroyTexture(original); return NULL;
    }
    SDL_DestroyTexture(original); SDL_DestroyTexture(enhanced);
    return NULL;
}

SDL_Surface *tv_surface_from_png(const char *path)
{
    png_image image = {0};
    SDL_Surface *surface = NULL;
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&image, path)) {
        fprintf(stderr, "Cannot read %s: %s\n", path, image.message);
        png_image_free(&image);
        return NULL;
    }
    surface = SDL_CreateSurface(image.width, image.height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        fprintf(stderr, "Cannot allocate surface for %s: %s\n", path, SDL_GetError());
        png_image_free(&image);
        return NULL;
    }
    image.format = PNG_FORMAT_RGBA;
    if (!png_image_finish_read(&image, NULL, surface->pixels, surface->pitch, NULL)) {
        fprintf(stderr, "Cannot decode %s: %s\n", path, image.message);
        SDL_DestroySurface(surface);
        png_image_free(&image);
        return NULL;
    }
    png_image_free(&image);
    return surface;
}

void tv_texture_shutdown(void)
{
    while (state.pairs) tv_texture_destroy(state.pairs->original);
    SDL_free(state.directory); SDL_free(state.runtime); SDL_free(state.models);
    memset(&state, 0, sizeof(state));
}
