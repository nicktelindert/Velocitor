#ifndef TV_BC7_CACHE_H
#define TV_BC7_CACHE_H

#include <SDL3/SDL.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One BC7-compressed 2D texture (DXGI_FORMAT_BC7_UNORM) with 1 or more mip
   levels packed back-to-back in `blocks` (mip 0 through mip_levels - 1). */
typedef struct {
    int width;
    int height;
    int mip_levels;
    size_t size;
    unsigned char *blocks;
} TvBc7Image;

/* Full mipmap count for a texture of size width x height. */
int tv_bc7_mip_count(int width, int height);

/* Byte size of a single BC7 mip level (16 bytes per 4x4 block, ceil-aligned). */
size_t tv_bc7_mip_size(int width, int height, int level);

/* Total byte size for mip levels 0 .. mip_levels - 1. */
size_t tv_bc7_total_size(int width, int height, int mip_levels);

/* Encodes an RGBA32 SDL_Surface directly in memory to a 1-mip BC7 image. */
int tv_bc7_encode_surface(const SDL_Surface *surface, TvBc7Image *out);

/* Encodes an RGBA32 SDL_Surface directly in memory to a full Kaiser-filtered
   BC7 mip chain (mip 0 down to 1x1). */
int tv_bc7_encode_surface_mips(const SDL_Surface *surface, TvBc7Image *out);

/* Encodes linear scalar/material data (roughness, height) to a full BC7 mip
   chain using linear (non-perceptual) BC7 channel weights. */
int tv_bc7_encode_surface_linear_mips(const SDL_Surface *surface, TvBc7Image *out);

/* Encodes a tangent-space normal map to a full BC7 mip chain using linear
   BC7 weights and unit-vector re-normalization at every mip level. */
int tv_bc7_encode_surface_normal_mips(const SDL_Surface *surface, TvBc7Image *out);

/* Decodes mip 0 of a BC7 image back into a newly allocated RGBA32 SDL_Surface
   (used for software/non-BC7 fallbacks and round-trip tests). */
SDL_Surface *tv_bc7_decode_surface(const TvBc7Image *image);

/* Decodes a specific mip level of a BC7 image into a newly allocated RGBA32
   SDL_Surface. */
SDL_Surface *tv_bc7_decode_mip_surface(const TvBc7Image *image, int level);

/* Releases the block buffer inside `image` and zeroes the struct. */
void tv_bc7_free(TvBc7Image *image);

/* Writes a BC7 image (single-mip or full mip chain) as a standard DDS
   (DX10 header, DXGI_FORMAT_BC7_UNORM) file atomically. */
int tv_bc7_write_dds(const char *path, const TvBc7Image *image);

/* Reads and validates a BC7 DDS (DX10, DXGI_FORMAT_BC7_UNORM) file into `out`.
   Returns 1 on success, 0 if missing or invalid. */
int tv_bc7_read_dds(const char *path, TvBc7Image *out);

#ifdef __cplusplus
}
#endif

#endif
