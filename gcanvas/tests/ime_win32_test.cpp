#include "ime_win32.hpp"
#include "native_callback_error_state.hpp"
#include "window_listener_state.hpp"
#include <imm.h>

#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include "tinytest.hpp"

namespace
{
    int ordinary_chars = 0;

    LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
    {
        if (message == WM_CHAR)
        {
            ++ordinary_chars;
            return 0;
        }
        return DefWindowProcW(window, message, wp, lp);
    }

    class NativeWindow
    {
    public:
        NativeWindow()
        {
            WNDCLASSW cls{};
            cls.lpfnWndProc = window_proc;
            cls.hInstance = GetModuleHandleW(nullptr);
            cls.lpszClassName = L"gCanvasImeNativeTest";
            if (!RegisterClassW(&cls))
                check(false, "%s", (std::string("RegisterClassW failed")).c_str());
            window_ = CreateWindowExW(0, cls.lpszClassName, L"IME native regression",
                                       WS_POPUP, 0, 0, 64, 64, nullptr, nullptr,
                                       cls.hInstance, nullptr);
            if (!window_)
                check(false, "%s", (std::string("CreateWindowExW failed")).c_str());
        }
        ~NativeWindow()
        {
            DestroyWindow(window_);
            UnregisterClassW(L"gCanvasImeNativeTest", GetModuleHandleW(nullptr));
        }
        HWND get() const { return window_; }
    private:
        HWND window_;
    };

    class NativeImmContext
    {
    public:
        explicit NativeImmContext(HWND window) : window_(window), context_(ImmCreateContext())
        {
            if (!context_)
                check(false, "%s", (std::string("ImmCreateContext failed")).c_str());
            previous_ = ImmAssociateContext(window_, context_);
        }
        ~NativeImmContext()
        {
            ImmAssociateContext(window_, previous_);
            ImmDestroyContext(context_);
        }
        HIMC get() const { return context_; }
    private:
        HWND window_;
        HIMC context_;
        HIMC previous_;
    };

    void verify_shifted_key_layout()
    {
        // Exercise the real layout of this test's owner thread. ToUnicodeEx
        // accepts a supplied HKL, but the pending composition must also be
        // qualified on the active input locale. Never inject desktop input.
        const HKL original = GetKeyboardLayout(0);
        struct RestoreLayout
        {
            HKL original;
            ~RestoreLayout()
            {
                if (GetKeyboardLayout(0) != original)
                    ActivateKeyboardLayout(original, 0);
            }
        } restore{original};
        const auto activate = [](const wchar_t* id) {
            const HKL layout = LoadKeyboardLayoutW(id, KLF_ACTIVATE | KLF_NOTELLSHELL);
            if (!layout)
                check(false, "%s", (std::string("native test keyboard layout unavailable")).c_str());
            if (GetKeyboardLayout(0) != layout &&
                !ActivateKeyboardLayout(layout, 0))
                check(false, "%s", (std::string("native test keyboard layout activation failed")).c_str());
            if (GetKeyboardLayout(0) != layout)
                check(false, "%s", (std::string("native test keyboard layout not active")).c_str());
            return layout;
        };
        const HKL international = activate(L"00020409");

        BYTE unmodified[256]{};
        wchar_t text[16]{};
        const auto seed_acute = [&] {
            const int count = ToUnicodeEx(VK_OEM_7, 0x28, unmodified, text, 16, 0, international);
            if (count >= 0)
            {
                std::fprintf(stderr, "acute seed: count=%d first=U+%04X\n", count,
                             static_cast<unsigned int>(text[0]));
                check(false, "%s", (std::string("native US International acute dead key missing")).c_str());
            }
        };
        const auto require_acute_a = [&](const char* stage) {
            const int count = ToUnicodeEx('A', 0x1e, unmodified, text, 16, 0, international);
            if (count != 1 || text[0] != L'\x00e1')
            {
                std::fprintf(stderr, "%s: count=%d UTF-16=[%04X %04X] HKL=%p active=%p\n",
                    stage, count, static_cast<unsigned int>(text[0]),
                    static_cast<unsigned int>(text[1]), static_cast<void*>(international),
                    static_cast<void*>(GetKeyboardLayout(0)));
                check(false, "%s", (std::string(stage)).c_str());
            }
        };

        // Establish the real native composition before involving gCanvas.
        seed_acute();
        require_acute_a("native acute+A baseline failed");

        // Exercise the cold path with a pending dead key. The forward query
        // can see it, so verify that only the direct layout name is reported.
        seed_acute();
        const auto shifted = gcanvas::detail::win32_shifted_key_name(international, 0x1e);
        if (GetKeyboardLayout(0) != international)
            check(false, "%s", (std::string("Shift-only query changed the active keyboard layout")).c_str());
        require_acute_a("GUI dead key changed during Shift-only query");
        if (shifted != "A")
            check(false, "%s", (std::string("Shift-only query returned composed text for Shift+A")).c_str());

        seed_acute();
        const auto shifted_q = gcanvas::detail::win32_shifted_key_name(international, 0x10);
        require_acute_a("GUI dead key changed during Shift+Q query");
        if (shifted_q != "Q")
            check(false, "%s", (std::string("Shift-only query returned the dead key prefix for Shift+Q")).c_str());

        const auto punctuation = gcanvas::detail::win32_shifted_key_name(international, 0x02);
        const auto dead = gcanvas::detail::win32_shifted_key_name(international, 0x28);
        const auto function = gcanvas::detail::win32_shifted_key_name(international, 0x3b);
        if (punctuation != "!" || !dead.empty() || !function.empty() ||
            !gcanvas::detail::win32_shifted_key_name(international, -1).empty())
        {
            std::fprintf(stderr, "Shift names: punctuation='%s' dead='%s' function='%s'\n",
                         punctuation.c_str(), dead.c_str(), function.c_str());
            check(false, "%s", (std::string("native Shift-only punctuation/dead/function key mismatch")).c_str());
        }

        const HKL us = activate(L"00000409");
        if (us == international ||
            gcanvas::detail::win32_shifted_key_name(us, 0x28) != "\"")
            check(false, "%s", (std::string("Shift-only query did not use the native US layout")).c_str());
        if (activate(L"00020409") != international ||
            !gcanvas::detail::win32_shifted_key_name(international, 0x28).empty())
            check(false, "%s", (std::string("Shift-only query did not restore the international layout")).c_str());
    }

