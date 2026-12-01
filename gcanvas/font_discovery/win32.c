// SPDX-License-Identifier: Apache-2.0
// Adapted from qigao/clearTTY@7318a47a, with modified ownership and physical validation.
#include "internal.h"
#include <windows.h>

enum { GCANVAS_FONT_MAX_NAME_BYTES = 1024 * 1024, GCANVAS_FONT_MAX_ENUM = 1024 };
typedef struct family_search {
    LOGFONTW selected;
    uint32_t weight, distance, callbacks;
    bool found, exhausted;
} family_search;

static int CALLBACK family_candidate(const LOGFONTW *font, const TEXTMETRICW *metrics,
    DWORD type, LPARAM parameter) {
    family_search *search = (family_search *)parameter;
    uint32_t weight, distance;
    (void)metrics;
    if (++search->callbacks > GCANVAS_FONT_MAX_ENUM) { search->exhausted = true; return 0; }
    if ((type & TRUETYPE_FONTTYPE) == 0u || font->lfItalic || font->lfFaceName[0] == L'@' ||
        font->lfWeight < 100 || font->lfWeight > 1000) return 1;
    weight = (uint32_t)font->lfWeight;
    distance = weight > search->weight ? weight - search->weight : search->weight - weight;
    if (!search->found || distance < search->distance ||
        (distance == search->distance && font->lfWeight < search->selected.lfWeight)) {
        search->selected = *font; search->found = true; search->distance = distance;
    }
    return 1;
}

gcanvas_font_status font_native_discover(gcanvas_font_allocator allocator, font_name family, uint32_t weight, gcanvas_font_asset *out) {
    LOGFONTW query = {0};
    family_search search = {0};
    HDC dc = NULL;
    HFONT font = NULL;
    HGDIOBJ previous = NULL;
    wchar_t actual[LF_FACESIZE];
    gcanvas_font_asset candidate = {0};
    uint8_t *names = NULL; size_t names_bytes = 0u;
    DWORD tag, length, names_length;
    int units;
    gcanvas_font_status status;
    units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, family.data, (int)family.len,
        query.lfFaceName, LF_FACESIZE - 1);
    if (units == 0) return GetLastError() == ERROR_INSUFFICIENT_BUFFER ? GCANVAS_FONT_CAPACITY_EXCEEDED : GCANVAS_FONT_INVALID_DATA;
    query.lfFaceName[units] = L'\0'; query.lfCharSet = DEFAULT_CHARSET;
    dc = CreateCompatibleDC(NULL);
    if (dc == NULL) return GCANVAS_FONT_DEPENDENCY_ERROR;
    search.weight = weight;
    (void)EnumFontFamiliesExW(dc, &query, family_candidate, (LPARAM)&search, 0u);
    status = GCANVAS_FONT_INVALID_DATA;
    if (search.exhausted) { status = GCANVAS_FONT_CAPACITY_EXCEEDED; goto cleanup; }
    if (!search.found) goto cleanup;
    search.selected.lfHeight = -16;
    search.selected.lfOutPrecision = OUT_TT_ONLY_PRECIS;
    font = CreateFontIndirectW(&search.selected);
    if (font == NULL) { status = GCANVAS_FONT_DEPENDENCY_ERROR; goto cleanup; }
    previous = SelectObject(dc, font);
    if (previous == NULL || previous == HGDI_ERROR) { status = GCANVAS_FONT_DEPENDENCY_ERROR; goto cleanup; }
    if (GetTextFaceW(dc, LF_FACESIZE, actual) <= 0 ||
        CompareStringOrdinal(actual, -1, query.lfFaceName, -1, TRUE) != CSTR_EQUAL) goto cleanup;
    /* Probe TTC storage explicitly; a plain SFNT has no ttcf table. GetFontData0
     * on a TTC starts at the selected face, whose offsets still reference TTC. */
    tag = 0x66637474u;
    length = GetFontData(dc, tag, 0u, NULL, 0u);
    if (length == GDI_ERROR) { tag = 0u; length = GetFontData(dc, tag, 0u, NULL, 0u); }
    if (length == GDI_ERROR || length == 0u) goto cleanup;
    if (length > GCANVAS_FONT_SOURCE_BYTES) { status = GCANVAS_FONT_CAPACITY_EXCEEDED; goto cleanup; }
    names_length = GetFontData(dc, 0x656d616eu, 0u, NULL, 0u);
    if (names_length == GDI_ERROR || names_length == 0u) goto cleanup;
    if (names_length > GCANVAS_FONT_MAX_NAME_BYTES) { status = GCANVAS_FONT_CAPACITY_EXCEEDED; goto cleanup; }
    status = font_allocate(allocator, length, &candidate);
    if (status != GCANVAS_FONT_OK) goto cleanup;
    names_bytes = names_length;
    names = allocator.allocate(allocator.context, names_bytes);
    if (!names) { status = GCANVAS_FONT_OUT_OF_MEMORY; goto cleanup; }
    status = GCANVAS_FONT_INVALID_DATA;
    if (GetFontData(dc, tag, 0u, (void *)candidate.data, length) != length ||
        GetFontData(dc, 0x656d616eu, 0u, names, names_length) != names_length) goto cleanup;
    status = font_select(&candidate, weight, UINT32_MAX, NULL, names, names_bytes);
cleanup:
    if (previous != NULL && previous != HGDI_ERROR) (void)SelectObject(dc, previous);
    if (font != NULL) (void)DeleteObject(font);
    (void)DeleteDC(dc);
    if (names != NULL) allocator.deallocate(allocator.context, names, names_bytes);
    if (status == GCANVAS_FONT_OK) *out = candidate;
    else gcanvas_font_asset_destroy(&candidate);
    return status;
}

