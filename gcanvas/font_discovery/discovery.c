// SPDX-License-Identifier: Apache-2.0
// Adapted from qigao/clearTTY@7318a47a, with modified ownership and physical validation.
#include "internal.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYSTEM_H
#include FT_MODULE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_TRUETYPE_TABLES_H

/* Caller-owned FT domain. Charge prefix and realloc overlap. */
enum { FT_BUDGET = 128 * 1024 * 1024 };
typedef union ft_block {
#if defined(_MSC_VER) && !defined(__clang__)
    /* MSVC defines max_align_t as double in its C++ library only. */
    double alignment;
#else
    max_align_t alignment;
#endif
    size_t size;
} ft_block;
typedef struct ft_owner {
    struct FT_MemoryRec_ memory;
    gcanvas_font_allocator allocator;
    size_t used;
    gcanvas_font_status failure;
} ft_owner;
static void *ft_alloc(FT_Memory m, long size) {
    ft_owner *o = m->user;
    if (o->failure || size <= 0) return NULL;
    if ((size_t)size > FT_BUDGET - sizeof(ft_block) ||
        sizeof(ft_block) + (size_t)size > FT_BUDGET - o->used) {
        o->failure = GCANVAS_FONT_CAPACITY_EXCEEDED; return NULL;
    }
    size_t total = sizeof(ft_block) + (size_t)size;
    ft_block *block = o->allocator.allocate(o->allocator.context, total);
    if (!block) { o->failure = GCANVAS_FONT_OUT_OF_MEMORY; return NULL; }
    block->size = (size_t)size; o->used += total;
    return block + 1;
}
static void ft_free(FT_Memory m, void *ptr) {
    if (!ptr) return;
    ft_owner *o = m->user;
    ft_block *block = (ft_block *)ptr - 1;
    size_t total = sizeof(*block) + block->size;
    o->used -= total;
    o->allocator.deallocate(o->allocator.context, block, total);
}
static void *ft_realloc(FT_Memory m, long old_size, long new_size, void *ptr) {
    (void)old_size;
    if (new_size <= 0) { ft_free(m, ptr); return NULL; }
    void *next = ft_alloc(m, new_size);
    if (!next) return NULL;
    if (ptr) {
        size_t previous = ((ft_block *)ptr - 1)->size;
        memcpy(next, ptr, previous < (size_t)new_size ? previous : (size_t)new_size);
        ft_free(m, ptr);
    }
    return next;
}

