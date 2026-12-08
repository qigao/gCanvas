#include "native_callback_error_state.hpp"
#include "window_listener_state.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include "tinytest.hpp"

static_assert(!std::is_copy_constructible_v<gcanvas::WindowListenerSubscription>);
static_assert(!std::is_copy_assignable_v<gcanvas::WindowListenerSubscription>);
static_assert(std::is_nothrow_move_constructible_v<gcanvas::WindowListenerSubscription>);
static_assert(std::is_nothrow_move_assignable_v<gcanvas::WindowListenerSubscription>);

suite("gcanvas window listener") {
    it("delivers and releases window listeners") {

    auto listeners = std::make_shared<gcanvas::detail::WindowListenerState>();

    int persistent_calls = 0;
    listeners->add_resize([&](gcanvas::resize_event) { ++persistent_calls; });
    listeners->publish(gcanvas::resize_event{64, 48});
    check(!(persistent_calls != 1));

    int scoped_calls = 0;
    {
        auto subscription =
            listeners->subscribe_resize([&](gcanvas::resize_event) { ++scoped_calls; });
        check(!(!subscription.active()));
        auto moved = std::move(subscription);
        check(!(subscription.active() || !moved.active()));
        listeners->publish(gcanvas::resize_event{80, 60});
    }
    listeners->publish(gcanvas::resize_event{96, 72});
    check(!(scoped_calls != 1 || persistent_calls != 3));

    int removed_later_calls = 0;
    gcanvas::WindowListenerSubscription later;
    auto earlier = listeners->subscribe_focus([&](gcanvas::focus_event) { later.reset(); });
    later = listeners->subscribe_focus([&](gcanvas::focus_event) { ++removed_later_calls; });
    listeners->publish(gcanvas::focus_event{true});
    check(!(!earlier.active() || later.active() || removed_later_calls != 0));

    int self_calls = 0;
    gcanvas::WindowListenerSubscription self;
    self = listeners->subscribe_close([&](gcanvas::close_event) {
        ++self_calls;
        self.reset();
    });
    listeners->publish(gcanvas::close_event{});
    listeners->publish(gcanvas::close_event{});
    check(!(self.active() || self_calls != 1));

    int added_during_delivery_calls = 0;
    gcanvas::WindowListenerSubscription added_during_delivery;
    auto adding = listeners->subscribe_scroll([&](gcanvas::scroll_event) {
        if (!added_during_delivery.active())
        {
            added_during_delivery = listeners->subscribe_scroll(
                [&](gcanvas::scroll_event) { ++added_during_delivery_calls; });
        }
    });
    listeners->publish(gcanvas::scroll_event{0.0, 1.0});
    check(!(added_during_delivery_calls != 0));
    listeners->publish(gcanvas::scroll_event{0.0, 1.0});
    check(!(!adding.active() || added_during_delivery_calls != 1));

    int reset_calls = 0;
    listeners->add_resize([&](gcanvas::resize_event) { ++reset_calls; });
    listeners->add_mouse_move([&](gcanvas::mouse_move_event) { ++reset_calls; });
    listeners->add_mouse_button([&](gcanvas::mouse_button_event) { ++reset_calls; });
    listeners->add_key([&](gcanvas::key_event) { ++reset_calls; });
    auto completion = listeners->subscribe_key_input_complete([&](gcanvas::key_input_complete_event) { ++reset_calls; });
    listeners->add_key_input_complete([&](gcanvas::key_input_complete_event) { ++reset_calls; });
    listeners->add_text([&](gcanvas::text_input_event) { ++reset_calls; });
    listeners->add_scroll([&](gcanvas::scroll_event) { ++reset_calls; });
    listeners->add_focus([&](gcanvas::focus_event) { ++reset_calls; });
    listeners->add_close([&](gcanvas::close_event) { ++reset_calls; });
    listeners->reset();
    listeners->publish(gcanvas::resize_event{1, 1});
    listeners->publish(gcanvas::mouse_move_event{1.0, 1.0});
    listeners->publish(gcanvas::mouse_button_event{});
    listeners->publish(gcanvas::key_event{});
    listeners->publish(gcanvas::key_input_complete_event{1, false});
    listeners->publish(gcanvas::text_input_event{});
    listeners->publish(gcanvas::scroll_event{});
    listeners->publish(gcanvas::focus_event{false});
    listeners->publish(gcanvas::close_event{});
    check(!(reset_calls != 0 || completion.active() || earlier.active() || adding.active() || added_during_delivery.active()));

    int reset_during_delivery_calls = 0;
    auto resetting = listeners->subscribe_focus([&](gcanvas::focus_event) {
        ++reset_during_delivery_calls;
        listeners->reset();
    });
    auto reset_before_call =
        listeners->subscribe_focus([&](gcanvas::focus_event) { ++reset_during_delivery_calls; });
    listeners->publish(gcanvas::focus_event{false});
    listeners->publish(gcanvas::focus_event{true});
    check(!(reset_during_delivery_calls != 1 || resetting.active() || reset_before_call.active()));

    bool rejected_empty_callback = false;
    try
    {
        listeners->subscribe_close({});
    }
    catch (const std::invalid_argument&)
    {
        rejected_empty_callback = true;
    }
    check(!(!rejected_empty_callback));

    gcanvas::WindowListenerSubscription orphan;
    {
        auto temporary = std::make_shared<gcanvas::detail::WindowListenerState>();
        orphan = temporary->subscribe_close([](gcanvas::close_event) {});
        check(!(!orphan.active()));
    }
    check(!(orphan.active()));
    orphan.reset();

    gcanvas::detail::NativeCallbackErrorState callback_errors;
    try
    {
        throw std::runtime_error("first native callback failure");
    }
    catch (...)
    {
        callback_errors.capture_current();
    }
    try
    {
        throw std::logic_error("later native callback failure");
    }
    catch (...)
    {
        callback_errors.capture_current();
    }
    check(!(!callback_errors.pending()));
    try
    {
        callback_errors.rethrow_pending();
check(false, "unsatisfied scenario guard");
    }
    catch (const std::runtime_error& error)
    {
        check(!(std::string(error.what()) != "first native callback failure"));
    }
    check(!(callback_errors.pending()));
    callback_errors.rethrow_pending();

    std::string delivered;
    auto text_subscription = listeners->subscribe_text([&](gcanvas::text_input_event event) {
        delivered.assign(event.text);
    });
    {
        std::string payload = "\xe4\xb8\xad\xe6\x96\x87";
        listeners->publish(gcanvas::text_input_event{gcanvas::text_input_kind::Commit, 0, payload});
    }
    check(!(delivered != "\xe4\xb8\xad\xe6\x96\x87"));
    text_subscription.reset();
    listeners->publish(gcanvas::text_input_event{gcanvas::text_input_kind::Commit, 0, "late"});
    check(!(delivered != "\xe4\xb8\xad\xe6\x96\x87"));
    }
}
