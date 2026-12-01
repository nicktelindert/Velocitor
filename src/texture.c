#include "texture.h"
#include "texture_scale_shader.h"

#include <vulkan/vulkan.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct TexturePair {
    SDL_Texture *original, *enhanced;
    struct TexturePair *next;
} TexturePair;

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    void *mapped;
} ScaleBuffer;

static struct {
    char *directory;
    int enhanced, blocked;
    TexturePair *pairs;
    VkInstance instance;
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    uint32_t family;
    VkDescriptorSetLayout descriptors;
    VkPipelineLayout layout;
    VkPipeline pipeline;
    VkCommandPool commands;
} state;

static int vk_check(VkResult result, const char *operation)
{
    if (result == VK_SUCCESS) return 1;
    fprintf(stderr, "Texture upscaling: %s failed (Vulkan %d)\n", operation, result);
    return 0;
}

static char *cache_path(const char *name)
{
    size_t size = strlen(state.directory) + strlen(name) + 2;
    char *path = malloc(size);
    if (path) snprintf(path, size, "%s/%s", state.directory, name);
    else fprintf(stderr, "Cannot allocate texture cache path\n");
    return path;
}

static int write_atomic(const char *path, const void *header, size_t header_size,
                         const void *source, size_t source_size, const void *pixels, size_t size)
{
    char *temporary = malloc(strlen(path) + sizeof(".XXXXXX"));
    FILE *file;
    int fd, ok;
    if (!temporary) { fprintf(stderr, "Cannot allocate texture cache filename\n"); return 0; }
    sprintf(temporary, "%s.XXXXXX", path);
    fd = mkstemp(temporary);
    file = fd >= 0 ? fdopen(fd, "wb") : NULL;
    if (!file) {
        fprintf(stderr, "Cannot create texture cache file %s: %s\n", path, strerror(errno));
        if (fd >= 0) { close(fd); unlink(temporary); }
        free(temporary); return 0;
    }
    ok = fwrite(header, 1, header_size, file) == header_size
        && (!source_size || fwrite(source, 1, source_size, file) == source_size)
        && (!size || fwrite(pixels, 1, size, file) == size);
    if (fclose(file)) ok = 0;
    if (ok && rename(temporary, path)) ok = 0;
    if (!ok) {
        fprintf(stderr, "Cannot save texture cache file %s: %s\n", path, strerror(errno));
        unlink(temporary);
    }
    free(temporary);
    return ok;
}

int tv_texture_init(const char *directory)
{
    char *path;
    FILE *file;
    char option[32];
    if (state.directory || !directory || !*directory) {
        fprintf(stderr, "Invalid texture cache initialization\n"); return 0;
    }
    if (mkdir(directory, 0700) && errno != EEXIST) {
        fprintf(stderr, "Cannot create texture cache directory %s: %s\n", directory, strerror(errno)); return 0;
    }
    state.directory = SDL_strdup(directory);
    state.enhanced = 1;
    if (!state.directory || !(path = cache_path("textures.cfg"))) {
        fprintf(stderr, "Cannot allocate texture cache configuration\n");
        tv_texture_shutdown(); return 0;
    }
    file = fopen(path, "rb");
    if (file) {
        if (!fgets(option, sizeof(option), file) || (strcmp(option, "original\n") && strcmp(option, "enhanced\n"))) {
            fprintf(stderr, "Invalid texture configuration %s\n", path);
            fclose(file); free(path); tv_texture_shutdown(); return 0;
        }
        state.enhanced = !strcmp(option, "enhanced\n");
        fclose(file);
    } else if (errno != ENOENT) {
        fprintf(stderr, "Cannot read texture configuration %s: %s\n", path, strerror(errno));
        free(path); tv_texture_shutdown(); return 0;
    }
    free(path);
    return 1;
}

int tv_texture_enabled(void) { return state.directory && state.enhanced && !state.blocked; }
int tv_texture_available(void) { return state.directory && !state.blocked; }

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
    return SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Enhanced textures unavailable",
        "Could not load enhanced textures on this device. Original textures will be used.\n"
        "Check the application log for details. The next launch will retry.", NULL) == 0;
}