    struct Record
    {
        gcanvas::text_input_kind kind;
        std::uint64_t id;
        std::string text;
        std::optional<std::size_t> caret;
    };
}

suite("gcanvas win32 ime") {
    it("drives the Win32 input method editor") {

    using Kind = gcanvas::text_input_kind;
    using Attr = gcanvas::composition_attribute;
    // Exercise the actual native decoder with BMP + supplementary Unicode.
    const std::wstring preedit{static_cast<wchar_t>(0x4e2d),
        static_cast<wchar_t>(0xd83d), static_cast<wchar_t>(0xde42)};
    const auto clauses = gcanvas::detail::decode_imm_clauses(preedit,
        {ATTR_CONVERTED, ATTR_TARGET_NOTCONVERTED, ATTR_TARGET_NOTCONVERTED}, {0, 1, 3});
    if (clauses.size() != 2 || clauses[0].begin != 0 || clauses[0].end != 3 ||
        clauses[0].attribute != Attr::Converted || clauses[1].begin != 3 ||
        clauses[1].end != 7 || clauses[1].attribute != Attr::TargetInput)
check(false, "unsatisfied scenario guard");
    try {
        gcanvas::detail::decode_imm_clauses(preedit, {}, {0, 2, 3});
check(false, "unsatisfied scenario guard");
    } catch (const std::runtime_error&) {
        // A clause may not split a UTF-16 surrogate pair.
    }
    NativeWindow window;
    verify_shifted_key_layout();
    NativeImmContext native_context(window.get());
    auto listeners = std::make_shared<gcanvas::detail::WindowListenerState>();
    gcanvas::detail::NativeCallbackErrorState errors;
    std::vector<Record> records;
    auto subscription = listeners->subscribe_text([&](gcanvas::text_input_event event) {
        records.push_back({event.kind, event.composition_id, std::string(event.text),
                           event.composition_caret});
    });
    {
        gcanvas::detail::Win32Ime ime(window.get(), *listeners, errors);
        const auto send = [&](UINT message, WPARAM wp = 0, LPARAM lp = 0) {
            SendMessageW(window.get(), message, wp, lp);
            errors.rethrow_pending();
        };
        send(WM_IME_STARTCOMPOSITION);
        const auto first = ime.active_id();
        check(!(!first));
        ime.synchronize(first, POINT{17, 29});
        CANDIDATEFORM candidate{};
        if (!ImmGetCandidateWindow(native_context.get(), 0, &candidate) ||
            candidate.dwStyle != CFS_CANDIDATEPOS ||
            candidate.ptCurrentPos.x != 17 || candidate.ptCurrentPos.y != 29)
check(false, "unsatisfied scenario guard");
        ime.synchronize(first, POINT{35, 44});
        if (!ImmGetCandidateWindow(native_context.get(), 0, &candidate) ||
            candidate.ptCurrentPos.x != 35 || candidate.ptCurrentPos.y != 44)
check(false, "unsatisfied scenario guard");
        send(WM_IME_CHAR, 0x4e2d);
        send(WM_IME_CHAR, 0xd83d);
        send(WM_IME_CHAR, 0xde42);
        send(WM_IME_ENDCOMPOSITION);
        check(!(records.size() != 4 || ordinary_chars != 0 || ime.active_id() != 0));
        if (records[0].kind != Kind::CompositionStart || records[0].id != first ||
            records[1].kind != Kind::Commit || records[1].id != first ||
            records[1].text != "\xe4\xb8\xad" ||
            records[2].kind != Kind::Commit || records[2].id != first ||
            records[2].text != "\xf0\x9f\x99\x82" ||
            records[3].kind != Kind::CompositionEnd || records[3].id != first)
check(false, "unsatisfied scenario guard");

        send(WM_IME_STARTCOMPOSITION);
        const auto second = ime.active_id();
        send(WM_IME_COMPOSITION, 0, 0);
        send(WM_IME_ENDCOMPOSITION);
        if (second <= first || records.size() != 7 ||
            records[5].kind != Kind::CompositionUpdate || records[5].id != second ||
            !records[5].text.empty() || records[5].caret.has_value() ||
            records[6].kind != Kind::CompositionEnd || records[6].caret.has_value())
check(false, "unsatisfied scenario guard");

        send(WM_IME_CHAR, 0x6587);
        if (records.size() != 8 || records.back().kind != Kind::Commit ||
            records.back().id != 0 || records.back().text != "\xe6\x96\x87")
check(false, "unsatisfied scenario guard");
        send(WM_CHAR, 'a');
        check(!(ordinary_chars != 1 || records.size() != 8));
    }

    // Native subclass retirement: the real HWND no longer dispatches to the
    // released adapter. Ordinary window messages still reach its owner.
    SendMessageW(window.get(), WM_IME_STARTCOMPOSITION, 0, 0);
    SendMessageW(window.get(), WM_CHAR, 'b', 0);
    errors.rethrow_pending();
    check(ordinary_chars == 2 && records.size() == 8,
          "ordinary characters and records survive subclass retirement");
    }
}
