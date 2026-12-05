#include "ime_win32.hpp"
#include "native_callback_error_state.hpp"
#include "window_listener_state.hpp"

#include <imm.h>

#include <algorithm>
#include <array>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace gcanvas::detail
{
    namespace
    {
        constexpr UINT_PTR subclass_id = 1;

        class ImmContext final
        {
        public:
            explicit ImmContext(HWND window) : window_(window), context_(ImmGetContext(window))
            {
                if (!context_)
                    throw std::runtime_error("ImmGetContext failed");
            }
            ~ImmContext() noexcept
            {
                if (context_ && !ImmReleaseContext(window_, context_))
                    std::terminate();
            }
            ImmContext(const ImmContext&) = delete;
            ImmContext& operator=(const ImmContext&) = delete;
            HIMC get() const noexcept { return context_; }
            void release()
            {
                const HIMC context = std::exchange(context_, nullptr);
                if (!ImmReleaseContext(window_, context))
                    throw std::runtime_error("ImmReleaseContext failed");
            }
        private:
            HWND window_;
            HIMC context_;
        };

        std::string to_utf8(std::wstring_view text)
        {
            if (text.empty())
                return {};
            if (text.size() > maximum_text_input_bytes / sizeof(wchar_t))
                throw std::length_error("IMM text exceeds the UTF-16 byte limit");
            if (text.find(L'\0') != std::wstring_view::npos)
                throw std::invalid_argument("IMM text contains NUL");
            const int units = static_cast<int>(text.size());
            const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                                                units, nullptr, 0, nullptr, nullptr);
            if (size <= 0)
                throw std::runtime_error("IMM UTF-16 conversion failed");
            if (static_cast<std::size_t>(size) > maximum_text_input_bytes)
                throw std::length_error("IMM text exceeds the UTF-8 byte limit");
            std::string result(static_cast<std::size_t>(size), '\0');
            if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), units,
                                    result.data(), size, nullptr, nullptr) != size)
                throw std::runtime_error("IMM UTF-8 conversion failed");
            return result;
        }

        bool preserves_keyboard_state()
        {
            // Check the actual build number, independent of the host application's manifest.
            static const bool supported = [] {
                using VersionQuery = LONG(WINAPI*)(OSVERSIONINFOW*);
                const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
                const auto query = ntdll ? reinterpret_cast<VersionQuery>(
                                               GetProcAddress(ntdll, "RtlGetVersion"))
                                         : nullptr;
                OSVERSIONINFOW version{};
                version.dwOSVersionInfoSize = sizeof(version);
                return query && query(&version) == 0 &&
                       (version.dwMajorVersion > 10 ||
                        (version.dwMajorVersion == 10 && version.dwBuildNumber >= 14393));
            }();
            return supported;
        }

        constexpr bool printable_bmp_character(unsigned int unit)
        {
            return unit >= 0x20 && !(unit >= 0x7f && unit < 0xa0) &&
                   !(unit >= 0xd800 && unit <= 0xdfff) &&
                   !(unit >= 0xfdd0 && unit <= 0xfdef) && unit < 0xfffe;
        }

        constexpr unsigned int shift_only = 0x0100;

        unsigned int native_key_for_character(wchar_t character, HKL layout)
        {
            return static_cast<unsigned short>(VkKeyScanExW(character, layout));
        }

        wchar_t unambiguous_shifted_character(UINT vk, HKL layout)
        {
            struct ReverseShiftMap
            {
                HKL layout = nullptr;
                std::array<wchar_t, 256> characters{};
            };
            thread_local ReverseShiftMap map;
            if (map.layout != layout)
            {
                constexpr wchar_t ambiguous = L'\uffff';
                map.characters.fill(0);
                for (unsigned int unit = 0x20; unit < 0xfffe; ++unit)
                {
                    if (!printable_bmp_character(unit))
                        continue;
                    const auto character = static_cast<wchar_t>(unit);
                    const auto key = native_key_for_character(character, layout);
                    if ((key & 0xff00) == shift_only)
                    {
                        auto& entry = map.characters[key & 0xff];
                        entry = entry ? ambiguous : character;
                    }
                }
                map.layout = layout;
            }
            return map.characters[vk];
        }

        std::wstring read_composition(HIMC context, DWORD index)
        {
            const LONG bytes = ImmGetCompositionStringW(context, index, nullptr, 0);
            if (bytes < 0)
                throw std::runtime_error("ImmGetCompositionStringW size failed: " +
                                         std::to_string(bytes));
            if (bytes % sizeof(wchar_t) != 0)
                throw std::runtime_error("invalid IMM UTF-16 byte count");
            if (static_cast<std::size_t>(bytes) > maximum_text_input_bytes)
                throw std::length_error("IMM composition exceeds the byte limit");
            if (bytes == 0)
                return {};
            std::wstring text(static_cast<std::size_t>(bytes) / sizeof(wchar_t), L'\0');
            const LONG read = ImmGetCompositionStringW(context, index, text.data(),
                                                       static_cast<DWORD>(bytes));
            if (read != bytes)
                throw std::runtime_error("ImmGetCompositionStringW read failed: " +
                                         std::to_string(read));
            return text;
        }

        template<class T>
        std::vector<T> read_metadata(HIMC context, DWORD index, std::size_t max_count)
        {
            const LONG bytes = ImmGetCompositionStringW(context, index, nullptr, 0);
            if (bytes == IMM_ERROR_NODATA || bytes == 0)
                return {};
            if (bytes < 0 || static_cast<std::size_t>(bytes) % sizeof(T) != 0 ||
                static_cast<std::size_t>(bytes) / sizeof(T) > max_count)
                throw std::runtime_error("invalid IMM metadata size");
            std::vector<T> values(static_cast<std::size_t>(bytes) / sizeof(T));
            if (ImmGetCompositionStringW(context, index, values.data(),
                                         static_cast<DWORD>(bytes)) != bytes)
                throw std::runtime_error("IMM metadata read failed");
            return values;
        }

        composition_attribute decode_attribute(BYTE value)
        {
            switch (value)
            {
            case ATTR_INPUT: return composition_attribute::Input;
            case ATTR_CONVERTED: return composition_attribute::Converted;
            case ATTR_TARGET_CONVERTED: return composition_attribute::TargetConverted;
            case ATTR_TARGET_NOTCONVERTED: return composition_attribute::TargetInput;
            case ATTR_INPUT_ERROR: return composition_attribute::InputError;
            case ATTR_FIXEDCONVERTED: return composition_attribute::FixedConverted;
            default: throw std::invalid_argument("unknown IMM composition attribute");
            }
        }

        std::optional<std::size_t> read_caret(HIMC context, std::wstring_view preedit)
        {
            const LONG position = ImmGetCompositionStringW(context, GCS_CURSORPOS, nullptr, 0);
            if (position == IMM_ERROR_NODATA)
                return std::nullopt;
            if (position < 0)
                throw std::runtime_error("IMM cursor query failed: " + std::to_string(position));
            if (static_cast<std::size_t>(position) > preedit.size())
                throw std::runtime_error("IMM cursor outside composition");
            // IMM reports a Unicode code-unit offset. Strict conversion also
            // rejects a cursor splitting a surrogate pair.
            return to_utf8(preedit.substr(0, static_cast<std::size_t>(position))).size();
        }
    }

    std::string win32_shifted_key_name(HKL layout, int scancode)
    {
        if (!layout || scancode <= 0 || scancode >= 0x200 || !(scancode & 0xff) ||
            !preserves_keyboard_state())
            return {};

        // GLFW encodes E0 scan codes by setting bit 8. MapVirtualKeyExW expects E0 in the high byte.
        const auto native_scan = static_cast<UINT>((scancode & 0xff) |
                                                   ((scancode & 0x100) ? 0xe000 : 0));
        const UINT vk = MapVirtualKeyExW(native_scan, MAPVK_VSC_TO_VK_EX, layout);
        if (!vk || vk >= 256)
            return {};

        BYTE state[256]{};
        state[VK_SHIFT] = 0x80;
        state[VK_LSHIFT] = 0x80;
        wchar_t text[16]{};
        constexpr UINT preserve_state = 1U << 2U;
        const int count = ToUnicodeEx(vk, static_cast<UINT>(scancode), state, text,
                                      static_cast<int>(sizeof(text) / sizeof(text[0])),
                                      preserve_state, layout);
        if (count <= 0)
            return {};

        // Even in read-only mode the forward query can incorporate a pending dead key.
        // Verify the result against the reverse layout mapping. On a mismatch, use the
        // unique Shift-only BMP mapping if there is one. The forward query above excludes
        // dead keys, which VkKeyScanExW can also report as valid reverse mappings.
        wchar_t character = text[0];
        if (count != 1 || !printable_bmp_character(character) ||
            native_key_for_character(character, layout) != (shift_only | vk))
            character = unambiguous_shifted_character(vk, layout);

        return printable_bmp_character(character) ? to_utf8(std::wstring_view(&character, 1))
                                                   : std::string{};
    }

    std::vector<composition_clause> decode_imm_clauses(
        std::wstring_view preedit, const std::vector<BYTE>& attributes,
        const std::vector<DWORD>& boundaries)
    {
        if (!attributes.empty() && attributes.size() != preedit.size())
            throw std::invalid_argument("IMM attributes do not match UTF-16 preedit");
        if (!boundaries.empty() && (boundaries.front() != 0 ||
            boundaries.back() != preedit.size() ||
            boundaries.size() > maximum_composition_clauses + 1))
            throw std::invalid_argument("invalid IMM clause boundaries");
        if (preedit.empty())
        {
            if (boundaries.size() > 1)
                throw std::invalid_argument("nonempty IMM clauses for empty preedit");
            return {};
        }
        if (attributes.empty() && boundaries.empty())
            return {};
        if (!boundaries.empty() && boundaries.size() < 2)
            throw std::invalid_argument("missing IMM clause end");

        std::vector<composition_clause> result;
        std::size_t byte_offset = 0;
        const auto append = [&](std::size_t begin, std::size_t end) {
            if (end <= begin || end > preedit.size())
                throw std::invalid_argument("unordered IMM clause boundaries");
            if (result.size() == maximum_composition_clauses)
                throw std::length_error("IMM clause limit exceeded");
            composition_attribute attribute = composition_attribute::Unknown;
            if (!attributes.empty())
            {
                attribute = decode_attribute(attributes[begin]);
                for (std::size_t i = begin + 1; i < end; ++i)
                    if (attributes[i] != attributes[begin])
                        throw std::invalid_argument("mixed IMM attributes within clause");
            }
            // Each disjoint slice is strictly converted, including surrogate
            // pair boundaries. Total conversion work is linear in preedit size.
            const auto size = to_utf8(preedit.substr(begin, end - begin)).size();
            if (size > maximum_text_input_bytes - byte_offset)
                throw std::length_error("IMM clause byte limit exceeded");
            result.push_back({byte_offset, byte_offset + size, attribute});
            byte_offset += size;
        };
        if (!boundaries.empty())
        {
            for (std::size_t i = 1; i < boundaries.size(); ++i)
                append(boundaries[i - 1], boundaries[i]);
        }
        else
        {
            // Some IMEs provide attributes but not clause boundaries. The
            // attribute runs are the supplied segmentation in that case.
            std::size_t begin = 0;
            while (begin < attributes.size())
            {
                std::size_t end = begin + 1;
                while (end < attributes.size() && attributes[end] == attributes[begin]) ++end;
                append(begin, end);
                begin = end;
            }
        }
        return result;
    }

    Win32Ime::Win32Ime(HWND window, WindowListenerState& listeners,
                       NativeCallbackErrorState& errors)
        : window_(window), listeners_(listeners), errors_(errors)
    {
        if (!SetWindowSubclass(window_, procedure, subclass_id, reinterpret_cast<DWORD_PTR>(this)))
            throw std::runtime_error("SetWindowSubclass for IMM failed");
    }

    Win32Ime::~Win32Ime() noexcept
    {
        if (window_ && !RemoveWindowSubclass(window_, procedure, subclass_id))
            std::terminate();
    }

    void Win32Ime::synchronize(std::uint64_t owner, POINT caret)
    {
        if (!active_ || cancel_requested_)
            return;
        if (owner != active_)
        {
            // Retain the native session ID until the actual END message.
            // ImmNotifyIME may synchronously enter our subclass again.
            ImmContext context(window_);
            cancel_requested_ = true;
            high_surrogate_ = 0;
            if (!ImmNotifyIME(context.get(), NI_COMPOSITIONSTR, CPS_CANCEL, 0))
                throw std::runtime_error("ImmNotifyIME CPS_CANCEL failed");
            context.release();
            return;
        }
        if (candidate_position_ && candidate_position_->x == caret.x &&
            candidate_position_->y == caret.y)
            return;

        ImmContext context(window_);
        CANDIDATEFORM candidate{};
        candidate.dwIndex = 0;
        candidate.dwStyle = CFS_CANDIDATEPOS;
        candidate.ptCurrentPos = caret;
        if (!ImmSetCandidateWindow(context.get(), &candidate))
            throw std::runtime_error("ImmSetCandidateWindow failed");
        context.release();
        candidate_position_ = caret;
    }

    void Win32Ime::publish(text_input_kind kind, std::string_view text,
                           std::optional<std::size_t> caret,
                           std::vector<composition_clause> clauses)
    {
        listeners_.publish(text_input_event{kind, active_, text, caret, std::move(clauses)});
    }

    void Win32Ime::begin()
    {
        if (active_)
            throw std::logic_error("IMM started an already active composition");
        if (!next_)
            throw std::overflow_error("IMM composition ID space exhausted");
        active_ = next_++;
        candidate_position_.reset();
        publish(text_input_kind::CompositionStart);
    }

    void Win32Ime::finish()
    {
        if (high_surrogate_)
            throw std::runtime_error("incomplete IMM surrogate pair");
        if (!active_)
            return;
        const auto id = std::exchange(active_, 0);
        cancel_requested_ = false;
        candidate_position_.reset();
        listeners_.publish(text_input_event{text_input_kind::CompositionEnd, id, {}});
    }

    void Win32Ime::composition(LPARAM flags)
    {
        if (cancel_requested_)
            return;
        const bool has_result = (flags & GCS_RESULTSTR) != 0;
        // Attribute-, clause- and cursor-only updates describe the same preedit.
        const bool has_preedit = (flags & (GCS_COMPSTR | GCS_CURSORPOS | GCS_COMPATTR | GCS_COMPCLAUSE)) != 0;
        if (!has_result && !has_preedit)
        {
            // With no GCS flags the IME canceled its current preedit.
            if (active_ && flags == 0)
                publish(text_input_kind::CompositionUpdate);
            return;
        }

        if (has_preedit && !active_)
            throw std::logic_error("IMM preedit arrived without a composition start");
        ImmContext context(window_);
        std::string result;
        std::string preedit;
        std::optional<std::size_t> caret;
        std::vector<composition_clause> clauses;
        if (has_result)
            result = to_utf8(read_composition(context.get(), GCS_RESULTSTR));
        if (has_preedit)
        {
            const auto wide = read_composition(context.get(), GCS_COMPSTR);
            preedit = to_utf8(wide);
            caret = read_caret(context.get(), wide);
            const auto attributes = read_metadata<BYTE>(context.get(), GCS_COMPATTR, wide.size());
            const auto boundaries = read_metadata<DWORD>(context.get(), GCS_COMPCLAUSE,
                                                        maximum_composition_clauses + 1);
            clauses = decode_imm_clauses(wide, attributes, boundaries);
        }
        context.release();

        // Consume this message ourselves. Never send a handled GCS_RESULTSTR
        // through the default IME window, which can generate WM_CHAR again.
        if (!result.empty())
            publish(text_input_kind::Commit, result);
        if (has_preedit)
            publish(text_input_kind::CompositionUpdate, preedit, caret, std::move(clauses));
    }

    void Win32Ime::ime_char(WPARAM value)
    {
        if (cancel_requested_)
            return;
        // Some Unicode IMEs deliver the conversion result as WM_IME_CHAR
        // instead of GCS_RESULTSTR. Consume that message directly as well.
        if (value > 0xffffU || value == 0)
            throw std::invalid_argument("invalid Unicode WM_IME_CHAR value");
        const auto unit = static_cast<wchar_t>(value);
        if (unit >= 0xd800 && unit <= 0xdbff)
        {
            if (high_surrogate_)
                throw std::invalid_argument("unexpected IMM high surrogate");
            high_surrogate_ = unit;
            surrogate_owner_ = active_;
            return;
        }
        if (high_surrogate_)
        {
            if (unit < 0xdc00 || unit > 0xdfff || surrogate_owner_ != active_)
                throw std::invalid_argument("invalid IMM surrogate pair");
            const wchar_t pair[] = {std::exchange(high_surrogate_, 0), unit};
            const auto text = to_utf8(std::wstring_view(pair, 2));
            publish(text_input_kind::Commit, text);
            return;
        }
        const auto text = to_utf8(std::wstring_view(&unit, 1));
        publish(text_input_kind::Commit, text);
    }

    LRESULT CALLBACK Win32Ime::procedure(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                         UINT_PTR id, DWORD_PTR data) noexcept
    {
        auto& self = *reinterpret_cast<Win32Ime*>(data);
        if (message == WM_NCDESTROY)
        {
            if (!RemoveWindowSubclass(window, procedure, id))
                std::terminate();
            self.window_ = nullptr;
            return DefSubclassProc(window, message, wp, lp);
        }
        if (message == WM_IME_SETCONTEXT)
        {
            // The application draws preedit; leave the native candidate UI enabled.
            return DefSubclassProc(window, message, wp,
                lp & ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW));
        }
        switch (message)
        {
        case WM_IME_STARTCOMPOSITION:
        case WM_IME_COMPOSITION:
        case WM_IME_ENDCOMPOSITION:
        case WM_IME_CHAR:
            if (!self.errors_.pending())
            {
                try
                {
                    switch (message)
                    {
                    case WM_IME_STARTCOMPOSITION: self.begin(); break;
                    case WM_IME_COMPOSITION: self.composition(lp); break;
                    case WM_IME_ENDCOMPOSITION: self.finish(); break;
                    case WM_IME_CHAR: self.ime_char(wp); break;
                    }
                }
                catch (...)
                {
                    self.errors_.capture_current();
                }
            }
            return 0;
        default:
            return DefSubclassProc(window, message, wp, lp);
        }
    }
}