int tv_texture_select(int enhanced)
{
    char *path;
    const char *option = enhanced ? "enhanced\n" : "original\n";
    if (!state.directory || (enhanced && state.blocked)) {
        fprintf(stderr, "Requested texture setting is unavailable in this session\n"); return 0;
    }
    path = cache_path("textures.cfg");
    if (!path) return 0;
    int ok = write_atomic(path, option, strlen(option), NULL, 0, NULL, 0);
    free(path);
    if (ok) state.enhanced = !!enhanced;
    return ok;
}

static int gpu_init(void)
{
    VkApplicationInfo application = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "Velocitor texture upscaling", .apiVersion = VK_API_VERSION_1_0};
    VkInstanceCreateInfo instance = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &application};
    VkPhysicalDevice *devices = NULL;
    VkShaderModule shader = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo shader_info = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = sizeof(tv_scale_shader), .pCode = tv_scale_shader};
    VkDescriptorSetLayoutBinding bindings[2] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}
    };
    VkDescriptorSetLayoutCreateInfo descriptors = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2, .pBindings = bindings};
    VkPushConstantRange constants = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = 3 * sizeof(int32_t)};
    VkPipelineLayoutCreateInfo layout = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &state.descriptors, .pushConstantRangeCount = 1, .pPushConstantRanges = &constants};
    uint32_t count = 0;
    int best = -1, ok = 0;
    if (state.pipeline) return 1;
    if (state.instance) {
        fprintf(stderr, "Texture Vulkan initialization previously failed\n"); return 0;
    }
    if (!vk_check(vkCreateInstance(&instance, NULL, &state.instance), "create instance")
        || !vk_check(vkEnumeratePhysicalDevices(state.instance, &count, NULL), "enumerate devices")) goto done;
    devices = calloc(count, sizeof(*devices));
    if (!count || !devices) { fprintf(stderr, "No Vulkan compute device available\n"); goto done; }
    if (!vk_check(vkEnumeratePhysicalDevices(state.instance, &count, devices), "enumerate devices")) goto done;
    for (uint32_t i = 0; i < count; ++i) {
        VkPhysicalDeviceProperties properties;
        VkQueueFamilyProperties *families;
        uint32_t family_count;
        vkGetPhysicalDeviceProperties(devices[i], &properties);
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &family_count, NULL);
        families = calloc(family_count, sizeof(*families));
        if (!families) { fprintf(stderr, "Cannot allocate Vulkan queue properties\n"); goto done; }
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &family_count, families);
        for (uint32_t j = 0; j < family_count; ++j) {
            int score = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
                : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
            if (families[j].queueCount && (families[j].queueFlags & VK_QUEUE_COMPUTE_BIT) && score > best) {
                best = score; state.physical = devices[i]; state.family = j;
            }
        }
        free(families);
    }
    if (!state.physical) { fprintf(stderr, "No Vulkan compute queue available\n"); goto done; }
    {
        float priority = 1;
        VkDeviceQueueCreateInfo queue = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = state.family, .queueCount = 1, .pQueuePriorities = &priority};
        VkDeviceCreateInfo device = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue};
        VkCommandPoolCreateInfo commands = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .queueFamilyIndex = state.family, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
        if (!vk_check(vkCreateDevice(state.physical, &device, NULL, &state.device), "create compute device")) goto done;
        vkGetDeviceQueue(state.device, state.family, 0, &state.queue);
        if (!vk_check(vkCreateDescriptorSetLayout(state.device, &descriptors, NULL, &state.descriptors), "create descriptors")
            || !vk_check(vkCreatePipelineLayout(state.device, &layout, NULL, &state.layout), "create pipeline layout")
            || !vk_check(vkCreateShaderModule(state.device, &shader_info, NULL, &shader), "create compute shader")
            || !vk_check(vkCreateCommandPool(state.device, &commands, NULL, &state.commands), "create command pool")) goto done;
        VkComputePipelineCreateInfo pipeline = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                      .module = shader, .pName = "main"}, .layout = state.layout};
        if (!vk_check(vkCreateComputePipelines(state.device, VK_NULL_HANDLE, 1, &pipeline, NULL, &state.pipeline),
                      "create compute pipeline")) goto done;
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(state.physical, &properties);
        printf("Vulkan texture upscaler: %s (Scale2x twice, 4x indexed output)\n", properties.deviceName);
    }
    ok = 1;
