#ifndef GCANVAS_IME_WIN32_HPP
#define GCANVAS_IME_WIN32_HPP

#include "gcanvas/event.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <optional>

namespace gcanvas::detail
{
    class NativeCallbackErrorState;
    class WindowListenerState;

    std::string win32_shifted_key_name(HKL layout, int scancode);

    // Convert the actual IMM Unicode attribute and clause buffers. Both may
    // be absent; nonempty buffers must match the preedit snapshot.
    std::vector<composition_clause> decode_imm_clauses(
        std::wstring_view preedit, const std::vector<BYTE>& attributes,
        const std::vector<DWORD>& boundaries);

    // The native HWND and borrowed event owner outlive the subclass.
    // Construct, dispatch and destroy on the HWND's owner thread.
    class Win32Ime final
    {
    public:
        Win32Ime(HWND window, WindowListenerState& listeners, NativeCallbackErrorState& errors);
        ~Win32Ime() noexcept;
        Win32Ime(const Win32Ime&) = delete;
        Win32Ime& operator=(const Win32Ime&) = delete;

        std::uint64_t active_id() const noexcept { return active_; }
        void synchronize(std::uint64_t owner, POINT caret);

    private:
        static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                          UINT_PTR id, DWORD_PTR data) noexcept;
        void begin();
        void finish();
        void composition(LPARAM flags);
        void ime_char(WPARAM value);
        void publish(text_input_kind kind, std::string_view text = {},
                     std::optional<std::size_t> caret = std::nullopt,
                     std::vector<composition_clause> clauses = {});

        HWND window_;
        WindowListenerState& listeners_;
        NativeCallbackErrorState& errors_;
        std::uint64_t next_ = 1;
        std::uint64_t active_ = 0;
        bool cancel_requested_ = false;
        std::optional<POINT> candidate_position_;
        wchar_t high_surrogate_ = 0;
        std::uint64_t surrogate_owner_ = 0;
    };
}

#endif // GCANVAS_IME_WIN32_HPP
