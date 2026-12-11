/*
 * TUI Terminal Implementation
 */

#include "tui_terminal_internal.h"
#include <unicode.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#define STDOUT_FILENO 1
#else
#include <unistd.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <signal.h>
#endif

/* ============================================================================
 * Platform-specific state
 * ============================================================================ */

#ifndef _WIN32
static volatile sig_atomic_t g_resize_pending = 0;
static volatile sig_atomic_t g_resize_wake_fd = -1;

/* SIGWINCH is process-directed and may run on a producer thread while
 * UI Owner sleeps indefinitely in select(). Wake the SAME queue pipe that
 * the Owner already multiplexes. write() is async-signal-safe, and any
 * EAGAIN implies the pipe is already readable. Preserve interrupted errno. */
static void handle_sigwinch(int sig) {
    (void)sig;
    const int saved_errno = errno;
    g_resize_pending = 1;
    const sig_atomic_t fd = g_resize_wake_fd;
    if (fd >= 0) {
        const unsigned char byte = 1u;
        (void)write((int)fd, &byte, 1u);
    }
    errno = saved_errno;
}

void tui_terminal_sigwinch_set_wake_fd(int fd) {
    g_resize_wake_fd = (sig_atomic_t)fd;
}

/* Install/restore exactly the same real process SIGWINCH handler from
 * both the terminal platform lifecycle and isolated native C11 gate. */
bool tui_terminal_sigwinch_install(tui_terminal_t *term) {
    if (!term) return false;
    if (term->sigwinch_installed) return true;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_sigwinch;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGWINCH, &sa, &term->orig_sigwinch) != 0)
        return false;
    term->sigwinch_installed = true;
    g_resize_pending = 0;
    tui_terminal_sigwinch_set_wake_fd(-1);
    return true;
}

bool tui_terminal_sigwinch_uninstall(tui_terminal_t *term) {
    if (!term) return false;
    tui_terminal_sigwinch_set_wake_fd(-1);
    if (!term->sigwinch_installed) return true;
    if (sigaction(SIGWINCH, &term->orig_sigwinch, NULL) != 0)
        return false;
    term->sigwinch_installed = false;
    return true;
}

/* Keep the signal flag private to this translation unit. */
bool tui_terminal_consume_resize_pending(void) {
    if (!g_resize_pending) return false;
    g_resize_pending = 0;
    return true;
}
#endif


/* ============================================================================
 * Output buffer helpers
 * ============================================================================ */

static void output_clear(tui_terminal_t* term) {
    term->output_len = 0;
}

static bool output_ensure(tui_terminal_t* term, size_t need) {
    if (term->output_len > term->output_limit ||
        need > term->output_limit - term->output_len) {
        term->last_error = TUI_TERMINAL_ERROR_OUTPUT_LIMIT;
        return false;
    }

    const size_t required = term->output_len + need;
    if (required <= term->output_cap) return true;

    size_t new_cap = term->output_cap;
    while (new_cap < required) {
        if (new_cap > term->output_limit / 2u) {
            new_cap = term->output_limit;
        } else {
            new_cap *= 2u;
        }
    }

    char* new_buf = (char*)term->output_realloc(term->output, new_cap);
    if (!new_buf) {
        term->last_error = TUI_TERMINAL_ERROR_OUTPUT_ALLOCATION;
        return false;
    }

    term->output = new_buf;
    term->output_cap = new_cap;
    return true;
}

static bool output_append_bytes(tui_terminal_t* term, const char* bytes,
                                size_t len) {
    if (!output_ensure(term, len)) return false;
    memcpy(term->output + term->output_len, bytes, len);
    term->output_len += len;
    return true;
}

static bool output_append(tui_terminal_t* term, const char* str) {
    return output_append_bytes(term, str, strlen(str));
}