done:
    if (shader) vkDestroyShaderModule(state.device, shader, NULL);
    free(devices);
    return ok;
}

static int buffer_create(ScaleBuffer *buffer, size_t size)
{
    VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
        .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VkMemoryRequirements requirements;
    VkPhysicalDeviceMemoryProperties properties;
    VkMemoryAllocateInfo allocation = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    uint32_t i;
    if (!vk_check(vkCreateBuffer(state.device, &info, NULL, &buffer->buffer), "create storage buffer")) return 0;
    vkGetBufferMemoryRequirements(state.device, buffer->buffer, &requirements);
    vkGetPhysicalDeviceMemoryProperties(state.physical, &properties);
    for (i = 0; i < properties.memoryTypeCount; ++i)
        if ((requirements.memoryTypeBits & (1u << i))
            && (properties.memoryTypes[i].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
                == (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) break;
    if (i == properties.memoryTypeCount) { fprintf(stderr, "No coherent Vulkan texture staging memory\n"); return 0; }
    allocation.allocationSize = requirements.size; allocation.memoryTypeIndex = i;
    return vk_check(vkAllocateMemory(state.device, &allocation, NULL, &buffer->memory), "allocate storage memory")
        && vk_check(vkBindBufferMemory(state.device, buffer->buffer, buffer->memory, 0), "bind storage memory")
        && vk_check(vkMapMemory(state.device, buffer->memory, 0, size, 0, &buffer->mapped), "map storage memory");
}

static int gpu_scale(const unsigned char *source, int width, int height, int wrap, unsigned char *output)
{
    ScaleBuffer buffers[3] = {0};
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorPoolSize pool_size = {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 4};
    VkDescriptorPoolCreateInfo pool_info = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 2, .poolSizeCount = 1, .pPoolSizes = &pool_size};
    VkDescriptorSet sets[2];
    VkDescriptorSetLayout layouts[] = {state.descriptors, state.descriptors};
    VkDescriptorSetAllocateInfo allocate = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorSetCount = 2, .pSetLayouts = layouts};
    VkCommandBuffer command = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo command_info = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = state.commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    size_t count = (size_t)width * height;
    int ok = 0;
    for (int i = 0; i < 3; ++i)
        if (!buffer_create(&buffers[i], count * sizeof(uint32_t) * (1u << (i * 2)))) goto done;
    for (size_t i = 0; i < count; ++i) ((uint32_t *)buffers[0].mapped)[i] = source[i];
    if (!vk_check(vkCreateDescriptorPool(state.device, &pool_info, NULL, &pool), "create descriptor pool")) goto done;
    allocate.descriptorPool = pool;
    if (!vk_check(vkAllocateDescriptorSets(state.device, &allocate, sets), "allocate descriptors")
        || !vk_check(vkAllocateCommandBuffers(state.device, &command_info, &command), "allocate commands")
        || !vk_check(vkBeginCommandBuffer(command, &begin), "begin commands")) goto done;
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, state.pipeline);
    for (int pass = 0; pass < 2; ++pass) {
        VkDescriptorBufferInfo infos[2] = {
            {.buffer = buffers[pass].buffer, .range = VK_WHOLE_SIZE},
            {.buffer = buffers[pass + 1].buffer, .range = VK_WHOLE_SIZE}
        };
        VkWriteDescriptorSet writes[2];
        int32_t parameters[] = {width << pass, height << pass, wrap};
        for (int j = 0; j < 2; ++j)
            writes[j] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = sets[pass], .dstBinding = (uint32_t)j, .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &infos[j]};
        vkUpdateDescriptorSets(state.device, 2, writes, 0, NULL);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, state.layout, 0, 1, &sets[pass], 0, NULL);
        vkCmdPushConstants(command, state.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(parameters), parameters);
        vkCmdDispatch(command, (parameters[0] + 7) / 8, (parameters[1] + 7) / 8, 1);
        VkMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
            .dstAccessMask = pass ? VK_ACCESS_HOST_READ_BIT : VK_ACCESS_SHADER_READ_BIT};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            pass ? VK_PIPELINE_STAGE_HOST_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 1, &barrier, 0, NULL, 0, NULL);
    }
    if (!vk_check(vkEndCommandBuffer(command), "end commands")) goto done;
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &command};
    if (!vk_check(vkQueueSubmit(state.queue, 1, &submit, VK_NULL_HANDLE), "submit texture upscaling")
        || !vk_check(vkQueueWaitIdle(state.queue), "wait for texture upscaling")) goto done;
    for (size_t i = 0; i < count * 16; ++i) output[i] = (unsigned char)((uint32_t *)buffers[2].mapped)[i];
    ok = 1;
