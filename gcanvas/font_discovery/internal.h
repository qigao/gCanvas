/* SPDX-License-Identifier: Apache-2.0 */
#ifndef GCANVAS_FONT_DISCOVERY_INTERNAL_H
#define GCANVAS_FONT_DISCOVERY_INTERNAL_H
#include <gcanvas/font_discovery.h>
#include <stdbool.h>
#include <string.h>
enum {
    GCANVAS_FONT_SOURCE_BYTES = 64 * 1024 * 1024,
    GCANVAS_FONT_ASSET_MAX_FACES = 256,
    GCANVAS_FONT_NATIVE_PATH_BYTES = 4096,
    GCANVAS_FONT_POSTSCRIPT_BYTES = 256
};
typedef struct font_name { const char *data; size_t len; } font_name;
typedef struct native_face {
    char path[GCANVAS_FONT_NATIVE_PATH_BYTES];
    char postscript[GCANVAS_FONT_POSTSCRIPT_BYTES];
    uint32_t index;
} native_face;
gcanvas_font_status font_allocate(gcanvas_font_allocator allocator, size_t size, gcanvas_font_asset *asset);
gcanvas_font_status font_select(gcanvas_font_asset *asset, uint32_t weight, uint32_t index,
    const char *postscript, const unsigned char *name_table, size_t name_size);
gcanvas_font_status font_native_discover(gcanvas_font_allocator allocator, font_name family,
    uint32_t weight, gcanvas_font_asset *out);
#ifndef _WIN32
gcanvas_font_status native_select(font_name family, uint32_t weight, native_face *out);
#endif
#endif