/* UTF-8 encode */
static bool encode_display_scalar(uint32_t cp, char bytes[4], size_t* size) {
    if (!size || cp > 0x10ffffu ||
        (cp >= 0xd800u && cp <= 0xdfffu) ||
        cp < 0x20u || (cp >= 0x7fu && cp <= 0x9fu)) return false;
    if (cp < 0x80) {
        bytes[0] = (char)cp;
        *size = 1u;
    } else if (cp < 0x800) {
        bytes[0] = (char)(0xC0 | (cp >> 6));
        bytes[1] = (char)(0x80 | (cp & 0x3F));
        *size = 2u;
    } else if (cp < 0x10000) {
        bytes[0] = (char)(0xE0 | (cp >> 12));
        bytes[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        bytes[2] = (char)(0x80 | (cp & 0x3F));
        *size = 3u;
    } else {
        bytes[0] = (char)(0xF0 | (cp >> 18));
        bytes[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        bytes[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        bytes[3] = (char)(0x80 | (cp & 0x3F));
        *size = 4u;
    }
    return true;
}

static bool output_append_utf8(tui_terminal_t* term, uint32_t cp) {
    char bytes[4];
    size_t size = 0u;
    if (!encode_display_scalar(cp, bytes, &size)) {
        term->last_error = TUI_TERMINAL_ERROR_INVALID_STATE;
        return false;
    }
    return output_append_bytes(term, bytes, size);
}

static bool terminal_cell_valid(const tui_buffer_t* buffer, int x, int y,
                                const tui_cell_t* cell) {
    if (!cell || cell->grapheme_len > TUI_CELL_GRAPHEME_CAPACITY ||
        cell->span > TUI_CELL_SPAN_CONTINUATION) return false;

    if (cell->span == TUI_CELL_SPAN_CONTINUATION) {
        if (x <= 0 || cell->ch != 0u || cell->grapheme_len != 0u)
            return false;
        const tui_cell_t* lead = tui_buffer_at_const(buffer, x - 1, y);
        return lead->span == TUI_CELL_SPAN_WIDE &&
               lead->style == cell->style &&
               tui_color_eq(lead->fg, cell->fg) &&
               tui_color_eq(lead->bg, cell->bg);
    }

    if (cell->ch >= 0x20u && cell->ch <= 0x7eu &&
        (cell->grapheme_len == 0u ||
         (cell->grapheme_len == 1u && (unsigned char)cell->grapheme[0] == cell->ch))) {
        return cell->span == TUI_CELL_SPAN_SINGLE;
    }

    int width;
    if (cell->grapheme_len != 0u) {
        width = tui_grapheme_width(cell->grapheme, cell->grapheme_len);
        const vstr input = vstr_from_buf(cell->grapheme,
                                         cell->grapheme_len);
        size_t cursor = 0u;
        unicode_scalar first;
        if (unicode_utf8_next(input, &cursor, &first) !=
                SALTS_UNICODE_OK ||
            first.value != cell->ch) return false;
    } else {
        char encoded[4];
        size_t encoded_size = 0u;
        if (!encode_display_scalar(cell->ch, encoded, &encoded_size))
            return false;
        width = tui_grapheme_width(encoded, encoded_size);
    }

    if (width != (cell->span == TUI_CELL_SPAN_WIDE ? 2 : 1)) return false;
    if (width == 2) {
        if (x + 1 >= buffer->width) return false;
        const tui_cell_t* continuation =
            tui_buffer_at_const(buffer, x + 1, y);
        if (continuation->span != TUI_CELL_SPAN_CONTINUATION ||
            continuation->ch != 0u || continuation->grapheme_len != 0u ||
            continuation->style != cell->style ||
            !tui_color_eq(continuation->fg, cell->fg) ||
            !tui_color_eq(continuation->bg, cell->bg)) return false;
    }
    return true;
}

/* ============================================================================
 * Raw I/O
 * ============================================================================ */

static bool write_raw(tui_terminal_t* term, const char* data, size_t len) {
#ifdef _WIN32
    size_t offset = 0u;
    while (offset < len) {
        DWORD written = 0u;
        const DWORD chunk = (DWORD)(len - offset);
        /* The process STDOUT handle does not follow an active-buffer switch.
         * After entering the VT alternate screen, use its owned CONOUT$
         * handle for the same cell updates we query for dimensions. The
         * original h_out remains responsible for initial enter/fallback
         * and exact platform mode restoration. */
        const HANDLE out = term->h_active_out ?
            term->h_active_out : term->h_out;
        if (!WriteConsoleA(out, data + offset, chunk, &written, NULL) ||
            written == 0u) return false;
        offset += (size_t)written;
    }
#else
    (void)term;
    size_t offset = 0u;
    while (offset < len) {
        const ssize_t written = write(STDOUT_FILENO, data + offset, len - offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return false;
        offset += (size_t)written;
    }
#endif
    return true;
}

static bool write_raw_str(tui_terminal_t* term, const char* str) {
    return term->write_output(term, str, strlen(str));
}

static bool flush_output(tui_terminal_t* term) {
    if (fflush(stdout) != 0) {
        term->last_error = TUI_TERMINAL_ERROR_OUTPUT_IO;
        return false;
    }
    if (term->output_len > 0u &&
        !term->write_output(term, term->output, term->output_len)) {
        term->last_error = TUI_TERMINAL_ERROR_OUTPUT_IO;
        return false;
    }
    term->output_len = 0u;
    return true;
}

/* ============================================================================
 * Color quantization (for 256-color mode)
 * ============================================================================ */

static int cube_level(int channel) {
    if (channel < 48) return 0;
    if (channel < 115) return 1;
    return (channel - 35) / 40;
}

static int color_error(tui_color_t c, int r, int g, int b) {
    const int dr = c.r - r, dg = c.g - g, db = c.b - b;
    return dr * dr + dg * dg + db * db;
}

static int quantize_256(tui_color_t c) {
    static const int levels[] = {0, 95, 135, 175, 215, 255};
    const int r = cube_level(c.r), g = cube_level(c.g), b = cube_level(c.b);
    const int cube = 16 + 36 * r + 6 * g + b;

    /* The xterm palette also has 24 neutral grays at 8, 18, …, 238. */
    int gray = (c.r + c.g + c.b - 9) / 30;
    if (gray < 0) gray = 0;
    if (gray > 23) gray = 23;
    const int value = 8 + 10 * gray;
    if (color_error(c, value, value, value) < color_error(c, levels[r], levels[g], levels[b]))
        return 232 + gray;
    return cube;
}

static bool output_color(tui_terminal_t* term, tui_color_t color, bool foreground) {
    const int channel = foreground ? 38 : 48;
    char seq[24];
    const int len = term->color_mode == TUI_COLOR_TRUECOLOR
        ? snprintf(seq, sizeof(seq), "\033[%d;2;%d;%d;%dm", channel, color.r, color.g, color.b)
        : snprintf(seq, sizeof(seq), "\033[%d;5;%dm", channel, quantize_256(color));
    return len > 0 && (size_t)len < sizeof(seq) && output_append_bytes(term, seq, (size_t)len);
}

static void append_sgr_parameter(char* seq, size_t* len, unsigned parameter) {
    if (parameter >= 10u) seq[(*len)++] = (char)('0' + parameter / 10u);
    seq[(*len)++] = (char)('0' + parameter % 10u);
    seq[(*len)++] = ';';
}

static bool output_style(tui_terminal_t* term, uint8_t old_style, uint8_t style) {
    static const struct { uint8_t mask, on, off; } attributes[] = {
        {TUI_STYLE_BOLD, 1, 22}, {TUI_STYLE_DIM, 2, 22}, {TUI_STYLE_ITALIC, 3, 23},
        {TUI_STYLE_UNDERLINE, 4, 24}, {TUI_STYLE_BLINK, 5, 25},
        {TUI_STYLE_REVERSE, 7, 27}, {TUI_STYLE_STRIKE, 9, 29},
    };
    char seq[32] = "\033[";
    size_t len = 2u;
    const uint8_t intensity = TUI_STYLE_BOLD | TUI_STYLE_DIM;
    /* SGR 22 disables both intensity flags. Reapply whichever one remains. */
    if ((old_style & ~style & intensity) != 0u) {
        append_sgr_parameter(seq, &len, 22);
        old_style &= (uint8_t)~intensity;
    }
    for (size_t i = 0; i < sizeof(attributes) / sizeof(attributes[0]); ++i) {
        const uint8_t bit = attributes[i].mask;
        if (((old_style ^ style) & bit) != 0u)
            append_sgr_parameter(seq, &len, (style & bit) ? attributes[i].on : attributes[i].off);
    }
    if (len == 2u) return true;
    seq[len - 1u] = 'm';
    return output_append_bytes(term, seq, len);
}

/* ============================================================================
 * Terminal Lifecycle
 * ============================================================================ */

#ifdef _WIN32
/* Each Win32 console screen buffer owns its own output mode; a VT alternate
 * buffer must not inherit assumptions made about the original h_out. */
static bool restore_active_output_mode(tui_terminal_t* term) {
    if (!term->active_out_mode_changed) return true;
    if (!term->h_active_out ||
        !SetConsoleMode(term->h_active_out, term->orig_active_out_mode))
        return false;
    term->active_out_mode_changed = false;
    return true;
}

static bool platform_leave(tui_terminal_t* term) {
    bool ok = true;
    if (term->in_mode_changed) {
        if (SetConsoleMode(term->h_in, term->orig_in_mode)) {
            term->in_mode_changed = false;
        } else {
            ok = false;
        }
    }
    if (term->out_mode_changed) {
        if (SetConsoleMode(term->h_out, term->orig_out_mode)) {
            term->out_mode_changed = false;
        } else {
            ok = false;
        }
    }
    if (term->input_cp_changed) {
        if (SetConsoleCP(term->orig_input_cp)) {
            term->input_cp_changed = false;
        } else {
            ok = false;
        }
    }
    if (term->output_cp_changed) {
        if (SetConsoleOutputCP(term->orig_output_cp)) {
            term->output_cp_changed = false;
        } else {
            ok = false;
        }
    }
    return ok;
}

static bool platform_enter(tui_terminal_t* term) {
    term->h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    term->h_in = GetStdHandle(STD_INPUT_HANDLE);
    if (!term->h_out || term->h_out == INVALID_HANDLE_VALUE ||
        !term->h_in || term->h_in == INVALID_HANDLE_VALUE ||
        !GetConsoleMode(term->h_out, &term->orig_out_mode) ||
        !GetConsoleMode(term->h_in, &term->orig_in_mode)) return false;

    term->orig_output_cp = GetConsoleOutputCP();
    term->orig_input_cp = GetConsoleCP();
    if (!term->orig_output_cp || !term->orig_input_cp) return false;

    if (term->orig_output_cp != CP_UTF8) {
        if (!SetConsoleOutputCP(CP_UTF8)) return false;
        term->output_cp_changed = true;
    }
    if (term->orig_input_cp != CP_UTF8) {
        if (!SetConsoleCP(CP_UTF8)) goto failed;
        term->input_cp_changed = true;
    }

    /* Tango uses explicit cursor-addressed cell coordinates, including the
     * bottom/right edges of the alternate buffer. Automatic end-of-line
     * wrapping would scroll ConPTY's viewport independently of Tango's
     * front buffer, losing fixed header/footer cells on long transcripts.
     * Preserve all original mode flags except auto-wrap and restore the
     * exact original mode on cleanup. */
    const DWORD out_mode = (term->orig_out_mode |
        ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING |
        DISABLE_NEWLINE_AUTO_RETURN) &
        ~ENABLE_WRAP_AT_EOL_OUTPUT;
    const DWORD in_mode = (term->orig_in_mode | ENABLE_MOUSE_INPUT |
        ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS) & ~ENABLE_QUICK_EDIT_MODE;
    if (!SetConsoleMode(term->h_out, out_mode)) goto failed;
    term->out_mode_changed = true;
    if (!SetConsoleMode(term->h_in, in_mode)) goto failed;
    term->in_mode_changed = true;
    return true;

failed:
    if (!platform_leave(term)) term->platform_active = true;
    return false;
}
#else
static bool platform_leave(tui_terminal_t* term) {
    bool ok = true;
    /* Disarm before cleanup closes the mailbox wake pipe. */
    if (!tui_terminal_sigwinch_uninstall(term)) ok = false;
    if (term->terminal_mode_changed) {
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &term->orig_termios) == 0) {
            term->terminal_mode_changed = false;
        } else {
            ok = false;
        }
    }
    return ok;
}

static bool platform_enter(tui_terminal_t* term) {
    if (tcgetattr(STDIN_FILENO, &term->orig_termios) != 0) return false;

    struct termios raw = term->orig_termios;
    raw.c_lflag &= ~(ECHO | ICANON | ISIG | IEXTEN);
    raw.c_iflag &= ~(IXON | ICRNL | BRKINT | INPCK | ISTRIP);
    raw.c_oflag &= ~(OPOST);
    raw.c_cflag |= CS8;
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) return false;
    term->terminal_mode_changed = true;

    if (!tui_terminal_sigwinch_install(term)) {
        if (!platform_leave(term)) term->platform_active = true;
        return false;
    }
    return true;
}
#endif

tui_terminal_t* tui_terminal_create(void) {
    tui_terminal_t* term = (tui_terminal_t*)calloc(1, sizeof(tui_terminal_t));
    if (!term) return NULL;
    
    term->width = 80;
    term->height = 24;
    term->output_cap = 8192;
    term->output_limit = 64u * 1024u * 1024u;
    term->output_realloc = realloc;
    term->platform_enter = platform_enter;
    term->platform_leave = platform_leave;
    term->write_output = write_raw;
    term->output = (char*)malloc(term->output_cap);
    
    if (!term->output) {
        free(term);
        return NULL;
    }
    
    return term;
}

void tui_terminal_destroy(tui_terminal_t* term) {
    if (!term) return;
    (void)tui_terminal_cleanup(term);
    tui_buffer_destroy(term->front);
    tui_buffer_destroy(term->back);
    free(term->output);
    free(term);
}

bool tui_terminal_init(tui_terminal_t* term) {
    if (!term || term->initialized) return term && term->initialized;
    term->last_error = TUI_TERMINAL_ERROR_NONE;
    
    /* Auto-detect color mode if not set */
    if (term->color_mode == TUI_COLOR_AUTO) {
        const char* ct = getenv("COLORTERM");
        if (ct && (strcmp(ct, "truecolor") == 0 || strcmp(ct, "24bit") == 0)) {
            term->color_mode = TUI_COLOR_TRUECOLOR;
        } else {
            term->color_mode = TUI_COLOR_256;
        }
    }
    
    if (!term->platform_enter(term)) {
        term->last_error = TUI_TERMINAL_ERROR_PLATFORM;
        return false;
    }
    term->platform_active = true;
    
    tui_terminal_query_size(term);
    
    tui_buffer_t* front = tui_buffer_create(term->width, term->height);
    tui_buffer_t* back = tui_buffer_create(term->width, term->height);
    
    if (!front || !back) {
        tui_buffer_destroy(front);
        tui_buffer_destroy(back);
        if (term->platform_leave(term)) {
            term->platform_active = false;
            term->last_error = TUI_TERMINAL_ERROR_OUTPUT_ALLOCATION;
        } else {
            term->last_error = TUI_TERMINAL_ERROR_PLATFORM;
        }
        return false;
    }
    
    /* Enter alternate screen and hide cursor.  Unix input enables bracketed
     * paste so pasted ESC/CSI bytes stay outside the key decoder. */
#ifdef _WIN32
    /* Keep the terminal's DECAWM (?7) state undisturbed. The apparent
     * ConPTY footer corruption came from bare-LF handling in a test oracle,
     * not a requirement to toggle user terminal wrap mode on entry/exit.
     * Native Win32 active-screen-buffer output modes remain qualified. */
    const char* enter_sequence = "\033[?1049h\033[?25l\033[2J";
    const char* rollback_sequence = "\033[?25h\033[?1049l\033[0m";
#else
    const char* enter_sequence = "\033[?1049h\033[?25l\033[2J\033[?2004h";
    const char* rollback_sequence = "\033[?2004l\033[?25h\033[?1049l\033[0m";
#endif
    if (fflush(stdout) != 0 ||
        !write_raw_str(term, enter_sequence)) {
        (void)write_raw_str(term, rollback_sequence);
        const bool restored = term->platform_leave(term);
        if (restored) term->platform_active = false;
        tui_buffer_destroy(front);
        tui_buffer_destroy(back);
        term->last_error = restored ? TUI_TERMINAL_ERROR_OUTPUT_IO :
            TUI_TERMINAL_ERROR_PLATFORM;
        return false;
    }

#ifdef _WIN32
    /* ?1049h switches screen buffers. Output mode belongs to the buffer,
     * not to the inherited h_out handle on which we enabled VT processing.
     * The currently ACTIVE CONOUT$ must reject EOL wrapping as well, or
     * repeated ConPTY frames can scroll over the fixed footer while the
     * owner's cell diff still believes that row is unchanged. */
    HANDLE active = CreateFileW(L"CONOUT$",
                                GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE,
                                NULL, OPEN_EXISTING, 0, NULL);
    DWORD active_mode = 0u;
    bool active_ready = false;
    if (active != INVALID_HANDLE_VALUE) {
        term->h_active_out = active;
        if (GetConsoleMode(active, &active_mode)) {
            term->orig_active_out_mode = active_mode;
            const DWORD required = ENABLE_PROCESSED_OUTPUT |
                ENABLE_VIRTUAL_TERMINAL_PROCESSING |
                DISABLE_NEWLINE_AUTO_RETURN;
            const DWORD desired = (active_mode | required) &
                ~ENABLE_WRAP_AT_EOL_OUTPUT;
            if (desired == active_mode || SetConsoleMode(active, desired)) {
                term->active_out_mode_changed = desired != active_mode;
                DWORD confirmed = 0u;
                active_ready = GetConsoleMode(active, &confirmed) &&
                    (confirmed & required) == required &&
                    (confirmed & ENABLE_WRAP_AT_EOL_OUTPUT) == 0u;
            }
        }
    }
    if (!active_ready) {
        /* Fail closed: do not silently draw to the old screen. Return to
         * the original console and release our two uncommitted buffers. */
        (void)restore_active_output_mode(term);
        if (term->h_active_out) {
            CloseHandle(term->h_active_out);
            term->h_active_out = NULL;
        }
        (void)write_raw_str(term, rollback_sequence);
        if (term->platform_leave(term)) term->platform_active = false;
        tui_buffer_destroy(front);
        tui_buffer_destroy(back);
        term->last_error = TUI_TERMINAL_ERROR_PLATFORM;
        return false;
    }
#endif

    tui_buffer_destroy(term->front);
    tui_buffer_destroy(term->back);
    term->front = front;
    term->back = back;
    
    term->initialized = true;
    tui_terminal_refresh(term);
    return true;
}

bool tui_terminal_cleanup(tui_terminal_t* term) {
    if (!term) return false;
    if (!term->initialized && !term->platform_active) return true;
    bool ok = true;
    
    if (!tui_terminal_disable_mouse(term)) ok = false;
    
#ifdef _WIN32
    const char* leave_sequence = "\033[?25h\033[?1049l\033[0m";
#else
    const char* leave_sequence = "\033[?2004l\033[?25h\033[?1049l\033[0m";
#endif
    if (fflush(stdout) != 0 || !write_raw_str(term, leave_sequence)) {
        term->last_error = TUI_TERMINAL_ERROR_OUTPUT_IO;
        ok = false;
    }
#ifdef _WIN32
    if (!restore_active_output_mode(term)) {
        term->last_error = TUI_TERMINAL_ERROR_PLATFORM;
        ok = false;
    }
#endif
    if (!term->platform_leave(term)) {
        term->last_error = TUI_TERMINAL_ERROR_PLATFORM;
        ok = false;
    } else {
        term->platform_active = false;
    }
#ifdef _WIN32
    if (term->h_active_out) {
        CloseHandle(term->h_active_out);
        term->h_active_out = NULL;
    }
#endif

    if (ok) {
        term->initialized = false;
        term->last_error = TUI_TERMINAL_ERROR_NONE;
#ifndef _WIN32
        term->input_len = 0u;
        term->paste_bytes = 0u;
        term->paste_active = false;
        term->paste_discarding = false;
#endif
    }
    return ok;
}

/* ============================================================================
 * Size
 * ============================================================================ */

int tui_terminal_width(const tui_terminal_t* term) { return term->width; }
int tui_terminal_height(const tui_terminal_t* term) { return term->height; }

void tui_terminal_set_color_mode(tui_terminal_t* term, tui_color_mode_t mode) {
    if (term && term->color_mode != mode) {
        term->color_mode = mode;
        tui_terminal_refresh(term);
    }
}

tui_color_mode_t tui_terminal_get_color_mode(const tui_terminal_t* term) {
    return term ? term->color_mode : TUI_COLOR_AUTO;
}

void tui_terminal_query_size(tui_terminal_t* term) {
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    const HANDLE current = term->h_active_out ?
        term->h_active_out : term->h_out;
    if (GetConsoleScreenBufferInfo(current, &csbi) ||
        (current != term->h_out &&
         GetConsoleScreenBufferInfo(term->h_out, &csbi))) {
        term->width = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        term->height = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
    }
#else
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
        term->width = ws.ws_col;
        term->height = ws.ws_row;
    }
#endif
    if (term->width <= 0) term->width = 80;
    if (term->height <= 0) term->height = 24;
}

