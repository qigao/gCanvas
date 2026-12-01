#include "ime_macos.hpp"
#include "gcanvas/event.hpp"
#include "native_callback_error_state.hpp"
#include "window_listener_state.hpp"
#include "utf8.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3native.h>
#import <AppKit/AppKit.h>
#import <objc/runtime.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace gcanvas::detail
{
    namespace
    {
        char ime_owner_key;

        NSAttributedString* attributed_text(id value)
        {
            if ([value isKindOfClass:[NSAttributedString class]])
                return (NSAttributedString*)value;
            if ([value isKindOfClass:[NSString class]])
                return [[NSAttributedString alloc] initWithString:(NSString*)value];
            throw std::invalid_argument("invalid Cocoa text input object");
        }

        NSAttributedString* empty_marked()
        {
            static NSAttributedString* empty = [[NSAttributedString alloc] initWithString:@""];
            return empty;
        }

        std::string utf8(NSString* value)
        {
            if (value.length > maximum_text_input_bytes)
                throw std::length_error("Cocoa text exceeds UTF-16 unit limit");
            NSData* bytes = [value dataUsingEncoding:NSUTF8StringEncoding allowLossyConversion:NO];
            if (!bytes)
                throw std::invalid_argument("invalid Cocoa UTF-16 text");
            if (bytes.length > maximum_text_input_bytes)
                throw std::length_error("Cocoa text exceeds UTF-8 byte limit");
            if (!bytes.length)
                return {};
            const std::string_view text(static_cast<const char*>(bytes.bytes), bytes.length);
            visit_utf8(text, [](char32_t cp) {
                if (cp == 0) throw std::invalid_argument("Cocoa text contains NUL");
            });
            return std::string(text);
        }

        void validate_range(NSString* text, NSRange range)
        {
            if (range.location > text.length || range.length > text.length - range.location)
                throw std::invalid_argument("Cocoa selection or replacement is outside marked text");
            // Strict UTF-16 conversion rejects a boundary within a surrogate pair.
            utf8([text substringToIndex:range.location]);
            utf8([text substringToIndex:range.location + range.length]);
        }

        NSAttributedString* replace_marked(NSAttributedString* marked,
                                           NSAttributedString* inserted, NSRange replacement)
        {
            if (replacement.location == NSNotFound)
                return inserted;
            validate_range(marked.string, replacement);
            NSMutableAttributedString* updated = [marked mutableCopy];
            [updated replaceCharactersInRange:replacement withAttributedString:inserted];
            return updated;
        }

        std::vector<composition_clause> composition_clauses(NSAttributedString* marked,
                                                           NSRange selection)
        {
            const NSRange full = NSMakeRange(0, marked.length);
            const bool selected = selection.location != NSNotFound && selection.length != 0;
            bool has_metadata = selected;
            std::vector<composition_clause> clauses;
            std::size_t byte = 0;
            for (NSUInteger start = 0; start < full.length;)
            {
                NSRange clause_range{}, underline_range{};
                id clause = [marked attribute:NSMarkedClauseSegmentAttributeName
                                      atIndex:start longestEffectiveRange:&clause_range inRange:full];
                id underline = [marked attribute:NSUnderlineStyleAttributeName
                                         atIndex:start longestEffectiveRange:&underline_range inRange:full];
                if ((clause && ![clause isKindOfClass:[NSNumber class]]) ||
                    (underline && ![underline isKindOfClass:[NSNumber class]]))
                    throw std::invalid_argument("invalid Cocoa marked text attribute");

                NSUInteger end = std::min(NSMaxRange(clause_range), NSMaxRange(underline_range));
                if (selected)
                {
                    if (start < selection.location)
                        end = std::min(end, selection.location);
                    else if (start < NSMaxRange(selection))
                        end = std::min(end, NSMaxRange(selection));
                }
                if (clauses.size() == maximum_composition_clauses)
                    throw std::length_error("Cocoa composition clause limit exceeded");

                has_metadata = has_metadata || clause != nil || underline != nil;
                const NSInteger style = underline ? [(NSNumber*)underline integerValue] & 0xff : 0;
                composition_attribute attribute = composition_attribute::Unknown;
                if (selected && start >= selection.location && start < NSMaxRange(selection))
                    attribute = composition_attribute::Selected;
                else if (style == NSUnderlineStyleThick || style == NSUnderlineStyleDouble)
                    attribute = composition_attribute::Emphasized;
                // AppKit's presentation attributes do not indicate conversion status.
                const auto bytes = utf8([marked.string substringWithRange:NSMakeRange(start, end - start)]).size();
                clauses.push_back({byte, byte + bytes, attribute});
                byte += bytes;
                start = end;
            }
            if (!has_metadata) return {};
            return clauses;
        }

        std::string ordinary_text(std::string_view text)
        {
            // Preserve GLFW's separation of command/control/function keys
            // from ordinary text, while delivering one complete UTF-8 commit.
            std::string result;
            std::size_t offset = 0;
            visit_utf8(text, [&](char32_t cp) {
                const std::size_t length = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
                if (cp >= 32 && !(cp > 126 && cp < 160) && !(cp >= 0xf700 && cp <= 0xf7ff))
                    result.append(text.substr(offset, length));
                offset += length;
            });
            return result;
        }
    }

    struct MacIme::Impl
    {
        NSView* view;
        WindowListenerState& listeners;
        NativeCallbackErrorState& errors;
        Class original = Nil;
        Class installed = Nil;
        NSAttributedString* marked = empty_marked();
        NSRange selection = NSMakeRange(NSNotFound, 0);
        std::optional<NSPoint> anchor;
        std::uint64_t active = 0;
        std::uint64_t next = 1;
        bool cancelling = false;
        // The exact native key and interpretation scopes are independent.
        struct KeyScope
        {
            NSEvent* event;
            std::uint64_t id;
            bool saw_composition;
        };
        struct ScopeBinding
        {
            KeyScope*& slot;
            KeyScope* previous;
            ScopeBinding(KeyScope*& slot, KeyScope* scope) noexcept
                : slot(slot), previous(std::exchange(slot, scope)) {}
            ~ScopeBinding() { slot = previous; }
        };
        KeyScope* key_scope = nullptr;
        KeyScope* interpreting_scope = nullptr;
        std::uint64_t next_key_input = 1;

        Impl(GLFWwindow* window, WindowListenerState& ls, NativeCallbackErrorState& es)
            : view(nil), listeners(ls), errors(es)
        {
            if (![NSThread isMainThread])
                throw std::logic_error("Cocoa text input requires the main thread");
            NSWindow* native = glfwGetCocoaWindow(window);
            view = native.contentView;
            if (!view || ![view conformsToProtocol:@protocol(NSTextInputClient)])
                throw std::runtime_error("GLFW Cocoa view lacks NSTextInputClient");
            original = object_getClass(view);
            installed = subclass(original);
            if (objc_getAssociatedObject(view, &ime_owner_key))
                throw std::logic_error("Cocoa view already owns an IME adapter");
            objc_setAssociatedObject(view, &ime_owner_key, [NSValue valueWithPointer:this],
                                     OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            object_setClass(view, installed);
        }

        ~Impl() noexcept
        {
            if (active)
            {
                cancelling = true;
                clear();
                [[view inputContext] discardMarkedText];
            }
            object_setClass(view, original);
            objc_setAssociatedObject(view, &ime_owner_key, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        }

        static Impl& from(id self) noexcept
        {
            NSValue* owner = objc_getAssociatedObject(self, &ime_owner_key);
            return *static_cast<Impl*>(owner.pointerValue);
        }

        template<class Fn> void callback(Fn fn) noexcept
        {
            if (cancelling || errors.pending()) return;
            try { fn(); }
            catch (...) { errors.capture_current(); }
        }

        void publish(text_input_kind kind, std::uint64_t id, std::string_view text = {},
                     std::optional<std::size_t> caret = std::nullopt,
                     std::vector<composition_clause> clauses = {},
                     std::uint64_t key_input_id = 0)
        {
            // Do not attribute application reentry during text publication.
            ScopeBinding suspend(interpreting_scope, nullptr);
            listeners.publish(text_input_event{kind, id, text, caret,
                                               std::move(clauses), key_input_id});
        }

        std::uint64_t clear() noexcept
        {
            marked = empty_marked();
            selection = NSMakeRange(NSNotFound, 0);
            anchor.reset();
            return std::exchange(active, 0);
        }

        void end()
        {
            const auto id = clear();
            if (id) publish(text_input_kind::CompositionEnd, id);
        }

        void set_marked(id value, NSRange selected, NSRange replacement)
        {
            if (key_scope) key_scope->saw_composition = true;
            NSAttributedString* inserted = attributed_text(value);
            if (selected.location == NSNotFound)
            {
                if (selected.length)
                    throw std::invalid_argument("invalid absent Cocoa selection");
            }
            else
                validate_range(inserted.string, selected);
            NSAttributedString* updated = replace_marked(marked, inserted, replacement);
            const std::string text = utf8(updated.string);
            if (text.empty())
            {
                end();
                return;
            }
            std::optional<std::size_t> caret;
            if (selected.location != NSNotFound)
            {
                if (replacement.location != NSNotFound)
                    selected.location += replacement.location;
                validate_range(updated.string, selected);
                caret = utf8([updated.string substringToIndex:selected.location]).size();
            }
            auto clauses = composition_clauses(updated, selected);
            marked = [updated copy];
            selection = selected;
            if (!active)
            {
                if (!next)
                    throw std::overflow_error("Cocoa composition ID space exhausted");
                const auto id = next++;
                active = id;
                publish(text_input_kind::CompositionStart, id);
                // WindowHost may synchronously retire a newly rejected owner.
                if (active != id) return;
            }
            publish(text_input_kind::CompositionUpdate, active, text, caret, std::move(clauses));
        }

        void insert(id value, NSRange replacement)
        {
            NSAttributedString* inserted = replace_marked(marked, attributed_text(value), replacement);
            std::string text = utf8(inserted.string);
            if (!active)
            {
                NSEvent* event = interpreting_scope ? interpreting_scope->event : [NSApp currentEvent];
                if ((event.modifierFlags & NSEventModifierFlagCommand) != 0)
                    return;
                text = ordinary_text(text);
            }
            else if (key_scope)
                key_scope->saw_composition = true;
            const auto id = clear();
            const auto associated_key = !id && interpreting_scope &&
                !interpreting_scope->saw_composition && replacement.location == NSNotFound
                ? interpreting_scope->id : 0;
            if (!text.empty())
                publish(text_input_kind::Commit, id, text, std::nullopt, {}, associated_key);
            if (id) publish(text_input_kind::CompositionEnd, id);
        }

        void unmark()
        {
            if (!active) return;
            if (key_scope) key_scope->saw_composition = true;
            const auto text = utf8(marked.string);
            const auto id = clear();
            if (!text.empty()) publish(text_input_kind::Commit, id, text);
            publish(text_input_kind::CompositionEnd, id);
        }

        void synchronize(std::uint64_t owner, double x, double y)
        {
            if (!active) return;
            if (owner != active)
            {
                // Discard can synchronously invoke NSTextInputClient selectors.
                // Retire the owner before entering AppKit.
                const auto id = clear();
                cancelling = true;
                [[view inputContext] discardMarkedText];
                cancelling = false;
                publish(text_input_kind::CompositionEnd, id);
                return;
            }
            if (!std::isfinite(x) || !std::isfinite(y))
                throw std::invalid_argument("invalid Cocoa candidate coordinates");
            if (anchor && anchor->x == x && anchor->y == y) return;
            anchor = NSMakePoint(x, y);
            [[view inputContext] invalidateCharacterCoordinates];
        }

        std::string shifted_key_name(int scancode, bool released) const
        {
            NSEvent* event = key_scope ? key_scope->event : nil;
            if (!event || scancode != event.keyCode ||
                event.type != (released ? NSEventTypeKeyUp : NSEventTypeKeyDown))
                return {};
            if (@available(macOS 10.15, *))
            {
                NSString* shifted = [event charactersByApplyingModifiers:NSEventModifierFlagShift];
                if (!shifted) return {};
                return ordinary_text(utf8(shifted));
            }
            return {};
        }

        std::uint64_t begin_key_input(int scancode, bool released)
        {
            if (released || !key_scope || key_scope->event.type != NSEventTypeKeyDown ||
                scancode != key_scope->event.keyCode)
                return 0;
            if (key_scope->id)
                throw std::logic_error("Cocoa key scope already delivered a key");
            if (!next_key_input)
                throw std::overflow_error("Cocoa key input ID space exhausted");
            return key_scope->id = next_key_input++;
        }

        static void native_key(id self, SEL selector, NSEvent* event) noexcept
        {
            auto& owner = from(self);
            owner.callback([&] {
                KeyScope scope{event, 0, owner.active != 0};
                ScopeBinding key(owner.key_scope, &scope);
                ScopeBinding interpretation(owner.interpreting_scope, nullptr);
                using KeyMethod = void (*)(id, SEL, NSEvent*);
                auto method = reinterpret_cast<KeyMethod>(
                    class_getMethodImplementation(owner.original, selector));
                method(self, selector, event);
                // GLFW has returned from the complete native interpretation,
                // including every insertText: callback. No successful end on
                // a failed callback; the owner pump propagates the failure.
                if (scope.id && !owner.errors.pending())
                {
                    ScopeBinding retire_key(owner.key_scope, nullptr);
                    ScopeBinding retire_interpretation(owner.interpreting_scope, nullptr);
                    owner.listeners.publish(key_input_complete_event{
                        scope.id, scope.saw_composition});
                }
            });
        }

        static void native_interpret(id self, SEL selector, NSArray<NSEvent*>* events) noexcept
        {
            auto& owner = from(self);
            owner.callback([&] {
                auto* scope = owner.key_scope;
                // GLFW keyDown: hands its exact NSEvent to the interpreter
                // after the physical key callback. Never use a last-key guess.
                const bool matched = scope && scope->id && events.count == 1 &&
                    [events objectAtIndex:0] == scope->event &&
                    scope->event.type == NSEventTypeKeyDown;
                ScopeBinding binding(owner.interpreting_scope, matched ? scope : nullptr);
                using InterpretMethod = void (*)(id, SEL, NSArray<NSEvent*>*);
                auto method = reinterpret_cast<InterpretMethod>(
                    class_getMethodImplementation(owner.original, selector));
                method(self, selector, events);
            });
        }

        static void set_marked_text(id self, SEL, id value, NSRange selected, NSRange replacement) noexcept
        {
            auto& owner = from(self);
            owner.callback([&] { owner.set_marked(value, selected, replacement); });
        }

        static void insert_text(id self, SEL, id value, NSRange replacement) noexcept
        {
            auto& owner = from(self);
            owner.callback([&] { owner.insert(value, replacement); });
        }

        static void unmark_text(id self, SEL) noexcept
        {
            auto& owner = from(self);
            owner.callback([&] { owner.unmark(); });
        }

        static BOOL has_marked(id self, SEL) noexcept
        {
            return from(self).active != 0 ? YES : NO;
        }

        static NSRange marked_range(id self, SEL) noexcept
        {
            auto& owner = from(self);
            return owner.active ? NSMakeRange(0, owner.marked.length) : NSMakeRange(NSNotFound, 0);
        }

        static NSRange selected_range(id self, SEL) noexcept
        {
            return from(self).selection;
        }

        static NSAttributedString* substring(id self, SEL, NSRange proposed, NSRangePointer actual) noexcept
        {
            auto& owner = from(self);
            if (actual) *actual = NSMakeRange(NSNotFound, 0);
            if (!owner.active || proposed.location > owner.marked.length ||
                proposed.length > owner.marked.length - proposed.location)
                return nil;
            NSAttributedString* result = nil;
            owner.callback([&] {
                validate_range(owner.marked.string, proposed);
                result = [owner.marked attributedSubstringFromRange:proposed];
                if (actual) *actual = proposed;
            });
            return result;
        }

        static NSArray<NSAttributedStringKey>* valid_attributes(id, SEL) noexcept
        {
            return @[NSMarkedClauseSegmentAttributeName, NSUnderlineStyleAttributeName];
        }

        static NSUInteger character_index(id, SEL, NSPoint) noexcept
        {
            // This adapter has only the caret rect, not document hit testing.
            return NSNotFound;
        }

        static NSRect first_rect(id self, SEL, NSRange, NSRangePointer actual) noexcept
        {
            auto& owner = from(self);
            if (actual) *actual = NSMakeRange(NSNotFound, 0);
            if (!owner.anchor || !owner.view.window)
                return NSZeroRect;
            if (actual) *actual = owner.selection;
            const NSRect bounds = owner.view.bounds;
            const double y = owner.view.isFlipped ? NSMinY(bounds) + owner.anchor->y
                                                  : NSMaxY(bounds) - owner.anchor->y;
            const NSRect local = NSMakeRect(NSMinX(bounds) + owner.anchor->x, y, 1.0, 1.0);
            return [owner.view.window convertRectToScreen:[owner.view convertRect:local toView:nil]];
        }

        static Class subclass(Class base)
        {
            // The registered subclass contains no ivars; only the owned view
            // instances change class. Other GLFW windows remain untouched.
            static Class type = [base] {
                Class candidate = objc_allocateClassPair(base, "GCANVAS_CocoaTextInputView", 0);
                if (!candidate)
                    throw std::runtime_error("cannot allocate Cocoa text input subclass");
                const auto add = [&](SEL selector, IMP implementation) {
                    Method method = class_getInstanceMethod(base, selector);
                    if (!method || !class_addMethod(candidate, selector, implementation,
                                                     method_getTypeEncoding(method)))
                        throw std::runtime_error("cannot install Cocoa text input selector");
                };
                try
                {
                    add(@selector(keyDown:), reinterpret_cast<IMP>(native_key));
                    add(@selector(keyUp:), reinterpret_cast<IMP>(native_key));
                    add(@selector(interpretKeyEvents:), reinterpret_cast<IMP>(native_interpret));
                    add(@selector(setMarkedText:selectedRange:replacementRange:), reinterpret_cast<IMP>(set_marked_text));
                    add(@selector(insertText:replacementRange:), reinterpret_cast<IMP>(insert_text));
                    add(@selector(unmarkText), reinterpret_cast<IMP>(unmark_text));
                    add(@selector(hasMarkedText), reinterpret_cast<IMP>(has_marked));
                    add(@selector(markedRange), reinterpret_cast<IMP>(marked_range));
                    add(@selector(selectedRange), reinterpret_cast<IMP>(selected_range));
                    add(@selector(validAttributesForMarkedText), reinterpret_cast<IMP>(valid_attributes));
                    add(@selector(attributedSubstringForProposedRange:actualRange:), reinterpret_cast<IMP>(substring));
                    add(@selector(characterIndexForPoint:), reinterpret_cast<IMP>(character_index));
                    add(@selector(firstRectForCharacterRange:actualRange:), reinterpret_cast<IMP>(first_rect));
                }
                catch (...)
                {
                    objc_disposeClassPair(candidate);
                    throw;
                }
                objc_registerClassPair(candidate);
                return candidate;
            }();
            if (class_getSuperclass(type) != base)
                throw std::logic_error("unexpected Cocoa content view class");
            return type;
        }
    };

    MacIme::MacIme(GLFWwindow* window, WindowListenerState& listeners, NativeCallbackErrorState& errors)
        : impl_(std::make_unique<Impl>(window, listeners, errors)) {}
    MacIme::~MacIme() noexcept = default;
    std::uint64_t MacIme::active_id() const noexcept { return impl_->active; }
    std::string MacIme::shifted_key_name(int scancode, bool released) const
    {
        return impl_->shifted_key_name(scancode, released);
    }
    std::uint64_t MacIme::begin_key_input(int scancode, bool released)
    {
        return impl_->begin_key_input(scancode, released);
    }
    void MacIme::synchronize(std::uint64_t owner, double x, double y)
    {
        impl_->synchronize(owner, x, y);
    }
}
