/* SPDX-License-Identifier: Apache-2.0 */
#include <gcanvas/font_discovery.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct probe { size_t live, bytes, calls, fail_at; } probe;
static void *alloc(void *context, size_t n) {
    probe *p = context;
    if (++p->calls == p->fail_at) return NULL;
    void *data = malloc(n);
    if (data) { ++p->live; p->bytes += n; }
    return data;
}
static void release(void *context, void *data, size_t n) {
    probe *p = context;
    --p->live; p->bytes -= n; free(data);
}
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void) {
#if defined(_WIN32)
    const char *family = "Consolas";
#elif defined(__APPLE__)
    const char *family = "Menlo";
#else
    const char *family = "DejaVu Sans Mono";
#endif
    probe p = {0};
    gcanvas_font_allocator allocator = {&p, alloc, release};
    gcanvas_font_asset a = {0}, b = {0}, rejected = {0};
    CHECK(gcanvas_font_discover(allocator, family, strlen(family), 400, &a) == GCANVAS_FONT_OK);
    CHECK(gcanvas_font_discover(allocator, family, strlen(family), 700, &b) == GCANVAS_FONT_OK);
    CHECK(a.weight == 400 && b.weight == 700 && a.data[a.size] == 0 && b.data[b.size] == 0);
    CHECK(p.live == 2 && p.bytes == a.size + b.size + 2);
    FT_Library library;
    FT_Face face;
    CHECK(FT_Init_FreeType(&library) == 0);
    CHECK(FT_New_Memory_Face(library, b.data, (FT_Long)b.size, b.face_index, &face) == 0);
    CHECK(FT_Get_Char_Index(face, 'A') != 0);
    const TT_OS2 *os2 = FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
    CHECK(os2 && os2->usWeightClass == 700 && !(face->style_flags & FT_STYLE_FLAG_ITALIC));
    FT_Done_Face(face);
    FT_Done_FreeType(library);
    const char absent[] = "gCanvas no such family 123";
    CHECK(gcanvas_font_discover(allocator, absent, sizeof(absent)-1, 400, &rejected) == GCANVAS_FONT_INVALID_DATA);
    CHECK(gcanvas_font_discover(allocator, "A\0B", 3, 400, &rejected) == GCANVAS_FONT_INVALID_DATA);
    CHECK(gcanvas_font_discover(allocator, "\xc0\xaf", 2, 400, &rejected) == GCANVAS_FONT_INVALID_DATA);
    CHECK(gcanvas_font_discover(allocator, family, strlen(family), 400, &a) == GCANVAS_FONT_INVALID_STATE);
    CHECK(!rejected.data && p.live == 2);
    gcanvas_font_asset_destroy(&a); gcanvas_font_asset_destroy(&b);
    CHECK(p.live == 0 && p.bytes == 0);
    for (size_t i = 1; i <= 2; ++i) {
        p.fail_at = p.calls + i;
        CHECK(gcanvas_font_discover(allocator, family, strlen(family), 400, &rejected) == GCANVAS_FONT_OUT_OF_MEMORY);
        CHECK(!rejected.data && p.live == 0 && p.bytes == 0);
    }
    return 0;
}