/* ============================================================================
 * Buffer Access
 * ============================================================================ */

tui_buffer_t* tui_terminal_buffer(tui_terminal_t* term) {
    return term->back;
}


/* ============================================================================
 * Rendering
 * ============================================================================ */

/* A UI Owner frame must be laid out and drawn against the final native
 * terminal dimensions. Resizing here, BEFORE view(), avoids discarding
 * the just-rendered cells in tui_terminal_render(). This is private runtime
 * state, not a new public Tango API or a second event loop. */
bool tui_terminal_prepare_frame(tui_terminal_t* term) {
    if (!term || !term->initialized || !term->front || !term->back ||
        term->width <= 0 || term->height <= 0) {
        if (term) term->last_error = TUI_TERMINAL_ERROR_INVALID_STATE;
        return false;
    }
    tui_buffer_t* back = term->back;
    tui_buffer_t* front = term->front;
    if (back->width == term->width && back->height == term->height &&
        front->width == term->width && front->height == term->height)
        return true;

    tui_buffer_resize(back, term->width, term->height);
    tui_buffer_resize(front, term->width, term->height);
    if (back->width != term->width || back->height != term->height ||
        front->width != term->width || front->height != term->height) {
        term->last_error = TUI_TERMINAL_ERROR_OUTPUT_ALLOCATION;
        return false;
    }

    /* The terminal can preserve cells when its viewport changes. */
    tui_terminal_refresh(term);
    return true;
}