void gcanvas_font_asset_destroy(gcanvas_font_asset *asset) {
    if (!asset) return;
    if (asset->data)
        asset->allocator.deallocate(asset->allocator.context, (void *)asset->data, asset->size + 1);
    *asset = (gcanvas_font_asset){0};
}
gcanvas_font_status font_allocate(gcanvas_font_allocator allocator, size_t size, gcanvas_font_asset *asset) {
    if (!size) return GCANVAS_FONT_INVALID_DATA;
    if (size > GCANVAS_FONT_SOURCE_BYTES) return GCANVAS_FONT_CAPACITY_EXCEEDED;
    unsigned char *data = allocator.allocate(allocator.context, size + 1);
    if (!data) return GCANVAS_FONT_OUT_OF_MEMORY;
    data[size] = 0;
    *asset = (gcanvas_font_asset){data, size, 0, 0, allocator};
    return GCANVAS_FONT_OK;
}
static gcanvas_font_status ft_status(FT_Error e) {
    return e == FT_Err_Out_Of_Memory ? GCANVAS_FONT_OUT_OF_MEMORY : GCANVAS_FONT_INVALID_DATA;
}
/* One physical selector for native GDI name-table or PostScript identity. */
gcanvas_font_status font_select(gcanvas_font_asset *asset, uint32_t requested,
    uint32_t index, const char *postscript, const unsigned char *name_table, size_t name_size) {
    ft_owner owner = {0};
    owner.allocator = asset->allocator;
    owner.memory = (struct FT_MemoryRec_){&owner, ft_alloc, ft_free, ft_realloc};
    FT_Library library = NULL;
    FT_Face face = NULL;
    unsigned char *scratch = NULL;
    uint32_t selected = 0, physical = 0;
    unsigned matches = 0;
    gcanvas_font_status status = GCANVAS_FONT_INVALID_DATA;
    FT_Error e = FT_New_Library(&owner.memory, &library);
    if (e) { status = e == FT_Err_Out_Of_Memory ? GCANVAS_FONT_OUT_OF_MEMORY : GCANVAS_FONT_DEPENDENCY_ERROR; goto done; }
    FT_Add_Default_Modules(library);
    FT_Set_Default_Properties(library);
    if (owner.failure) goto done;
    e = FT_New_Memory_Face(library, asset->data, (FT_Long)asset->size, 0, &face);
    if (e) { status = ft_status(e); goto done; }
    FT_Long count = face->num_faces;
    FT_Done_Face(face); face = NULL;
    if (count <= 0) goto done;
    if (count > GCANVAS_FONT_ASSET_MAX_FACES) { status = GCANVAS_FONT_CAPACITY_EXCEEDED; goto done; }
    if (index != UINT32_MAX && index >= (uint32_t)count) goto done;
    if (name_table) {
        scratch = asset->allocator.allocate(asset->allocator.context, name_size);
        if (!scratch) { status = GCANVAS_FONT_OUT_OF_MEMORY; goto done; }
    }
    for (FT_Long i = 0; i < count; ++i) {
        if (index != UINT32_MAX && index != (uint32_t)i) continue;
        e = FT_New_Memory_Face(library, asset->data, (FT_Long)asset->size, i, &face);
        if (e) { status = ft_status(e); goto done; }
        bool exact = false;
        if (postscript) {
            const char *name = FT_Get_Postscript_Name(face);
            exact = name && strcmp(name, postscript) == 0;
        } else {
            FT_ULong n = 0;
            e = FT_Load_Sfnt_Table(face, FT_MAKE_TAG('n','a','m','e'), 0, NULL, &n);
            if (e) { status = ft_status(e); goto done; }
            if (n == name_size) {
                e = FT_Load_Sfnt_Table(face, FT_MAKE_TAG('n','a','m','e'), 0, scratch, &n);
                if (e) { status = ft_status(e); goto done; }
                exact = n == name_size && memcmp(scratch, name_table, name_size) == 0;
            }
        }
        if (exact) {
            if (++matches != 1 || !FT_IS_SFNT(face) || !FT_IS_SCALABLE(face) ||
                (face->style_flags & FT_STYLE_FLAG_ITALIC)) goto done;
            const TT_OS2 *os2 = FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
            if (!os2 || os2->usWeightClass < 100 || os2->usWeightClass > 1000) goto done;
            physical = os2->usWeightClass;
            if (physical != requested) {
                if (!FT_HAS_MULTIPLE_MASTERS(face)) goto done;
                FT_MM_Var *axes = NULL;
                e = FT_Get_MM_Var(face, &axes);
                if (e) { status = ft_status(e); goto done; }
                bool admitted = false;
                for (FT_UInt a = 0; a < axes->num_axis; ++a) {
                    if (axes->axis[a].tag != FT_MAKE_TAG('w','g','h','t')) continue;
                    FT_Fixed value = (FT_Fixed)requested * 65536;
                    admitted = value >= axes->axis[a].minimum && value <= axes->axis[a].maximum;
                    break;
                }
                FT_Done_MM_Var(library, axes);
                if (!admitted) goto done;
            }
            selected = (uint32_t)i;
        }
        FT_Done_Face(face); face = NULL;
        if (owner.failure) goto done;
    }
    if (matches == 1) status = GCANVAS_FONT_OK;
done:
    if (scratch) asset->allocator.deallocate(asset->allocator.context, scratch, name_size);
    if (face) FT_Done_Face(face);
    if (library) FT_Done_Library(library);
    if (owner.failure) status = owner.failure;
    if (status == GCANVAS_FONT_OK) {
        asset->face_index = selected; asset->weight = physical;
    }
    return status;
}
/* Validate scalar UTF-8 at the public boundary. */
static gcanvas_font_status admit_family(font_name name) {
    if (!name.data || !name.len) return GCANVAS_FONT_INVALID_ARGUMENT;
    if (name.len > 124) return GCANVAS_FONT_CAPACITY_EXCEEDED;
    unsigned units = 0;
    for (size_t i = 0; i < name.len;) {
        unsigned c = (unsigned char)name.data[i++], tail = 0, minimum = 0;
        if (c < 0x80) {}
        else if (c >= 0xc2 && c <= 0xdf) { c &= 31; tail = 1; minimum = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { c &= 15; tail = 2; minimum = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { c &= 7; tail = 3; minimum = 0x10000; }
        else return GCANVAS_FONT_INVALID_DATA;
        if (tail > name.len - i) return GCANVAS_FONT_INVALID_DATA;
        for (unsigned j = 0; j < tail; ++j) {
            unsigned next = (unsigned char)name.data[i++];
            if ((next & 0xc0) != 0x80) return GCANVAS_FONT_INVALID_DATA;
            c = (c << 6) | (next & 63);
        }
        if (c < minimum || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff) ||
            c < 32 || (c >= 0x7f && c <= 0x9f)) return GCANVAS_FONT_INVALID_DATA;
        units += c >= 0x10000 ? 2 : 1;
    }
    return units > 31 ? GCANVAS_FONT_CAPACITY_EXCEEDED : GCANVAS_FONT_OK;
}
gcanvas_font_status gcanvas_font_discover(gcanvas_font_allocator allocator,
    const char *family, size_t family_length, uint32_t weight, gcanvas_font_asset *out) {
    if (!out || !allocator.allocate || !allocator.deallocate || weight < 100 || weight > 1000)
        return GCANVAS_FONT_INVALID_ARGUMENT;
    if (out->data || out->size || out->face_index || out->weight || out->allocator.context ||
        out->allocator.allocate || out->allocator.deallocate) return GCANVAS_FONT_INVALID_STATE;
    font_name name = {family, family_length};
    gcanvas_font_status status = admit_family(name);
    if (status != GCANVAS_FONT_OK) return status;
    return font_native_discover(allocator, name, weight, out);
}
