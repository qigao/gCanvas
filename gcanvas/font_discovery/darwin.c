// SPDX-License-Identifier: Apache-2.0
// Adapted from qigao/clearTTY@7318a47a, with modified ownership and physical validation.
#include "internal.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>

/* Native trait distance ranks descriptors; only the shared physical
 * selector can admit the requested OS/2 weight. */
static double target_weight(uint32_t weight) {
    static const double traits[] = {-0.8,-0.6,-0.4,0.0,0.23,0.3,0.4,0.56,0.62,1.0};
    const unsigned slot = weight / 100u - 1u;
    if (slot == 9u) return traits[slot];
    return traits[slot] + (traits[slot+1u] - traits[slot]) * (double)(weight % 100u) / 100.0;
}

gcanvas_font_status native_select(font_name family, uint32_t weight, native_face *out) {
    CFStringRef requested = CFStringCreateWithBytes(kCFAllocatorDefault, (const UInt8 *)family.data,
        (CFIndex)family.len, kCFStringEncodingUTF8, false);
    CFArrayRef families = NULL, matches = NULL;
    CFDictionaryRef attributes = NULL;
    CFSetRef mandatory = NULL;
    CTFontDescriptorRef query = NULL;
    CTFontRef best = NULL;
    CFStringRef postscript = NULL;
    CFTypeRef url = NULL;
    gcanvas_font_status status = GCANVAS_FONT_OUT_OF_MEMORY;
    if (requested == NULL) goto cleanup;
    families = CTFontManagerCopyAvailableFontFamilyNames();
    if (families == NULL) { status = GCANVAS_FONT_DEPENDENCY_ERROR; goto cleanup; }
    CFStringRef canonical = NULL;
    const CFIndex family_count = CFArrayGetCount(families);
    if (family_count > 4096) { status = GCANVAS_FONT_CAPACITY_EXCEEDED; goto cleanup; }
    for (CFIndex i = 0; i < family_count; ++i) {
        CFStringRef name = (CFStringRef)CFArrayGetValueAtIndex(families, i);
        if (CFStringCompare(requested, name, kCFCompareCaseInsensitive) == kCFCompareEqualTo) {
            canonical = name; break;
        }
    }
    if (canonical == NULL) { status = GCANVAS_FONT_INVALID_DATA; goto cleanup; }
    const void *keys[] = {kCTFontFamilyNameAttribute};
    const void *values[] = {canonical};
    attributes = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    mandatory = CFSetCreate(kCFAllocatorDefault, keys, 1, &kCFTypeSetCallBacks);
    if (attributes == NULL || mandatory == NULL) goto cleanup;
    query = CTFontDescriptorCreateWithAttributes(attributes);
    if (query == NULL) goto cleanup;
    matches = CTFontDescriptorCreateMatchingFontDescriptors(query, mandatory);
    if (matches == NULL) { status = GCANVAS_FONT_INVALID_DATA; goto cleanup; }
    const CFIndex count = CFArrayGetCount(matches);
    if (count > 1024) { status = GCANVAS_FONT_CAPACITY_EXCEEDED; goto cleanup; }
    const double wanted = target_weight(weight);
    double best_distance = 3.0, best_weight = 0.0;
    for (CFIndex i = 0; i < count; ++i) {
        CTFontDescriptorRef descriptor = (CTFontDescriptorRef)CFArrayGetValueAtIndex(matches, i);
        CTFontRef candidate = CTFontCreateWithFontDescriptor(descriptor, 0.0, NULL);
        if (candidate == NULL) { status = GCANVAS_FONT_DEPENDENCY_ERROR; goto cleanup; }
        CFStringRef actual = CTFontCopyFamilyName(candidate);
        CFDictionaryRef traits = CTFontCopyTraits(candidate);
        if (actual == NULL || traits == NULL) {
            if (traits != NULL) CFRelease(traits);
            if (actual != NULL) CFRelease(actual);
            CFRelease(candidate); status = GCANVAS_FONT_DEPENDENCY_ERROR; goto cleanup;
        }
        CFNumberRef native_weight = (CFNumberRef)CFDictionaryGetValue(traits, kCTFontWeightTrait);
        double measured = 0.0;
        const bool admissible = CFStringCompare(actual, canonical, kCFCompareCaseInsensitive) == kCFCompareEqualTo &&
            (CTFontGetSymbolicTraits(candidate) & kCTFontItalicTrait) == 0u &&
            native_weight != NULL && CFNumberGetTypeID() == CFGetTypeID(native_weight) &&
            CFNumberGetValue(native_weight, kCFNumberDoubleType, &measured) && measured >= -1.0 && measured <= 1.0;
        CFRelease(traits); CFRelease(actual);
        const double distance = measured > wanted ? measured - wanted : wanted - measured;
        if (admissible && (best == NULL || distance < best_distance ||
            (distance == best_distance && measured < best_weight))) {
            if (best != NULL) CFRelease(best);
            best = candidate; best_distance = distance; best_weight = measured;
        } else CFRelease(candidate);
    }
    status = GCANVAS_FONT_INVALID_DATA;
    if (best == NULL) goto cleanup;
    postscript = CTFontCopyPostScriptName(best);
    url = CTFontCopyAttribute(best, kCTFontURLAttribute);
    if (postscript == NULL || url == NULL || CFGetTypeID(url) != CFURLGetTypeID()) goto cleanup;
    if (!CFStringGetCString(postscript, out->postscript, (CFIndex)sizeof(out->postscript), kCFStringEncodingUTF8) ||
        !CFURLGetFileSystemRepresentation((CFURLRef)url, true, (UInt8 *)out->path, (CFIndex)sizeof(out->path))) {
        status = GCANVAS_FONT_CAPACITY_EXCEEDED; goto cleanup;
    }
    if (out->path[0] == '\0' || out->postscript[0] == '\0') goto cleanup;
    out->index = UINT32_MAX;
    status = GCANVAS_FONT_OK;
cleanup:
    if (url != NULL) CFRelease(url);
    if (postscript != NULL) CFRelease(postscript);
    if (best != NULL) CFRelease(best);
    if (matches != NULL) CFRelease(matches);
    if (query != NULL) CFRelease(query);
    if (mandatory != NULL) CFRelease(mandatory);
    if (attributes != NULL) CFRelease(attributes);
    if (families != NULL) CFRelease(families);
    if (requested != NULL) CFRelease(requested);
    return status;
}
