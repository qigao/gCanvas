#include "clipboard_macos.hpp"

#import <AppKit/AppKit.h>
#include <stdexcept>
#include <string>

namespace
{
    class NativeBoard
    {
    public:
        NativeBoard() : board_([NSPasteboard pasteboardWithUniqueName])
        {
            if (board_ == nil)
                throw std::runtime_error("native test pasteboard unavailable");
        }
        ~NativeBoard() { [board_ releaseGlobally]; }
        NativeBoard(const NativeBoard&) = delete;
        NativeBoard& operator=(const NativeBoard&) = delete;
        NSPasteboard* get() const noexcept { return board_; }
    private:
        NSPasteboard* board_;
    };
}

int main()
{
    @autoreleasepool
    {
        // Use a real isolated pasteboard, never an in-process fake or the
        // user's global clipboard. Both native and production APIs exercise
        // the same system service and text representation.
        NativeBoard owner;
        NSPasteboard* board = owner.get();
        [board clearContents];
        if (!gcanvas::detail::read_macos_clipboard(board, 1024).empty())
            return 1;

        const std::string text = "gCanvas \xe4\xb8\xad\xf0\x9f\x98\x80";
        gcanvas::detail::write_macos_clipboard(board, text, 1024);
        NSString* native = [board stringForType:NSPasteboardTypeString];
        if (native == nil || std::string([native UTF8String]) != text ||
            gcanvas::detail::read_macos_clipboard(board, 1024) != text)
            return 2;

        bool bounded = false;
        try { (void)gcanvas::detail::read_macos_clipboard(board, 1); }
        catch (const std::length_error&) { bounded = true; }
        if (!bounded) return 3;

        bounded = false;
        try { gcanvas::detail::write_macos_clipboard(board, text, 1); }
        catch (const std::length_error&) { bounded = true; }
        if (!bounded) return 4;
        bool invalid = false;
        try { gcanvas::detail::write_macos_clipboard(board, "\xc0\xaf", 1024); }
        catch (const std::range_error&) { invalid = true; }
        if (!invalid) return 5;
        invalid = false;
        try { gcanvas::detail::write_macos_clipboard(board, std::string_view("a\0b", 3), 1024); }
        catch (const std::invalid_argument&) { invalid = true; }
        if (!invalid || gcanvas::detail::read_macos_clipboard(board, 1024) != text)
            return 6;

        [board clearContents];
        if (![board setString:@"native input" forType:NSPasteboardTypeString] ||
            gcanvas::detail::read_macos_clipboard(board, 1024) != "native input")
            return 7;
        gcanvas::detail::write_macos_clipboard(board, "", 1024);
        if (!gcanvas::detail::read_macos_clipboard(board, 1024).empty())
            return 8;
    }
    return 0;
}
