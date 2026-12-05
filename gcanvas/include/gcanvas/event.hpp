#ifndef GCANVAS_EVENT_HPP
#define GCANVAS_EVENT_HPP

#include "gcanvas.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gcanvas
{
    typedef enum mouse_button
    {
        MOUSE_BUTTON_1,
        MOUSE_BUTTON_2,
        MOUSE_BUTTON_3,
        MOUSE_BUTTON_4,
        MOUSE_BUTTON_5,
        MOUSE_BUTTON_6,
        MOUSE_BUTTON_7,
        MOUSE_BUTTON_8,
        MOUSE_BUTTON_LAST = MOUSE_BUTTON_8,
        MOUSE_BUTTON_LEFT = MOUSE_BUTTON_1,
        MOUSE_BUTTON_RIGHT = MOUSE_BUTTON_2,
        MOUSE_BUTTON_MIDDL = MOUSE_BUTTON_3,
        MOUSE_BUTTON_UNDEFINED
    } mouse_button;

    typedef enum input_action
    {
        ACTION_RELEASE = 0,
        ACTION_PRESS = 1,
        ACTION_REPEAT = 2,
    } input_action;

    // Preserve the native int bitmask, including bits rejected by consumers.
    typedef enum mouse_mod : int
    {
        MOUSE_MOD_SHIFT = 0x0001,
        MOUSE_MOD_CONTROL = 0x0002,
        MOUSE_MOD_ALT = 0x0004,
        MOUSE_MOD_SUPER = 0x0008,
        MOUSE_MOD_CAPS_LOCK = 0x0010,
        MOUSE_MOD_NUM_LOCK = 0x0020,
    } mouse_mod;

    typedef enum keyboard_key
    {
        KEY_UNKNOWN = -1,
        KEY_SPACE = 32,
        KEY_APOSTROPHE = 39, /* ' */
        KEY_COMMA = 44,      /* , */
        KEY_MINUS = 45,      /* - */
        KEY_PERIOD = 46,     /* . */
        KEY_SLASH = 47,      /* / */
        KEY_0 = 48,
        KEY_1 = 49,
        KEY_2 = 50,
        KEY_3 = 51,
        KEY_4 = 52,
        KEY_5 = 53,
        KEY_6 = 54,
        KEY_7 = 55,
        KEY_8 = 56,
        KEY_9 = 57,
        KEY_SEMICOLON = 59, /* ; */
        KEY_EQUAL = 61,     /* = */
        KEY_A = 65,
        KEY_B = 66,
        KEY_C = 67,
        KEY_D = 68,
        KEY_E = 69,
        KEY_F = 70,
        KEY_G = 71,
        KEY_H = 72,
        KEY_I = 73,
        KEY_J = 74,
        KEY_K = 75,
        KEY_L = 76,
        KEY_M = 77,
        KEY_N = 78,
        KEY_O = 79,
        KEY_P = 80,
        KEY_Q = 81,
        KEY_R = 82,
        KEY_S = 83,
        KEY_T = 84,
        KEY_U = 85,
        KEY_V = 86,
        KEY_W = 87,
        KEY_X = 88,
        KEY_Y = 89,
        KEY_Z = 90,
        KEY_LEFT_BRACKET = 91,  /* [ */
        KEY_BACKSLASH = 92,     /* \ */
        KEY_RIGHT_BRACKET = 93, /* ] */
        KEY_GRAVE_ACCENT = 96,  /* ` */
        KEY_WORLD_1 = 161,      /* non-US #1 */
        KEY_WORLD_2 = 162,      /* non-US #2 */
        KEY_ESCAPE = 256,
        KEY_ENTER = 257,
        KEY_TAB = 258,
        KEY_BACKSPACE = 259,
        KEY_INSERT = 260,
        KEY_DELETE = 261,
        KEY_RIGHT = 262,
        KEY_LEFT = 263,
        KEY_DOWN = 264,
        KEY_UP = 265,
        KEY_PAGE_UP = 266,
        KEY_PAGE_DOWN = 267,
        KEY_HOME = 268,
        KEY_END = 269,
        KEY_CAPS_LOCK = 280,
        KEY_SCROLL_LOCK = 281,
        KEY_NUM_LOCK = 282,
        KEY_PRINT_SCREEN = 283,
        KEY_PAUSE = 284,
        KEY_F1 = 290,
        KEY_F2 = 291,
        KEY_F3 = 292,
        KEY_F4 = 293,
        KEY_F5 = 294,
        KEY_F6 = 295,
        KEY_F7 = 296,
        KEY_F8 = 297,
        KEY_F9 = 298,
        KEY_F10 = 299,
        KEY_F11 = 300,
        KEY_F12 = 301,
        KEY_F13 = 302,
        KEY_F14 = 303,
        KEY_F15 = 304,
        KEY_F16 = 305,
        KEY_F17 = 306,
        KEY_F18 = 307,
        KEY_F19 = 308,
        KEY_F20 = 309,
        KEY_F21 = 310,
        KEY_F22 = 311,
        KEY_F23 = 312,
        KEY_F24 = 313,
        KEY_F25 = 314,
        KEY_KP_0 = 320,
        KEY_KP_1 = 321,
        KEY_KP_2 = 322,
        KEY_KP_3 = 323,
        KEY_KP_4 = 324,
        KEY_KP_5 = 325,
        KEY_KP_6 = 326,
        KEY_KP_7 = 327,
        KEY_KP_8 = 328,
        KEY_KP_9 = 329,
        KEY_KP_DECIMAL = 330,
        KEY_KP_DIVIDE = 331,
        KEY_KP_MULTIPLY = 332,
        KEY_KP_SUBTRACT = 333,
        KEY_KP_ADD = 334,
        KEY_KP_ENTER = 335,
        KEY_KP_EQUAL = 336,
        KEY_LEFT_SHIFT = 340,
        KEY_LEFT_CONTROL = 341,
        KEY_LEFT_ALT = 342,
        KEY_LEFT_SUPER = 343,
        KEY_RIGHT_SHIFT = 344,
        KEY_RIGHT_CONTROL = 345,
        KEY_RIGHT_ALT = 346,
        KEY_RIGHT_SUPER = 347,
        KEY_MENU = 348,
        KEY_LAST = KEY_MENU
    } keyboard_key;

    // Preserve the native int bitmask, including bits rejected by consumers.
    typedef enum keyboard_mod : int
    {
        KEY_MOD_SHIFT = 0x0001,
        KEY_MOD_CONTROL = 0x0002,
        KEY_MOD_ALT = 0x0004,
        KEY_MOD_SUPER = 0x0008,
        KEY_MOD_CAPS_LOCK = 0x0010,
        KEY_MOD_NUM_LOCK = 0x0020,
    } keyboard_mod;

    struct GCANVAS_API resize_event
    {
        // Logical canvas dimensions, never framebuffer pixel dimensions.
        int width;
        int height;
    };

    struct GCANVAS_API scroll_event
    {
        double xoffset;
        double yoffset;
    };

    struct GCANVAS_API mouse_move_event
    {
        // Logical coordinates relative to the window content origin.
        double x;
        double y;
    };

    struct GCANVAS_API mouse_button_event
    {
        mouse_button button;
        input_action action;
        mouse_mod mods;
        // Logical coordinates relative to the window content origin.
        double x;
        double y;
    };

    struct GCANVAS_API key_event
    {
        keyboard_key key;
        int scancode;
        input_action action;
        keyboard_mod mods;
        // Owned UTF-8 layout key name; empty when no printable name exists.
        // This is key identity, never committed text or a shifted character.
        std::string key_name{};
        // Native Shift-only layout translation, empty when not provided.
        // Win32 requires a verifiable, single-character Shift mapping.
        // This describes the key, not a committed character.
        std::string shifted_key_name{};
        // Window-local native press/repeat scope ID; zero when unavailable.
        std::uint64_t key_input_id = 0;

        // Reference character of this physical key on the standard US
        // PC-101 layout. GLFW 3.4 defines these tokens by physical position,
        // not the current keyboard layout. Zero means no printable PC-101
        // identity; preserve keypad, international and functional tokens.
        constexpr std::uint32_t base_layout_key() const noexcept
        {
            if (key >= KEY_A && key <= KEY_Z)
                return static_cast<std::uint32_t>(key - KEY_A + U'a');
            if (key >= KEY_0 && key <= KEY_9)
                return static_cast<std::uint32_t>(key - KEY_0 + U'0');
            switch (key)
            {
            case KEY_SPACE: return U' ';
            case KEY_APOSTROPHE: return U'\'';
            case KEY_COMMA: return U',';
            case KEY_MINUS: return U'-';
            case KEY_PERIOD: return U'.';
            case KEY_SLASH: return U'/';
            case KEY_SEMICOLON: return U';';
            case KEY_EQUAL: return U'=';
            case KEY_LEFT_BRACKET: return U'[';
            case KEY_BACKSLASH: return U'\\';
            case KEY_RIGHT_BRACKET: return U']';
            case KEY_GRAVE_ACCENT: return U'`';
            default: return 0;
            }
        }
    };

    // A successfully completed native press/repeat scope. All associated
    // commits precede this notification, including the zero-commit case.
    // A callback failure aborts the scope and propagates through the pump.
    struct GCANVAS_API key_input_complete_event
    {
        std::uint64_t key_input_id;
        // Native marked-text activity was observed, not proof of consumption.
        bool composition_observed;
    };

    inline constexpr std::size_t maximum_text_input_bytes = 1024U * 1024U;

    inline constexpr std::size_t maximum_composition_clauses = 1024;

    enum class composition_attribute
    {
        Unknown, Input, Converted, TargetConverted, TargetInput, InputError, FixedConverted,
        Selected, Emphasized
    };

    // Half-open UTF-8 byte range in a single preedit snapshot.
    struct composition_clause
    {
        std::size_t begin;
        std::size_t end;
        composition_attribute attribute;
    };

    enum class text_input_kind
    {
        Commit,
        CompositionStart,
        CompositionUpdate,
        CompositionEnd
    };

    /// The UTF-8 view is borrowed only for synchronous callback delivery.
    /// A zero composition ID denotes independent committed text. Nonzero IDs
    /// identify native preedit sessions; never reuse an ID within a Window.
    /// Start/End carry empty text; Update may be empty; Commit is nonempty.
    /// A provider ends each session once and never emits its committed text
    /// again as a standalone character event.
    struct GCANVAS_API text_input_event
    {
        text_input_kind kind;
        std::uint64_t composition_id;
        std::string_view text;
        // UTF-8 byte boundary within preedit; absent when not supplied by the IME.
        // Only CompositionUpdate may carry this position.
        std::optional<std::size_t> composition_caret = std::nullopt;
        // Empty means no native segmentation metadata; otherwise a complete
        // ordered partition of the preedit, with Unknown for absent attributes.
        std::vector<composition_clause> composition_clauses{};
        // Matching press/repeat ID for a standalone native commit only.
        std::uint64_t key_input_id = 0;
    };

    /// Current application's ownership of one native composition and its
    /// caret anchor in logical window coordinates. ID zero means no owner.
    struct GCANVAS_API text_input_target
    {
        std::uint64_t composition_id = 0;
        double caret_x = 0;
        double caret_y = 0;
    };

    /// Reports whether the native window owns input focus.
    struct GCANVAS_API focus_event
    {
        bool focused;
    };

    /// Reports a native user request to close the window.
    /// Window::close() does not synthesize this notification.
    struct GCANVAS_API close_event
    {
    };

} // namespace gcanvas

#endif // GCANVAS_EVENT_HPP
