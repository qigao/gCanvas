# Host and resource protocol

This document is normative for the gCanvas 0.8 renderer boundary.

## Thread and state model

Each `Context` is single-thread confined. The thread that creates it is the only thread allowed to
update metrics, create resources, record drawing operations, resize, read pixels, present, or
destroy it. Host callbacks execute synchronously on that same thread. No callback may retain a
pointer supplied by gCanvas.

`Window` listener registration, delivery, removal, and destruction are confined to that same owner
thread. Legacy `add_*_listener()` callbacks persist until `reset_listener()` or window destruction.
The `subscribe_*_listener()` variants return a move-only `WindowListenerSubscription`; destroying
or resetting it removes only its callback, and destroying it after the window is safe. During
delivery, removing a callback that has not run prevents its delivery for the current event, while a
new callback starts with the next event. `reset_listener()` clears every category and invalidates
all scoped subscriptions.

GLFW invokes its callbacks through a C ABI, so listener and adapter exceptions never unwind through
GLFW. `Window` retains the first callback exception, suppresses later callbacks for that window in
the same native dispatch, and rethrows it after `poll_events()` or `wait_events()` returns. Window
operations that synchronously trigger callbacks, including resize, fullscreen, minimize, maximize,
and restore, perform the same boundary check before returning. Catching the error consumes it;
subsequent event delivery may continue if the owner deliberately keeps the window alive.

Window focus and native close-request callbacks are notifications. They cannot veto closing, and
calling `Window::close()` directly only sets the close flag; it does not synthesize another close
notification. On Windows and Linux X11, `Window` exposes native GUI pointer capture through
`supports_pointer_capture()`, `has_pointer_capture()`, and `set_pointer_capture()`. Acquisition and
release are idempotent for the owning window and fail explicitly if the requested native state was
not reached. X11 uses one explicit XGrabPointer on the GLFW display, with no confinement or cursor
replacement; it requires a focused, viewable window and rejects ownership by another gCanvas
window. The owner-thread lease is retired on focus loss and unviewability. Wayland and Cocoa
report no capability and reject capture changes instead of replacing capture with cursor confinement.

Before publishing a focus-loss or native close notification, `Window` releases its native pointer
capture. A host handles the notification by clearing its UI focus and logical capture state.
Focus gain does not restore either state automatically. Native capture is also released on explicit
minimize, close, fullscreen transitions and window destruction. The existing Linux native graphics
regression checks real X11 competing-client grab failure, unconstrained outside-window motion,
focus loss and explicit release. It does not create another production input loop.

## Native text clipboard

The window owner thread may use the actual native text clipboard. Windows
uses its own HWND with CF_UNICODETEXT, strict UTF-8/UTF-16 conversion, bounded
NUL scanning and allocation, explicit empty success and native error
propagation. Writes validate and allocate before opening/emptying the
clipboard, transfer GlobalAlloc storage exactly once, and close before
returning success. A close error after mutation is an error, not a retry.
macOS uses AppKit's general NSPasteboard on the main (Window owner) thread.
Read the actual public.utf8-plain-text data, enforce the byte limit before
creating application-owned storage, and reject embedded NUL/malformed UTF-8.
Prepare the entire pasteboard item before clearing native contents; return
success only if writeObjects succeeds. AppKit's internal pasteboard data
allocation is OS-owned and may precede our size check. Empty/no-text is a
successful empty read; advertised text that cannot be read is an error.
No process-local cache or automatic retry. Linux is still unsupported:
supports_clipboard() is false and operations reject explicitly. No claim of
Wayland/X11 selection support.

## Native cursor ownership

Standard cursor shapes are allocated on first use and retained once per
Window. Subsequent requests reuse the handle; creation or application errors
are reported rather than passing a null cursor as an implicit arrow.
The custom cursor API accepts an owned RGBA8 image with exact dimensions,
hotspot and byte extent. Native creation copies the image synchronously.
The Window owns only the current custom native cursor, not a cache keyed
by caller addresses. Replacing it or selecting a standard shape releases
the old custom handle; Window destruction releases all remaining handles.
The old pointer-keyed Cursor overload is removed; select ARROW_CURSOR
to restore the arrow. Existing native Window regression exercises real
standard and non-square custom creation, repeat, rejection and retirement.