done:
    if (command) vkFreeCommandBuffers(state.device, state.commands, 1, &command);
    if (pool) vkDestroyDescriptorPool(state.device, pool, NULL);
    for (int i = 0; i < 3; ++i) {
        if (buffers[i].mapped) vkUnmapMemory(state.device, buffers[i].memory);
        if (buffers[i].buffer) vkDestroyBuffer(state.device, buffers[i].buffer, NULL);
        if (buffers[i].memory) vkFreeMemory(state.device, buffers[i].memory, NULL);
    }
    return ok;
}

static uint64_t pixel_hash(const unsigned char *pixels, size_t size)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; ++i) hash = (hash ^ pixels[i]) * UINT64_C(1099511628211);
    return hash;
}

unsigned char *tv_texture_scale_indices(const unsigned char *source, int width, int height, int wrap)
{
    char name[96], *path;
    FILE *file;
    unsigned char *output, *saved_source;
    uint32_t header[9], saved[9];
    size_t count;
    uint64_t hash;
    int valid = 0;
    if (!state.directory || !source || width < 1 || height < 1 || width > 256 || height > 256 || (wrap != 0 && wrap != 1)) {
        fprintf(stderr, "Invalid texture upscaling request (%dx%d)\n", width, height); return NULL;
    }
    count = (size_t)width * height;
    hash = pixel_hash(source, count);
    snprintf(name, sizeof(name), "scale4-v1-%dx%d-%d-%016" PRIx64 ".bin", width, height, wrap, hash);
    path = cache_path(name);
    output = malloc(count * 16); saved_source = malloc(count);
    if (!path || !output || !saved_source) {
        fprintf(stderr, "Cannot allocate upscaled texture\n"); free(path); free(output); free(saved_source); return NULL;
    }
    header[0] = 0x34535654; header[1] = 1; header[2] = (uint32_t)width; header[3] = (uint32_t)height;
    header[4] = (uint32_t)wrap; header[5] = (uint32_t)hash; header[6] = (uint32_t)(hash >> 32);
    file = fopen(path, "rb");
    if (file) {
        valid = fread(saved, 1, sizeof(saved), file) == sizeof(saved)
            && !memcmp(saved, header, 7 * sizeof(uint32_t))
            && fread(saved_source, 1, count, file) == count && !memcmp(saved_source, source, count)
            && fread(output, 1, count * 16, file) == count * 16 && fgetc(file) == EOF && !ferror(file);
        if (valid) valid = pixel_hash(output, count * 16) == ((uint64_t)saved[8] << 32 | saved[7]);
        fclose(file);
        if (!valid) fprintf(stderr, "Invalid texture cache %s; regenerating\n", path);
    } else if (errno != ENOENT) {
        fprintf(stderr, "Cannot read texture cache %s: %s\n", path, strerror(errno));
        free(output); output = NULL; goto done;
    }
    if (!valid) {
        if (!gpu_init() || !gpu_scale(source, width, height, wrap, output)) {
            free(output); output = NULL; goto done;
        }
        hash = pixel_hash(output, count * 16);
        header[7] = (uint32_t)hash; header[8] = (uint32_t)(hash >> 32);
        if (!write_atomic(path, header, sizeof(header), source, count, output, count * 16)) {
            free(output); output = NULL;
        }
    }
done:
    free(saved_source); free(path);
    return output;
}

