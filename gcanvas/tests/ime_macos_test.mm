#include "ime_macos.hpp"
#include "native_callback_error_state.hpp"
#include "window_listener_state.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3native.h>
#import <AppKit/AppKit.h>
#import <objc/runtime.h>

#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using Kind = gcanvas::text_input_kind;
    struct Record
    {
        Kind kind;
        std::uint64_t id;
        std::string text;
        std::optional<std::size_t> caret;
        std::vector<gcanvas::composition_clause> clauses;
        std::uint64_t key_input_id;
    };
    void require(bool condition, const char* message)
    {
        if (!condition) throw std::runtime_error(message);
    }
    struct Glfw
    {
        Glfw() { require(glfwInit() == GLFW_TRUE, "glfwInit failed"); }
        ~Glfw() { glfwTerminate(); }
    };
    using Window = std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)>;
    Window make_window()
    {
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        Window window(glfwCreateWindow(200, 120, "Cocoa IME", nullptr, nullptr), glfwDestroyWindow);
        require(bool(window), "native Cocoa window creation failed");
        return window;
    }
    void run()
    {
        Glfw glfw;
        auto first = make_window();
        auto second = make_window();
        NSWindow* native = glfwGetCocoaWindow(first.get());
        NSWindow* sibling = glfwGetCocoaWindow(second.get());
        NSView* view = native.contentView;
        Class original = object_getClass(view);
        auto listeners = std::make_shared<gcanvas::detail::WindowListenerState>();
        gcanvas::detail::NativeCallbackErrorState errors;
        std::vector<Record> records;
        struct Completion { gcanvas::key_input_complete_event event; std::size_t text_count; };
        std::vector<Completion> completions;
        auto completion_subscription = listeners->subscribe_key_input_complete(
            [&](gcanvas::key_input_complete_event event) {
                completions.push_back({event, records.size()});
            });
        auto subscription = listeners->subscribe_text([&](gcanvas::text_input_event event) {
            records.push_back({event.kind, event.composition_id, std::string(event.text),
                               event.composition_caret, std::move(event.composition_clauses), event.key_input_id});
        });
        const NSRange absent = NSMakeRange(NSNotFound, 0);
        {
            gcanvas::detail::MacIme ime(first.get(), *listeners, errors);
            id<NSTextInputClient> client = (id<NSTextInputClient>)view;
            require(object_getClass(view) != original && object_getClass(sibling.contentView) == original,
                    "adapter must be per view");
            [client setMarkedText:@"中文🙂" selectedRange:NSMakeRange(2, 0) replacementRange:absent];
            errors.rethrow_pending();
            const auto id = ime.active_id();
            require(id && records.size() == 2 && records[0].kind == Kind::CompositionStart &&
                    records[1].kind == Kind::CompositionUpdate && records[1].id == id &&
                    records[1].text == "中文🙂" && records[1].caret == 6,
                    "marked UTF-16 to UTF-8 session failed");
            require([client hasMarkedText] && NSEqualRanges([client markedRange], NSMakeRange(0, 4)) &&
                    NSEqualRanges([client selectedRange], NSMakeRange(2, 0)), "native ranges mismatch");
            ime.synchronize(id, 12, 24);
            NSRange actual = absent;
            NSRect screen = [client firstRectForCharacterRange:NSMakeRange(2, 0) actualRange:&actual];
            const NSRect bounds = view.bounds;
            const NSRect local = NSMakeRect(NSMinX(bounds) + 12,
                view.isFlipped ? NSMinY(bounds) + 24 : NSMaxY(bounds) - 24, 1, 1);
            const NSRect expected = [native convertRectToScreen:[view convertRect:local toView:nil]];
            require(NSEqualRanges(actual, NSMakeRange(2, 0)) &&
                    std::abs(screen.origin.x - expected.origin.x) < 0.001 &&
                    std::abs(screen.origin.y - expected.origin.y) < 0.001, "candidate anchor mismatch");
            [client insertText:@"中文🙂" replacementRange:absent];
            errors.rethrow_pending();
            require(records.size() == 4 && records[2].kind == Kind::Commit &&
                    records[2].text == "中文🙂" && records[2].id == id &&
                    records[3].kind == Kind::CompositionEnd && records[3].id == id &&
                    !ime.active_id() && ![client hasMarkedText], "commit must end exactly once");
            [client unmarkText];
            require(records.size() == 4, "unmark duplicated commit");
            [client setMarkedText:@"文" selectedRange:NSMakeRange(1, 0) replacementRange:absent];
            errors.rethrow_pending();
            const auto cancelled = ime.active_id();
            require(cancelled > id, "native session ID reused");
            ime.synchronize(0, 0, 0);
            errors.rethrow_pending();
            require(records.size() == 7 && records.back().kind == Kind::CompositionEnd &&
                    records.back().id == cancelled && ![client hasMarkedText], "owner cancellation committed text");
            [client insertText:@"🙂" replacementRange:absent];
            errors.rethrow_pending();
            require(records.size() == 8 && records.back().kind == Kind::Commit &&
                    records.back().id == 0 && records.back().text == "🙂", "ordinary Unicode commit failed");
            [client setMarkedText:@"ok" selectedRange:NSMakeRange(2, 0) replacementRange:absent];
            errors.rethrow_pending();
            [client unmarkText];
            errors.rethrow_pending();
            require(records.size() == 12 && records[10].kind == Kind::Commit &&
                    records[10].text == "ok" && records[11].kind == Kind::CompositionEnd,
                    "unmark did not commit once");

            using Attr = gcanvas::composition_attribute;
            NSArray* accepted = [client validAttributesForMarkedText];
            require([accepted containsObject:NSMarkedClauseSegmentAttributeName] &&
                    [accepted containsObject:NSUnderlineStyleAttributeName], "marked attributes not advertised");
            NSMutableAttributedString* attributed = [[NSMutableAttributedString alloc] initWithString:@"中文🙂"];
            [attributed addAttributes:@{NSMarkedClauseSegmentAttributeName:@0,
                                        NSUnderlineStyleAttributeName:@(NSUnderlineStyleThick)}
                                range:NSMakeRange(0, 2)];
            [attributed addAttributes:@{NSMarkedClauseSegmentAttributeName:@1,
                                        NSUnderlineStyleAttributeName:@(NSUnderlineStyleSingle)}
                                range:NSMakeRange(2, 2)];
            [client setMarkedText:attributed selectedRange:NSMakeRange(2, 2) replacementRange:absent];
            errors.rethrow_pending();
            const auto attributed_id = ime.active_id();
            require(records.size() == 14 && records.back().id == attributed_id &&
                    records.back().caret == 6 && records.back().clauses.size() == 2,
                    "attributed session not delivered");
            const auto& clauses = records.back().clauses;
            require(clauses[0].begin == 0 && clauses[0].end == 6 && clauses[0].attribute == Attr::Emphasized &&
                    clauses[1].begin == 6 && clauses[1].end == 10 && clauses[1].attribute == Attr::Selected,
                    "Cocoa clause/selection byte offsets or state mismatch");
            // Snapshot must own original attributes, including after a partial replacement.
            [attributed removeAttribute:NSMarkedClauseSegmentAttributeName range:NSMakeRange(0, 4)];
            NSRange returned = absent;
            NSAttributedString* snapshot = [client attributedSubstringForProposedRange:NSMakeRange(2, 2)
                                                                            actualRange:&returned];
            require(snapshot && NSEqualRanges(returned, NSMakeRange(2, 2)) &&
                    [[snapshot attribute:NSMarkedClauseSegmentAttributeName atIndex:0 effectiveRange:nullptr] isEqual:@1],
                    "marked attributes not owned");
            [client setMarkedText:@"新" selectedRange:NSMakeRange(1, 0) replacementRange:NSMakeRange(0, 1)];
            errors.rethrow_pending();
            require(records.size() == 15 && records.back().id == attributed_id && records.back().text == "新文🙂" &&
                    records.back().caret == 3, "partial marked replacement failed");
            snapshot = [client attributedSubstringForProposedRange:NSMakeRange(2, 2) actualRange:&returned];
            require(snapshot && [[snapshot attribute:NSMarkedClauseSegmentAttributeName atIndex:0
                                      effectiveRange:nullptr] isEqual:@1], "partial replacement lost untouched metadata");
            [client insertText:@"新文🙂" replacementRange:absent];
            errors.rethrow_pending();
            require(records.size() == 17 && records[15].kind == Kind::Commit && records[15].text == "新文🙂" &&
                    records[15].clauses.empty() && records[16].kind == Kind::CompositionEnd &&
                    records[16].clauses.empty(), "metadata leaked into commit or end");
            for (const auto& record : records)
                require(!record.key_input_id, "non-key or IME commit acquired a key association");

            // Invoke actual Cocoa key selectors on the existing GLFW view.
            // Use an independent native event translation as the oracle; the
            // hosted runner's keyboard layout is not assumed to be US.
            struct KeyProbe
            {
                gcanvas::detail::MacIme* ime;
                std::vector<std::string> shifted;
                std::vector<int> actions;
                std::vector<std::uint64_t> ids;
            } probe{&ime, {}, {}, {}};
            glfwSetWindowUserPointer(first.get(), &probe);
            glfwSetKeyCallback(first.get(), [](GLFWwindow* window, int, int scan, int action, int) {
                auto& p = *static_cast<KeyProbe*>(glfwGetWindowUserPointer(window));
                p.shifted.push_back(p.ime->shifted_key_name(scan, action == GLFW_RELEASE));
                p.actions.push_back(action);
                p.ids.push_back(p.ime->begin_key_input(scan, action == GLFW_RELEASE));
            });
            const auto event_for = [&](NSEventType type) {
                return [NSEvent keyEventWithType:type location:NSZeroPoint
                                  modifierFlags:NSEventModifierFlagCommand
                                       timestamp:0 windowNumber:native.windowNumber context:nil
                                      characters:@"a" charactersIgnoringModifiers:@"a"
                                       isARepeat:NO keyCode:0];
            };
            NSEvent* down = event_for(NSEventTypeKeyDown);
            NSEvent* up = event_for(NSEventTypeKeyUp);
            require(down && up, "native key event creation failed");
            std::string expected_down, expected_up;
            if (@available(macOS 10.15, *))
            {
                NSString* shifted_down = [down charactersByApplyingModifiers:NSEventModifierFlagShift];
                NSString* shifted_up = [up charactersByApplyingModifiers:NSEventModifierFlagShift];
                if (shifted_down.UTF8String) expected_down = shifted_down.UTF8String;
                if (shifted_up.UTF8String) expected_up = shifted_up.UTF8String;
            }
            [view keyDown:down];
            [view keyUp:up];
            errors.rethrow_pending();
            require(probe.actions == std::vector<int>{GLFW_PRESS, GLFW_RELEASE} &&
                    probe.shifted == std::vector<std::string>{expected_down, expected_up},
                    "scoped native Shift translation or key delivery mismatch");
            require(ime.shifted_key_name(0, false).empty() &&
                    ime.shifted_key_name(0, true).empty(),
                    "native key scope escaped its selector");
            require(completions.size() == 1 && completions[0].event.key_input_id == probe.ids[0] &&
                    !completions[0].event.composition_observed,
                    "command key without text did not complete exactly once");
            require(!ime.begin_key_input(0, false) && probe.ids.size() == 2 &&
                    probe.ids[0] && !probe.ids[1], "release or retired scope acquired an ID");

            const auto ordinary_for = [&](NSEventType type, BOOL repeat) {
                return [NSEvent keyEventWithType:type location:NSZeroPoint
                                  modifierFlags:0 timestamp:0 windowNumber:native.windowNumber
                                        context:nil characters:@"a" charactersIgnoringModifiers:@"a"
                                       isARepeat:repeat keyCode:0];
            };
            const auto before = records.size();
            [view keyDown:ordinary_for(NSEventTypeKeyDown, NO)];
            errors.rethrow_pending();
            require(probe.ids.size() == 3 && probe.ids[2] > probe.ids[0] &&
                    records.size() == before + 1 && records.back().kind == Kind::Commit &&
                    records.back().id == 0 && records.back().text == "a" &&
                    records.back().key_input_id == probe.ids[2],
                    "native interpretation did not associate its actual commit");
            require(completions.size() == 2 && completions.back().event.key_input_id == probe.ids[2] &&
                    completions.back().text_count == before + 1,
                    "press completed before its commit or did not complete");
            [view keyDown:ordinary_for(NSEventTypeKeyDown, YES)];
            errors.rethrow_pending();
            require(probe.ids.size() == 4 && probe.ids[3] > probe.ids[2] &&
                    probe.actions.back() == GLFW_REPEAT && records.size() == before + 2 &&
                    records.back().key_input_id == probe.ids[3] && records.back().text == "a",
                    "native repeat reused a key input ID");
            require(completions.size() == 3 && completions.back().event.key_input_id == probe.ids[3] &&
                    completions.back().text_count == before + 2,
                    "repeat completed before its commit or did not complete");
            [view keyUp:ordinary_for(NSEventTypeKeyUp, NO)];
            errors.rethrow_pending();
            require(probe.ids.size() == 5 && !probe.ids.back() &&
                    records.size() == before + 2, "release changed text association");
            [client insertText:@"outside" replacementRange:absent];
            errors.rethrow_pending();
            require(records.size() == before + 3 && records.back().text == "outside" &&
                    !records.back().key_input_id, "standalone commit reused the previous key ID");
            require(completions.size() == 3, "release or standalone text completed a key scope");
            glfwSetKeyCallback(first.get(), nullptr);
            glfwSetWindowUserPointer(first.get(), nullptr);
        }
        require(object_getClass(view) == original && object_getClass(sibling.contentView) == original,
                "original view class not restored");
    }
}

int main()
{
    @autoreleasepool
    {
        try { run(); }
        catch (const std::exception& error) { std::fprintf(stderr, "%s\n", error.what()); return 1; }
    }
    return 0;
}