bool tui_terminal_render(tui_terminal_t* term) {
    if (!tui_terminal_prepare_frame(term)) return false;
    term->last_error = TUI_TERMINAL_ERROR_NONE;

    tui_buffer_t* back = term->back;
    tui_buffer_t* front = term->front;
    if (term->repaint_all) tui_buffer_mark_all_dirty(back);
    if (!tui_buffer_is_dirty(back)) return true;

    output_clear(term);
    tui_color_t last_fg = term->output_fg;
    tui_color_t last_bg = term->output_bg;
    bool style_known = term->output_style_known;
    uint8_t last_style = style_known ? term->output_style : TUI_STYLE_NONE;
    int cursor_x = -1, cursor_y = -1;

    /* Include the other half of a wide cell at either edge of the dirty area. */
    const int min_x = back->dirty_min_x > 0 ? back->dirty_min_x - 1 : 0;
    const int min_y = back->dirty_min_y > 0 ? back->dirty_min_y : 0;
    const int max_x = back->dirty_max_x < term->width - 1 ? back->dirty_max_x + 1 : term->width - 1;
    const int max_y = back->dirty_max_y < term->height ? back->dirty_max_y : term->height - 1;
    int first_x = term->width, first_y = term->height, last_x = -1, last_y = -1;

    for (int y = min_y; y <= max_y; ++y) {
        const size_t row = (size_t)y * term->width;
        for (int x = min_x; x <= max_x; ++x) {
            const tui_cell_t* cell = back->cells + row + x;
            const tui_cell_t* prev = front->cells + row + x;
            /* Equal cells have already passed validation in the committed frame. */
            if (!term->repaint_all && tui_cell_eq(cell, prev)) continue;
            if (!terminal_cell_valid(back, x, y, cell)) {
                term->last_error = TUI_TERMINAL_ERROR_INVALID_STATE;
                goto output_failed;
            }

            if (x < first_x) first_x = x;
            if (x > last_x) last_x = x;
            if (y < first_y) first_y = y;
            last_y = y;
            if (cell->span == TUI_CELL_SPAN_CONTINUATION) continue;

            if (!style_known && !output_append(term, "\033[0m")) goto output_failed;
            if (cursor_x != x || cursor_y != y) {
                char seq[32];
                snprintf(seq, sizeof(seq), "\033[%d;%dH", y + 1, x + 1);
                if (!output_append(term, seq)) goto output_failed;
            }

            if (cell->style != last_style && !output_style(term, last_style, cell->style))
                goto output_failed;
            last_style = cell->style;

            /* A reset selects the terminal theme's defaults. Set both colors
             * explicitly whenever the output style is unknown. */
            if (!style_known || !tui_color_eq(cell->fg, last_fg)) {
                if (!output_color(term, cell->fg, true)) goto output_failed;
                last_fg = cell->fg;
            }
            if (!style_known || !tui_color_eq(cell->bg, last_bg)) {
                if (!output_color(term, cell->bg, false)) goto output_failed;
                last_bg = cell->bg;
            }
            style_known = true;

            if (cell->grapheme_len != 0u) {
                if (!output_append_bytes(term, cell->grapheme, cell->grapheme_len))
                    goto output_failed;
            } else if (!output_append_utf8(term, cell->ch)) {
                goto output_failed;
            }
            cursor_x = x + (cell->span == TUI_CELL_SPAN_WIDE ? 2 : 1);
            cursor_y = y;
        }
    }

    if (term->output_len > 0u && !flush_output(term)) {
        /* A short write can leave the physical terminal partially updated. */
        tui_terminal_refresh(term);
        goto output_failed;
    }

    /* Commit changed cells only after output construction and write succeed. */
    for (int y = first_y; y <= last_y; ++y) {
        const size_t offset = (size_t)y * term->width + first_x;
        const size_t count = (size_t)(last_x - first_x + 1);
        memcpy(front->cells + offset, back->cells + offset, count * sizeof(tui_cell_t));
    }
    term->repaint_all = false;
    term->output_fg = last_fg;
    term->output_bg = last_bg;
    term->output_style = last_style;
    term->output_style_known = style_known;
    tui_buffer_reset_dirty(back);
    return true;

output_failed:
    output_clear(term);
    return false;
}