int tv_texture_prepare(const char *path, TvTextureProgress progress, void *context)
{
    TvPod pod = {0};
    int ok = 0;
    size_t total = 0, current = 0;
    if (!state.directory) return 1;
    if (!tv_pod_read(path, &pod)) { fprintf(stderr, "Cannot prepare texture archive %s\n", path); return 0; }
    for (size_t i = 0; i < pod.entry_count; ++i)
        total += !strncasecmp(pod.entries[i].name, "ART\\", 4)
            && (pod.entries[i].size == 4096 || pod.entries[i].size == 65536);
    for (size_t i = 0; i < pod.entry_count; ++i) {
        const TvPodEntry *entry = &pod.entries[i];
        unsigned char *source, *scaled;
        int side;
        if (strncasecmp(entry->name, "ART\\", 4) || (entry->size != 4096 && entry->size != 65536)) continue;
        SDL_PumpEvents();
        if (SDL_QuitRequested()) { fprintf(stderr, "Texture preparation cancelled\n"); goto done; }
        if (progress && !progress(context, ++current, total)) goto done;
        side = entry->size == 4096 ? 64 : 256;
        source = malloc(entry->size);
        if (!source) { fprintf(stderr, "Cannot allocate texture preparation buffer\n"); goto done; }
        if (!tv_pod_read_entry(path, entry, source, entry->size)) {
            fprintf(stderr, "Cannot read texture %s\n", entry->name); free(source); goto done;
        }
        scaled = tv_texture_scale_indices(source, side, side, 0);
        free(source);
        if (!scaled) goto done;
        free(scaled);
    }
    ok = 1;
done:
    tv_pod_free(&pod);
    return ok;
}

int tv_texture_pair(SDL_Texture *original, SDL_Texture *enhanced)
{
    TexturePair *pair;
    if (!original || !enhanced) { fprintf(stderr, "Invalid texture pair\n"); return 0; }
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
    for (int pass = 0; pass < passes; ++pass) {
        int factor = pass ? 4 : 1;
        const unsigned char *indices = source;
        if (pass) {
            scaled = tv_texture_scale_indices(source, width, height, wrap);
            if (!scaled) goto fail;
            indices = scaled;
        }
        surface = SDL_CreateRGBSurfaceWithFormat(0, width * factor, height * factor, 32, SDL_PIXELFORMAT_RGBA32);
        if (!surface) goto fail;
        for (int y = 0; y < surface->h; ++y) {
            unsigned char *row = (unsigned char *)surface->pixels + y * surface->pitch;
            for (int x = 0; x < surface->w; ++x) {
                unsigned index = indices[y * surface->w + x];
                memcpy(row + x * 4, palette + index * 3, 3);
                row[x * 4 + 3] = masked && index == 0 ? 0 : 255;
            }
        }
        SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, surface);
        SDL_FreeSurface(surface); surface = NULL;
        if (pass) enhanced = texture; else original = texture;
        if (!texture || SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest)
            || (masked && SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND))) goto fail;
        if (!pass) original_ready = 1;
    }
    free(scaled);
    if (enhanced && !tv_texture_pair(original, enhanced)) {
        SDL_DestroyTexture(enhanced); SDL_DestroyTexture(original); return NULL;
    }
    return original;
fail:
    fprintf(stderr, "Cannot create indexed texture (%dx%d): %s\n", width, height, SDL_GetError());
    SDL_FreeSurface(surface); free(scaled);
    if (original_ready) {
        SDL_DestroyTexture(enhanced);
        if (tv_texture_disable_enhanced("Cannot allocate or generate a 4x texture")) return original;
        SDL_DestroyTexture(original);
        return NULL;
    }
    SDL_DestroyTexture(original); SDL_DestroyTexture(enhanced);
    return NULL;
}

void tv_texture_shutdown(void)
{
    while (state.pairs) tv_texture_destroy(state.pairs->original);
    if (state.device) {
        vkDeviceWaitIdle(state.device);
        if (state.commands) vkDestroyCommandPool(state.device, state.commands, NULL);
        if (state.pipeline) vkDestroyPipeline(state.device, state.pipeline, NULL);
        if (state.layout) vkDestroyPipelineLayout(state.device, state.layout, NULL);
        if (state.descriptors) vkDestroyDescriptorSetLayout(state.device, state.descriptors, NULL);
        vkDestroyDevice(state.device, NULL);
    }
    if (state.instance) vkDestroyInstance(state.instance, NULL);
    SDL_free(state.directory);
    memset(&state, 0, sizeof(state));
}
