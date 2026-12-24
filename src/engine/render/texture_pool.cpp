#include "texture_pool.h"
#include "proc_synth.h"
#include <condition_variable>
#include <mutex>
#include <string>
#include <map>
#include <list>
#include <set>
#include <vector>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static const char *suffix[] = {".dds", "_normal.dds", "_roughness.dds", "_height.dds"};
static const char *tiers[] = {"original", "high", "ultra"};
static const char *profiles[] = {"material", "model", "masked", "sky"};

static void hash_part(Uint64 &hash, const unsigned char *data, size_t size)
{
    const Uint64 prime = 1099511628211ULL;
    for (unsigned i = 0; i < 8; ++i)
        hash = (hash ^ (((Uint64)size >> (8 * i)) & 255)) * prime;
    for (size_t i = 0; i < size; ++i) hash = (hash ^ data[i]) * prime;
}

static std::string asset_name(const char *name)
{
    std::string result;
    if (!name) return result;
    while (*name == '/' || *name == '\\') ++name;
    bool start = true;
    for (; *name; ++name) {
        unsigned char c = *name;
        if (c == '/' || c == '\\') {
            if (start) return {};
            result += "__";
            start = true;
        } else {
            if ((start && c == '.') || c < 32 || strchr(":*?\"<>|", c)) return {};
            if (SDL_isalnum(c) || c == '-' || c == '.') result += (char)SDL_tolower(c);
            else {
                char escape[4];
                snprintf(escape, sizeof escape, "%%%02x", c);
                result += escape;
            }
            start = false;
        }
    }
    if (start || result.size() > 160) return {};
    if (result.size() >= 4 && result.compare(result.size()-4, 4, ".raw") == 0)
        result.resize(result.size()-4);
    return result;
}

struct TvPoolEntry {
    std::string key;
    int count = 0, cell = 0, users = 0;
    std::thread::id owner;
    TvBc7Image maps[4]{};
    bool checked = false, generated = false;
    size_t resident = 0;
    std::list<TvPoolEntry *>::iterator position;
    Uint64 last = 0, revision = 0;
    SDL_Renderer *renderer = nullptr;
    SDL_Texture *texture = nullptr;

    bool complete() const {
        for (int i = 0; i < count; ++i) if (!maps[i].blocks) return false;
        return true;
    }
    void clear() {
        for (auto &image : maps) tv_bc7_free(&image);
        checked = false;
    }
    ~TvPoolEntry() { clear(); }
};

static std::string root;
static std::map<std::string, TvPoolEntry> pool;
static std::mutex guard;
static std::condition_variable ready;
static Uint64 tick;
static std::list<TvPoolEntry *> idle;
static size_t idle_bytes;

int tv_pool_first_visit(TvPoolEntry *entry)
{
    static thread_local std::set<std::string> seen;
    return entry && seen.insert(entry->key).second;
}

// Terrain shaders index ordered arrays. Only a matching layer sequence can
// reuse the actual GPU handles. Individual BC7 maps remain independently reusable.
static struct {
    SDL_Renderer *renderer;
    std::vector<std::pair<TvPoolEntry *, Uint64>> layers;
    void *bundle;
    void (*release)(void *);
} arrays;

void *tv_pool_array(SDL_Renderer *renderer, TvPoolEntry **layers, size_t count)
{
    if (renderer != arrays.renderer || count != arrays.layers.size()) return nullptr;
    for (size_t i = 0; i < count; ++i)
        if (!layers[i] || arrays.layers[i].first != layers[i]
            || arrays.layers[i].second != layers[i]->revision) return nullptr;
    return arrays.bundle;
}

int tv_pool_register_array(SDL_Renderer *renderer, TvPoolEntry **layers, size_t count,
                           void *bundle, void (*release)(void *))
{
    for (size_t i = 0; i < count; ++i)
        if (!layers[i] || !layers[i]->complete()) return 0;
    if (arrays.bundle) arrays.release(arrays.bundle);
    arrays.layers.clear();
    for (size_t i = 0; i < count; ++i)
        arrays.layers.emplace_back(layers[i], layers[i]->revision);
    arrays.renderer = renderer;
    arrays.bundle = bundle;
    arrays.release = release;
    return 1;
}

void tv_pool_reset(const char *directory)
{
    for (auto &pair : pool)
        if (pair.second.texture) SDL_DestroyTexture(pair.second.texture);
    if (arrays.bundle) arrays.release(arrays.bundle);
    arrays = {};
    idle.clear();
    idle_bytes = 0;
    pool.clear();
    root = directory ? std::string(directory) + "/textures-cache/" : "";
}

TvPoolEntry *tv_pool_open(const char *name, int preset, TvTextureProfile profile,
                          const unsigned char *raw, size_t length,
                          const unsigned char *palette, int cell)
{
    auto asset = asset_name(name);
    if (asset.empty() || !raw || !length || !palette || preset < 0 || preset > 2
        || (unsigned)profile > TV_SKY || cell <= 0) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Invalid texture request: %s", name ? name : "");
        return nullptr;
    }
    Uint64 hash = 14695981039346656037ULL;
    hash_part(hash, raw, length);
    hash_part(hash, palette, 768);
    char key[256];
    const char *profile_name = (preset > 0 && profile == TV_TILE && tv_proc_synth_enabled()) ? "material_proc17"
                             : (preset > 0 && profile == TV_MODEL && tv_proc_synth_enabled()) ? "model_proc1"
                             : (preset > 0 && profile == TV_MASKED && tv_proc_synth_enabled()) ? "masked_proc1"
                             : (preset == 2 && profile == TV_MASKED) ? "masked_v2"
                             : profiles[profile];
    snprintf(key, sizeof key, "schema_v%d/%s/%s_%s_%016llx", CACHE_SCHEMA_VERSION,
             tiers[preset], profile_name, asset.c_str(), (unsigned long long)hash);
    std::unique_lock<std::mutex> lock(guard);
    auto &entry = pool[key];
    auto self = std::this_thread::get_id();
    ready.wait(lock, [&]{ return !entry.users || entry.owner == self; });
    if (!entry.users++) {
        if (entry.resident) {
            idle.erase(entry.position);
            idle_bytes -= entry.resident;
            entry.resident = 0;
        }
        entry.generated = false;
        entry.owner = self;
        entry.key = key;
        entry.count = profile == TV_SKY ? 1 : 4;
        entry.cell = cell;
    }
    entry.last = ++tick;
    return &entry;
}