## Window coordinate contract

The GLFW adapter keeps three coordinate domains separate:

- `Window::get_width/get_height`, `resize_event`, `mouse_move_event`, and the position in
  `mouse_button_event` use logical canvas coordinates.
- `Context::get_width/get_height` and `resize_context()` use physical framebuffer pixels.
- `Window::get_content_scale()` reports the platform x/y content scale. The source-compatible
  `CanvasMetrics::dpi_scale` and `Window::get_dpi_scale()` remain a uniform effective scale.

This follows GLFW's distinction between [screen coordinates and pixels](https://www.glfw.org/docs/latest/intro)
and its [window, framebuffer, and content-scale callbacks](https://www.glfw.org/docs/latest/window.html).

For a non-empty target, the adapter derives the logical extent as
`round(framebuffer_extent / effective_content_scale)`. It converts a GLFW cursor coordinate with
`logical_extent / window_screen_extent`; it does not assume that GLFW screen coordinates are
pixels or that every platform needs a direct DPI division. `set_size()` applies the inverse of the
same observed ratio. This covers both Windows screen-pixel coordinates and platforms whose window
coordinates are already points.

`native_pixel_size=true` makes the effective render scale one and defines the logical extent as
the framebuffer extent. A zero framebuffer retains the last non-empty logical viewport while
presentation is suspended. Window-size, framebuffer-size, and content-scale callbacks refresh the
same metric state; only the physical extent reaches the OpenGL viewport or Vulkan swapchain.

The frame state is:

```text
idle -> recording -> submitted -> presented -> idle
                       |              ^
                       +-> readback --+
```

`draw_frame()` submits recorded work. `read_pixels()` is valid after submission and before or
after presentation; it waits for the submitted work when required. `present_frame()` completes the
frame. Resize and destruction require the context to be idle or synchronously wait for GPU work.

The window-owned Vulkan path uses two bounded frame-resource slots. Each slot owns one persistently
mapped VMA storage buffer, descriptor set, acquire/render semaphores, and completion fence. A slot
is immutable from queue submission until its fence signals, and a swapchain image is not
re-recorded until the fence of its previous submission signals. CPU draw commands remain immediate
and are cleared after submission; the frame ring retains GPU transport resources, not scene state.
Each storage buffer holds at most 131,072 128-byte draw records, so the window-owned Vulkan frame
ring reserves at most 32 MiB for draw storage. An externally submitted Vulkan context has one such
slot because synchronization and command-buffer lifetime belong to its host.

## Host ownership

An OpenGL, OpenGLES, or Vulkan create-info is copied into the context. Its `user_data` is borrowed: the host
owns the pointed-to object and keeps it alive until the context destructor returns. Callback
function pointers remain valid for the same interval. Vulkan extension names are copied before the
factory returns and need only remain valid during that callback.

OpenGL `HostManaged` callbacks provide procedure loading, make-current, framebuffer extent, and
buffer swap. `External` presentation requires only procedure loading and framebuffer extent: the
caller keeps the context current and owns buffer swapping, while `present_frame()` still closes
the submitted frame and releases its transient command references.

OpenGLES uses native GLES 3 entry points and does not depend on GLAD. `HostManaged` requires
make-current, framebuffer extent, swap, and swap-interval callbacks. `External` requires
framebuffer extent while the caller owns current-context and presentation state.

On Android, `AndroidEglHost` owns the EGL display/config/context, a persistent fallback pbuffer,
the current window EGLSurface, and one acquired reference to the attached `ANativeWindow`.
`suspend(context)` is called between completed frames, resizes the gCanvas context to zero,
switches the GLES context to the fallback pbuffer, destroys the window EGLSurface, and releases its
ANativeWindow reference. `resume(context, window)` acquires the replacement ANativeWindow,
creates and makes current a new window EGLSurface, queries its framebuffer extent, and resizes the
same gCanvas context. These operations and callbacks are confined to the creating thread. A true
`EGL_CONTEXT_LOST` is not ordinary surface loss: the v1 contract reports it as a hard failure and
requires full recreation of the gCanvas context and AndroidEglHost.

Vulkan callbacks provide required instance extensions and surface creation. gCanvas owns the
Vulkan instance, device, swapchain, queue submission, and presentation; the host owns the native
window and destroys it only after the context.

Missing callbacks, invalid dimensions, a surface creation error, unsupported presentation, or an
unavailable backend throws during construction. There is no backend substitution or dummy host.

## Resource ownership

`std::unique_ptr<Context>` is the sole public context owner. A `Window` stores its context in a
`std::unique_ptr`; a direct host stores the returned pointer itself.

`Context::create_image()` and `Context::create_font()` return borrowed references. The creating
context is the sole owner and destroys all fonts and images before releasing backend shared state.
References become invalid when the context is destroyed. A resource is valid only with its
creating context; cross-context use is rejected.

A `Font` solely owns its texture atlas. Image constructors copy input pixels into owned storage, so
the caller's file buffer or pixel span may be released when creation returns. Memory-backed image
creation requires an exact byte length and rejects null, truncated, oversized, overflowed, or
invalid-dimension input before GPU registration. There is no global image index and no explicit
`destroy()` operation.

### R8 coverage images

Memory-backed one-channel images may explicitly select
`ImageChannelMapping::CoverageR8` in `ImageConfig`. CPU bytes and GPU storage
remain tightly packed R8 (one byte per texel); sampling maps the channel to
straight white RGB and alpha = R. Ordinary `Native` images retain their
existing component interpretation. A non-R8 image cannot select coverage
mapping, and an unknown mapping is rejected. The file-image constructor
decodes RGBA and consequently cannot select R8 coverage.

The existing `draw_image(..., src_x, src_y, src_width, src_height, true)`
path can tint a cropped coverage atlas by the current fill color. Both tint
opacity and sampled coverage contribute to source alpha. The usual ordered
draw, clip, target alpha, and resource ownership rules still apply. This is
not a shaping service, a new paint engine, or support for premultiplied
intrinsic-color glyphs. For terminal atlas use select nearest filtering and
no mipmaps. GL/GLES uploads and updates respect tightly packed row strides,
including non-multiple-of-four R8 widths, and restore the prior unpack alignment.
Vulkan uses an equivalent sampled image-view component mapping.

The default limits are 256 images and 32 fonts per context. Creation at the limit throws and leaves
ownership with the context unchanged. Backend descriptor/sampler limits may reduce the effective
image capacity and are checked before GPU registration.

Path commands are flattened into context-owned transient mesh data for the current frame. The
default geometry limit is 262,144 mask quads per path. Non-solid paint lookup textures are 256 x
256 RGBA pixels. Gradient entries use a Context-owned cache bounded by `max_path_surfaces`; an
entry referenced by the current frame is pinned until `present_frame()`, cache hits reuse the same
GPU image, and a miss fails explicitly if every slot is pinned. Opaque image patterns reuse their
existing context-owned sampler. The GL-family renderers borrow the host default framebuffer stencil attachment and require at least
three stencil bits for path coverage, shifted-path coverage, and convex clipping. Vulkan owns one stencil image, memory allocation, and view per swapchain
image and destroys them with the corresponding framebuffers.

## Android surface lifecycle

Ordinary Android Surface loss does not destroy renderer resources. The required order is:

1. Complete the current frame with `present_frame()`.
2. Call `AndroidEglHost::suspend(context)`.
3. Allow the Java/Android Surface and its ANativeWindow wrapper to disappear.
4. Keep the same `Context`, images, fonts, shader program, and EGLContext alive on the fallback
   pbuffer.
5. When a replacement Surface is created, obtain a new `ANativeWindow*` and call
   `AndroidEglHost::resume(context, window)`.
6. Continue rendering through the same context/resources.

Do not call suspend/resume with a desktop OpenGL or Vulkan context. Do not treat
`EGL_CONTEXT_LOST` as surface recreation; destroy and recreate the renderer/host in that case.

## Shutdown order

1. Stop native event delivery, release native pointer capture, and destroy owner-scoped listener
   subscriptions.
2. Stop recording and wait for submitted GPU work.
3. Destroy context-owned fonts, atlases, images, and dummy resources.
4. Destroy per-context pipelines, buffers, swapchain, and surface.
5. Release the backend shared instance/device reference; the last context destroys shared state.
6. Destroy the native window and terminate the window system after its last window.

Construction failures unwind the successfully acquired prefix in reverse order through RAII.
There is no partially usable public context.

## Validation

Contract tests check non-copyability, unique ownership, callback and pointer-capture signatures,
default resource limits, and the absence of explicit destroy APIs. GPU tests create an invisible real GLFW window for each desktop backend, acquire and release native
capture on Windows, render and read back known pixels, resize, create and update a dynamic image,
render again, and present. A separate Mesa EGL pbuffer gate creates a real GLES 3 context, compiles
and links the GLSL ES 3.00 profile, renders, reads pixels back, and verifies that the GLES-only
target has no GLAD/GLFW dependency. Android NDK gates compile/link the AndroidEGL adapter and the
default Android OpenGLES + AndroidEGL CMake targets.

The Android runtime qualification app runs on an emulator/device and replaces its SurfaceView while
retaining the same gCanvas context and uploaded image. It verifies a first red frame, suspends on
surface destruction, resumes on a replacement ANativeWindow, then verifies a second green frame
using the pre-existing texture while also exercising text and analytic primitives. The
OpenGL/Vulkan libraries are also inspected through their exported link interfaces to ensure GLFW
is confined to `gCanvas::Window`.

## Native keyboard identity

The gCanvas callback already exposes press/repeat/release, platform-local scan
code and modifiers separately from committed character input. FlexUI now
retains repeat and native_scancode in its existing KeyDown/KeyUp Event and
pointer-free C++ ScriptEventSnapshot. A synthetic event has scan code -1;
unknown logical keys can still retain a real native scan code. No extra key
or text event is synthesized. The logical key set preserves all gCanvas
key identities, including function keys, punctuation, international keys,
keypad Enter/digits and left/right modifiers. GLFW lock modifier reporting
is explicitly enabled; CapsLock and NumLock bits reach FlexUI and its script
snapshot without modifying existing shortcut bits. Widgets handle Space,
Enter and keypad Enter deliberately; holding a toggle key does not repeatedly
toggle a control, and numeric zero is not an activation key. TextArea treats
both Enter keys as a newline while retaining distinct event identities.
Scan codes are platform-local, not portable hardware identities. The
native layout-dependent printable key name from glfwGetKeyName is copied
before listener dispatch and retained in Event and ScriptEventSnapshot.
An empty name means the native provider has no printable name. It does
not encode shifted output, committed text or an IME association, and
never synthesizes TextInput. The existing Toad record carries repeat,
native_scancode, key_name and shifted_key_name directly; interpreter/JIT
application tests verify UTF-8 names and absence. On macOS, the same
per-instance Cocoa view adapter scopes the actual NSEvent around GLFW's
original keyDown:/keyUp: selector. For matching scan code and phase,
charactersByApplyingModifiers: with Shift alone supplies shifted_key_name
without modifying the event, keyboard state, or text dispatch. No printable
translation, older macOS API absence, or a callback outside that native
scope leaves the field empty. On X11, the existing GLFW connection supplies
the effective XKB layout group at callback time; XkbLookupKeySym resolves
the native scan code with ShiftMask alone, and libxkbcommon converts the
keysym to UTF-8. This is a live layout query, not a historical event-group
snapshot. No XIM lookup, keyboard mutation, guessed uppercase mapping,
or new event queue is used. Unmapped and nonprintable keys have an empty
name. Windows and Wayland do not guess it. Win32 Shift translation
remains blocked by #500: native SDK #80 proves the read-only ToUnicodeEx
worker can still observe an existing dead key. Do not merge that provider
or reset native keyboard state to manufacture a mapping.

The PC-101 reference identity is separate from layout names and text.
GLFW 3.4 defines physical key tokens using the standard US keyboard layout
(https://www.glfw.org/docs/3.4/group__input.html). A single key_event
base_layout_key() projection exposes its printable unshifted reference
codepoint, as required by the Kitty keyboard protocol
(https://sw.kovidgoyal.net/kitty/keyboard-protocol/). Letters are lowercase,
punctuation/digits are unshifted, and zero denotes unknown, international,
keypad or functional keys without a printable PC-101 reference. This
projection neither queries native translation state nor assumes the
current layout is US. FlexUI and Toad carry the numeric base_layout_key;
synthetic events default to zero unless the caller supplies a reference.
Kitty encoding policy belongs to the terminal, including when to emit
alternate fields.

Cocoa now assigns a nonzero Window-local key_input_id to each physical
press/repeat callback in the exact keyDown: scope. The same per-instance
adapter scopes the inherited interpretKeyEvents: call only when its single
NSEvent matches that physical callback. Actual standalone insertText:
commits in that scope, without a marked-text session or explicit replacement
range, carry the matching ID. Release, unscoped text and IME-session commits
do not inherit it. No synthesized text or reordered key delivery. Nested
scopes restore their previous owner, and text publication suspends native
interpretation ownership. FlexUI and Toad retain the numeric ID; other
providers leave it zero. The same native
keyDown: scope now emits one key_input_complete_event after the original
GLFW selector returns successfully, even if there were no text commits.
All associated commits precede completion; composition_observed reports
marked-text activity, not a claim that the IME consumed the key. A native
callback failure aborts completion and propagates through the owner pump;
consumers discard pending transactions on that error. Completion is not
another physical key event. The existing Window listener registry owns it.
The FlexUI router keeps a bounded stack of synchronous key scopes with
monotonic IDs, captures application generation and focus revision before
dispatch, and checks the same owner for associated text and completion.
Focus loss retires active scopes; changed focus/generation never receives
their text or completion. Out-of-order, repeated or unknown IDs are errors.
The same routed Event and Toad binding on:key_input_complete expose this
boundary; widget/terminal consumers can assemble one packet and discard
retired pending transactions on focus loss. Kitty encoding remains in
the terminal. No timestamp/last-key heuristic.
Linux native IME and strict clipboard completion are tracked in
vcpkg-cache #324/#325.

## Unified native text delivery

The former scalar-only char_event/listener is replaced by text_input_event
and the existing Window listener registry's text channel. GLFW's ordinary
character callback publishes a standalone Commit (ID 0). Future native
IME providers use unique nonzero session IDs: CompositionStart, zero or more
CompositionUpdate and Commit events, and CompositionEnd (including cancel).
A commit is one complete UTF-8 string, not synthesized key events or
multiple scalar callbacks. A session end does not itself insert text.
The provider must not duplicate native committed text through GLFW's
ordinary character callback. Text views are borrowed only for synchronous
delivery; FlexUI accepts at most 1 MiB per text event, validates UTF-8 using
Salts::Unicode and copies into the existing Event. Start/end have no text;
empty preedit is valid, committed text is nonempty and NUL-free.
CompositionUpdate may additionally carry a known caret as a UTF-8 byte offset
at a scalar boundary, including zero or the string end. No other event carries
this field; absence is not a synthesized cursor position. The same owned
FlexUI Event and controller snapshot preserve it; for unconsumed events,
Toad's record exposes `composition_caret` as the offset or -1 when absent.
Widget-consumed events do not invoke ordinary XML script bindings. An explicit
post-widget observation contract is separate work. Input and TextArea draw
the known caret and derive the native candidate anchor from the same widget
geometry; commit, end and focus retirement clear the preedit caret. This uses
the existing single-line preedit layout, not a new shaping or bidi engine.
CompositionUpdate additionally carries a bounded partition of UTF-8 clause ranges
(up to 1024). IMM GCS_COMPATTR/GCS_COMPCLAUSE changes retrieve the current
preedit and available metadata from the same HIMC. Attribute runs are used
when only attributes are supplied; a clause-only snapshot has Unknown
attributes. Absent metadata remains empty, rather than inventing native state.
Reject incomplete partitions, split Unicode scalars and unknown native
attributes. Both editable widgets share one underline policy: thin input,
thicker converted, emphasized target, error color. The existing text paint
and caret paths remain unchanged; the underline metrics retain the existing
single-line approximation, not full shaped glyph-boundary geometry. Clear
all metadata on commit/end/focus loss. The controller snapshot owns the same
clause ranges. For unconsumed events, Toad receives `composition_clauses` as
an ordered array of records (`begin`, `end`, `attribute`) through its existing
host ABI. Attributes use stable lowercase semantic names, not Windows constants.
No metadata or a non-composition event produces an empty array. The backing
record storage lives through the synchronous call; no borrowed native buffer
escapes. Widget consumption and event propagation are unchanged.
The native decoder regression uses real conversion code with captured-format
UTF-16 metadata, not a claim of live CJK IME device qualification.
Reference: https://learn.microsoft.com/en-us/windows/win32/intl/composition-string.

The input router records the application generation and focus revision for
each active native session. A focus change, even away and back, or application
replacement retires that owner. Late updates/commits for a retired ID are
ignored, not delivered to a new editor. Ordinary key events remain separate.
The real application regression covers multi-scalar commit, preedit
non-mutation, cancellation and late commit rejection. Existing IME widget
rendering and script Event kinds are retained.

This slice migrates the real GLFW text path and the application routing
contract. It does not yet implement a native Windows IMM/TSF, macOS marked
text, X11 XIM or Wayland text-input provider, candidate positioning, or
hardware/IME integration acceptance. Those providers must use this single
channel and retire the older example-only Win32 helper during migration.

## Windows IMM provider (first native slice)

The production GLFW Window installs one owner-thread Win32 subclass with
SetWindowSubclass, without replacing GLFW window user data or its ordinary
message handler. It reads GCS_COMPSTR / GCS_RESULTSTR from the actual HIMC
with bounded UTF-16 storage, strict Win32 conversion, and releases the
borrow before publishing callbacks. GCS_CURSORPOS also triggers a preedit
snapshot, including cursor-only changes. The Unicode code-unit position is
converted to a UTF-8 byte boundary; no-data is explicit absence, invalid
native offsets or conversion errors fail. Start, update, commit and end use the
existing text listener. Direct Unicode WM_IME_CHAR results are consumed
once (including surrogate pairs); handled result messages never pass to
the default procedure that could generate duplicate WM_CHAR. Ordinary
GLFW character delivery carries the currently active composition ID.
WM_IME_SETCONTEXT suppresses only the system composition display, not
candidate UI. The subclass is retired before Window destruction, and
callback failures propagate through the existing event-pump error state.

The existing Windows SDK lane executes a real HWND subclass/message
regression without GPU requirements. It covers start/end, Unicode
WM_IME_CHAR, surrogate pairs, canceled preedit, standalone conversion,
ordinary message forwarding and removal. It does not simulate a live
IME's GCS_COMPSTR/GCS_RESULTSTR buffer and does not establish actual
Chinese/Japanese/Korean input, TSF, candidate positioning or native
focus-cancellation behavior. Those are subsequent integration gates.
The older standalone example helper is not used by the production Window;
its callers still need migration to the shared host before deletion.

### Native candidate anchor and cancellation

The existing FlexUI input router now publishes its current composition ID and
logical caret anchor, or ID zero when that owner is absent/retired. WindowHost
synchronizes after each delivered native event, before pumping more native
events and after layout; no separate caret provider or DPI model. Win32 uses
the inverse of existing window-to-logical coordinates and sets the first
native IMM candidate list position with ImmSetCandidateWindow. Unchanged
coordinates do not trigger another native position request. A mismatched or
retired owner requests CPS_CANCEL through ImmNotifyIME once, keeps the native
session ID until the actual END notification, and suppresses its pending IMM
result/preedit events. Errors are not retried or converted to success.

The existing HWND regression sets and reads back candidate coordinates on a
real associated HIMC. The existing application test verifies actual caret
geometry and retirement after focus changes, including moving away and back.
These are not live candidate-window or language-IME cancellation evidence.
Native cancellation completion with an actual IME, candidate placement on
real HiDPI displays, multiple candidate lists, TSF and platform parity remain
open. The headless XML build still does not build the complete WindowHost;
actual desktop WindowHost integration requires its own existing application
test configuration, not a compile-only probe.

Native API references: https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immnotifyime
and https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immsetcandidatewindow .

## macOS Cocoa marked-text provider

The existing GLFW 3.4 Cocoa content view already receives NSTextInputClient
messages but does not forward marked text to its public character callback.
gCanvas installs one owner-thread, per-instance Objective-C subclass on that
view using the public runtime and glfwGetCocoaWindow. No global method swizzle,
replacement native window, GLFW private ivar access, extra event loop, or
second text provider. The original class and association are restored before
native window retirement. GLFW still owns key, pointer, focus and rendering.
The Cocoa insertText callback is the single macOS committed-text provider;
the GLFW scalar char callback is not registered on this platform.

Marked text is an owned NSAttributedString snapshot; native UTF-16 selection offsets
are converted to strict UTF-8 scalar boundaries. setMarkedText begins/updates
the session, insertText commits once and ends it, empty marked text cancels,
and unmarkText commits the current marked snapshot per AppKit's contract.
Owner retirement clears state before discardMarkedText, so synchronous native
callbacks during discard cannot deliver stale text. The same WindowHost
logical anchor is converted to view points then screen coordinates, with
invalidateCharacterCoordinates on change. Only marked-text replacement is
supported; arbitrary replacement in surrounding committed document text is
rejected rather than silently misapplied. The adapter advertises and retains
NSMarkedClauseSegmentAttributeName and NSUnderlineStyleAttributeName. Effective
attribute ranges and nonempty selection boundaries form a bounded UTF-8
partition. A selected range maps to Selected; thick/double underline maps to
Emphasized when not selected; other spans are Unknown rather than guessed
conversion states. The shared widgets emphasize both, and Toad exposes the
same semantic names. The native snapshot preserves attributes for AppKit
substring queries and untouched ranges in a partial marked replacement.
Exact underline patterns, colors and surrounding-document reconversion remain
explicit gaps. No real CJK IME
hardware or complex text layout parity is claimed.

The existing native SDK workflow runs the real hidden GLFW Cocoa view test
with GLFW_NO_API, delivering actual NSTextInputClient selectors and checking
session IDs, complete Unicode commits, selected range, screen anchor,
owner cancellation, isolation, attributed range ownership, partial replacement
and adapter retirement. This is not a live
IME input source selection test and does not exercise physical GPU rendering.
Apple contracts: https://developer.apple.com/documentation/appkit/nstextinputclient
and https://developer.apple.com/documentation/appkit/nstextinputcontext.

## Linux native composition dependency boundary

GLFW 3.4 owns X11 XIM/XIC, requests XIMPreeditNothing|XIMStatusNothing, and
filters events before converting committed text into scalar callbacks. Its
public native API exposes the display/window, not the owned input context or
preedit/whole-commit callbacks. Do not install a competing context or drain a
second event queue. A reusable native extension is tracked in
https://github.com/qigao/vcpkg-cache/issues/324; Linux composition is still
unqualified pending that provider. Wayland text-input-v3 needs its own native
seat/surface transaction contract; ordinary GLFW character delivery remains
unchanged. This pointer capture slice does not claim XIM support.
