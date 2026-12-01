// SPDX-License-Identifier: Apache-2.0
// Adapted from qigao/clearTTY@7318a47a, with modified ownership and physical validation.
#include "internal.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/* One descriptor supplies file type, size, bytes and EOF. */
gcanvas_font_status font_native_discover(gcanvas_font_allocator allocator,
    font_name family, uint32_t weight, gcanvas_font_asset *out) {
    native_face native = {0};
    gcanvas_font_status status = native_select(family, weight, &native);
    if (status != GCANVAS_FONT_OK) return status;
    int fd;
    do { fd = open(native.path, O_RDONLY | O_CLOEXEC | O_NONBLOCK); } while (fd < 0 && errno == EINTR);
    if (fd < 0) return GCANVAS_FONT_IO_ERROR;
    struct stat info;
    int queried;
    do { queried = fstat(fd, &info); } while (queried != 0 && errno == EINTR);
    gcanvas_font_asset asset = {0};
    if (queried != 0 || !S_ISREG(info.st_mode)) status = GCANVAS_FONT_IO_ERROR;
    else if (info.st_size <= 0) status = GCANVAS_FONT_INVALID_DATA;
    else if ((uintmax_t)info.st_size > GCANVAS_FONT_SOURCE_BYTES) status = GCANVAS_FONT_CAPACITY_EXCEEDED;
    else {
        status = font_allocate(allocator, (size_t)info.st_size, &asset);
        size_t offset = 0;
        while (status == GCANVAS_FONT_OK && offset < asset.size) {
            size_t remaining = asset.size - offset;
            size_t chunk = remaining > 1024u * 1024u ? 1024u * 1024u : remaining;
            ssize_t n;
            do { n = read(fd, (unsigned char *)asset.data + offset, chunk); } while (n < 0 && errno == EINTR);
            if (n <= 0) status = GCANVAS_FONT_IO_ERROR;
            else offset += (size_t)n;
        }
        if (status == GCANVAS_FONT_OK) {
            unsigned char extra;
            ssize_t n;
            do { n = read(fd, &extra, 1); } while (n < 0 && errno == EINTR);
            if (n != 0) status = GCANVAS_FONT_IO_ERROR;
        }
    }
    if (close(fd) != 0 && status == GCANVAS_FONT_OK) status = GCANVAS_FONT_IO_ERROR;
    if (status == GCANVAS_FONT_OK)
        status = font_select(&asset, weight, native.index, native.postscript, NULL, 0);
    if (status == GCANVAS_FONT_OK) *out = asset;
    else gcanvas_font_asset_destroy(&asset);
    return status;
}