const char *tv_pool_key(const TvPoolEntry *entry) { return entry ? entry->key.c_str() : ""; }

void tv_pool_close(TvPoolEntry *entry)
{
    if (!entry) return;
    std::lock_guard<std::mutex> lock(guard);
    if (--entry->users) return;
    if (!entry->complete()) entry->clear();
    ready.notify_all();
    // Active batches pin their maps. Evict idle data in order of last use.
    for (auto &image : entry->maps) entry->resident += image.size;
    if (entry->resident) {
        idle_bytes += entry->resident;
        idle.push_front(entry);
        entry->position = idle.begin();
    }
    while (idle_bytes > 128u*1024*1024) {
        auto oldest = idle.back();
        idle.pop_back();
        idle_bytes -= oldest->resident;
        oldest->resident = 0;
        oldest->clear();
    }
}

int tv_pool_reject_upload(TvPoolEntry *entry)
{
    if (!entry || entry->generated || !entry->complete()) return 0;
    SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Retrying cached upload: %s", entry->key.c_str());
    entry->clear();
    entry->checked = true;
    ++entry->revision;
    return 1;
}

static bool valid(const TvBc7Image &image, int cell)
{
    return image.blocks && image.width == cell && image.height == cell
        && image.mip_levels == tv_bc7_mip_count(cell, cell)
        && image.size == tv_bc7_total_size(cell, cell, image.mip_levels);
}

static bool copy_image(TvBc7Image &dst, const TvBc7Image &src)
{
    if (!src.blocks) return false;
    auto data = (unsigned char *)malloc(src.size);
    if (!data) return false;
    memcpy(data, src.blocks, src.size);
    tv_bc7_free(&dst);
    dst = src;
    dst.blocks = data;
    return true;
}

int tv_pool_get(TvPoolEntry *e, int map, TvBc7Image *out)
{
    if (!e || !out || map < 0 || map >= e->count) return 0;
    if (!e->checked && !root.empty()) {
        for (int i = 0; i < e->count; ++i) {
            auto path = root + e->key + suffix[i];
            if (tv_bc7_read_dds(path.c_str(), &e->maps[i]) && valid(e->maps[i], e->cell)) continue;
            SDL_PathInfo info;
            bool partial = i || SDL_GetPathInfo(path.c_str(), &info);
            for (int j = 1; !partial && j < e->count; ++j)
                partial = SDL_GetPathInfo((root + e->key + suffix[j]).c_str(), &info);
            if (partial)
                SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Incomplete or invalid texture set: %s", path.c_str());
            e->clear();
            break;
        }
    }
    e->checked = true;
    return copy_image(*out, e->maps[map]);
}

void tv_pool_put(TvPoolEntry *e, int map, const TvBc7Image *image)
{
    if (!e || map < 0 || map >= e->count || !image || !valid(*image, e->cell)) return;
    e->checked = true;
    if (map == 0 && e->complete()) {
        e->clear();
        e->checked = true;
    }
    if (!copy_image(e->maps[map], *image)) return;
    e->generated = true;
    ++e->revision;
    if (!e->complete() || root.empty()) return;
    auto base = root + e->key;
    auto dir = base.substr(0, base.rfind('/'));
    // Publish color last. A failed replacement leaves no valid commit file.
    auto color = base + suffix[0];
    SDL_PathInfo info;
    if (!SDL_CreateDirectory(dir.c_str()) ||
        (SDL_GetPathInfo(color.c_str(), &info) && !SDL_RemovePath(color.c_str()))) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Cannot persist %s: %s", base.c_str(), SDL_GetError());
        return;
    }
    for (int i = e->count - 1; i >= 0; --i)
        if (!tv_bc7_write_dds((base + suffix[i]).c_str(), &e->maps[i])) break;
}

SDL_Texture *tv_pool_texture(TvPoolEntry *e, SDL_Renderer *renderer)
{
    if (!e || !renderer || e->renderer != renderer || !e->texture) return nullptr;
    ++e->texture->refcount;
    return e->texture;
}

void tv_pool_register(TvPoolEntry *e, SDL_Renderer *renderer, SDL_Texture *texture)
{
    if (!e || !texture || !e->complete()) return;
    std::lock_guard<std::mutex> lock(guard);
    if (e->texture) SDL_DestroyTexture(e->texture);
    e->texture = texture;
    e->renderer = renderer;
    ++texture->refcount;
    TvPoolEntry *oldest = nullptr;
    unsigned count = 0;
    for (auto &pair : pool) {
        auto &item = pair.second;
        if (!item.texture) continue;
        ++count;
        if (!oldest || item.last < oldest->last) oldest = &item;
    }
    if (count > 128) {
        SDL_DestroyTexture(oldest->texture);
        oldest->texture = nullptr;
    }
}
