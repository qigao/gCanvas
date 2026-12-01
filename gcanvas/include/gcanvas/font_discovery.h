/* SPDX-License-Identifier: Apache-2.0 */
#ifndef GCANVAS_FONT_DISCOVERY_H
#define GCANVAS_FONT_DISCOVERY_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef enum gcanvas_font_status {
    GCANVAS_FONT_OK = 0,
    GCANVAS_FONT_INVALID_ARGUMENT,
    GCANVAS_FONT_INVALID_STATE,
    GCANVAS_FONT_INVALID_DATA,
    GCANVAS_FONT_CAPACITY_EXCEEDED,
    GCANVAS_FONT_OUT_OF_MEMORY,
    GCANVAS_FONT_IO_ERROR,
    GCANVAS_FONT_DEPENDENCY_ERROR
} gcanvas_font_status;

/* Caller heap; max_align_t alignment, nonzero size, NULL on allocation
 * failure. Deallocate receives exact original size. Context/code must
 * outlive asset; copied descriptor owns bytes and FreeType scratch. */
typedef struct gcanvas_font_allocator {
    void *context;
    void *(*allocate)(void *context, size_t size);
    void (*deallocate)(void *context, void *memory, size_t size);
} gcanvas_font_allocator;
typedef struct gcanvas_font_asset {
    const unsigned char *data;
    size_t size;
    uint32_t face_index;
    uint32_t weight;
    gcanvas_font_allocator allocator;
} gcanvas_font_asset;

/* Desktop installed-family discovery, strict UTF-8 (1..31 UTF-16 units,
 * no controls/NUL), requested weight 100..1000. Native exact family and
 * upright scalable SFNT only. Static face weight must match; variable face
 * requires actual wght axis containing any nondefault requested weight.
 * Return immutable owned SFNT/TTC bytes (<=64 MiB, plus trailing NUL),
 * physical collection index 0..255 and physical default OS/2 weight.
 * The font constructor applies requested variation coordinates. No renderer,
 * registration, fallback, synthetic style, terminal or compressed decoder.
 * FreeType scratch limited to 128 MiB; native API internal memory is separate.
 * Initialize out to {0}; do not copy a live asset. Failure preserves out.
 * Destroy releases bytes and zeros the object. */
gcanvas_font_status gcanvas_font_discover(gcanvas_font_allocator allocator,
    const char *family, size_t family_length, uint32_t weight,
    gcanvas_font_asset *out);
void gcanvas_font_asset_destroy(gcanvas_font_asset *asset);
#ifdef __cplusplus
}
#endif
#endif
