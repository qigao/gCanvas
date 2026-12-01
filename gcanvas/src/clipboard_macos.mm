#include "clipboard_macos.hpp"
#include "gcanvas/window.hpp"
#include "utf8.hpp"

#import <AppKit/NSPasteboardItem.h>
#import <Foundation/Foundation.h>

#include <limits>
#include <new>
#include <stdexcept>

namespace gcanvas::detail
{
    namespace
    {
        void admit_clipboard(NSPasteboard* board, std::size_t maximum)
        {
            if (![NSThread isMainThread])
                throw std::logic_error("macOS clipboard requires the Window owner (main) thread");
            if (maximum == 0 || maximum >= static_cast<std::size_t>(std::numeric_limits<int>::max()))
                throw std::invalid_argument("invalid clipboard text limit");
            if (board == nil)
                throw std::runtime_error("native macOS pasteboard unavailable");
        }

        void validate_text(std::string_view text)
        {
            visit_utf8(text, [](char32_t codepoint) {
                if (codepoint == U'\0')
                    throw std::invalid_argument("clipboard text contains NUL");
            });
        }
    }

    std::string read_macos_clipboard(NSPasteboard* board, std::size_t maximum)
    {
        admit_clipboard(board, maximum);
        if ([board availableTypeFromArray:@[NSPasteboardTypeString]] == nil)
            return {};

        NSData* data = [board dataForType:NSPasteboardTypeString];
        if (data == nil)
            throw std::runtime_error("NSPasteboard dataForType failed");
        const auto size = static_cast<std::size_t>(data.length);
        if (size > maximum)
            throw std::length_error("clipboard text exceeds limit");
        if (size == 0)
            return {};

        const std::string_view text(static_cast<const char*>(data.bytes), size);
        validate_text(text);
        return std::string(text);
    }

    void write_macos_clipboard(NSPasteboard* board, std::string_view text, std::size_t maximum)
    {
        admit_clipboard(board, maximum);
        if (text.size() > maximum)
            throw std::length_error("clipboard text exceeds limit");
        validate_text(text);

        // All local validation/allocation precedes mutation of native state.
        NSData* data = text.empty() ? [NSData data] :
            [NSData dataWithBytes:text.data() length:text.size()];
        NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
        if (data == nil || item == nil)
            throw std::bad_alloc();
        if (![item setData:data forType:NSPasteboardTypeString])
            throw std::runtime_error("NSPasteboardItem setData failed");
        NSArray* items = @[item];
        [board clearContents];
        if (![board writeObjects:items])
            throw std::runtime_error("NSPasteboard writeObjects failed");
    }
}

namespace gcanvas
{
    std::string Window::read_clipboard_text(std::size_t maximum)
    {
        @autoreleasepool
        {
            return detail::read_macos_clipboard([NSPasteboard generalPasteboard], maximum);
        }
    }

    void Window::write_clipboard_text(std::string_view text, std::size_t maximum)
    {
        @autoreleasepool
        {
            detail::write_macos_clipboard([NSPasteboard generalPasteboard], text, maximum);
        }
    }
}
