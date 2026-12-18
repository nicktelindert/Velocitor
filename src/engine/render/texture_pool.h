#ifndef TV_TEXTURE_POOL_H
#define TV_TEXTURE_POOL_H
#include "bc7_cache.h"
#ifdef __cplusplus
extern "C" {
#endif

#define CACHE_SCHEMA_VERSION 1
typedef enum { TV_TILE, TV_MODEL, TV_MASKED, TV_SKY } TvTextureProfile;
typedef struct TvPoolEntry TvPoolEntry;
void tv_pool_reset(const char *directory);
/* Hold the entry across all batch passes. A worker may populate a map
   while the owning thread waits. Map zero is color, the others are
   1 + TvAiPbrMap. Reads return an owned copy, writes borrow the image. */
TvPoolEntry *tv_pool_open(const char *name, int preset, TvTextureProfile profile,
                          const unsigned char *raw, size_t length,
                          const unsigned char *palette, int cell);
void tv_pool_close(TvPoolEntry *entry);
/* Retry a cached upload once, bypassing disk on the next read. */
int tv_pool_reject_upload(TvPoolEntry *entry);
int tv_pool_get(TvPoolEntry *entry, int map, TvBc7Image *out);
void tv_pool_put(TvPoolEntry *entry, int map, const TvBc7Image *image);
const char *tv_pool_key(const TvPoolEntry *entry);
/* A warm-up thread owns exactly one episode queue. */
int tv_pool_first_visit(TvPoolEntry *entry);
/* One retained array bundle, identified by its ordered layers. */
void *tv_pool_array(SDL_Renderer *renderer, TvPoolEntry **layers, size_t count);
int tv_pool_register_array(SDL_Renderer *renderer, TvPoolEntry **layers, size_t count,
                           void *bundle, void (*release)(void *));
/* Renderer thread only. Each caller owns one SDL reference. */
SDL_Texture *tv_pool_texture(TvPoolEntry *entry, SDL_Renderer *renderer);
void tv_pool_register(TvPoolEntry *entry, SDL_Renderer *renderer, SDL_Texture *texture);
#ifdef __cplusplus
}
#endif
#endif