tui_terminal_error_t tui_terminal_last_error(const tui_terminal_t* term) {
    return term ? term->last_error : TUI_TERMINAL_ERROR_INVALID_STATE;
}

void tui_terminal_refresh(tui_terminal_t* term) {
    if (!term || !term->initialized) return;
    term->repaint_all = true;
    term->output_style_known = false;
    tui_buffer_mark_all_dirty(term->back);
    /* Don't render here - let the main loop call render after view() updates back buffer */
}

void tui_terminal_clear(tui_terminal_t* term) {
    if (term && term->back) tui_buffer_clear(term->back);
}

void tui_terminal_clear_color(tui_terminal_t* term, tui_color_t bg) {
    if (term && term->back) tui_buffer_clear_color(term->back, bg);
}

/* ============================================================================
 * Cursor
 * ============================================================================ */

void tui_terminal_show_cursor(tui_terminal_t* term) {
    write_raw_str(term, "\033[?25h");
    fflush(stdout);
}

void tui_terminal_hide_cursor(tui_terminal_t* term) {
    write_raw_str(term, "\033[?25l");
    fflush(stdout);
}

void tui_terminal_move_cursor(tui_terminal_t* term, int x, int y) {
    char buf[32];
    snprintf(buf, sizeof(buf), "\033[%d;%dH", y + 1, x + 1);
    write_raw_str(term, buf);
    fflush(stdout);
}
