#ifndef GCANVAS_CLIPBOARD_MACOS_HPP
#define GCANVAS_CLIPBOARD_MACOS_HPP

#import <AppKit/NSPasteboard.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace gcanvas::detail
{
    // Borrow a real native pasteboard on the main thread, with an autorelease
    // pool supplied by the Window operation (or the native regression).
    std::string read_macos_clipboard(NSPasteboard* board, std::size_t maximum);
    void write_macos_clipboard(NSPasteboard* board, std::string_view text, std::size_t maximum);
}

#endif
