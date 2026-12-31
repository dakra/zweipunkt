/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/NeverDestroyed.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/DOM/Node.h>
#include <LibWeb/DOM/Range.h>
#include <LibWeb/DOM/Text.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/NavigableContainer.h>
#include <LibWeb/Layout/RenderDocument.h>
#include <LibWeb/Page/EventHandler.h>
#include <LibWeb/Page/GuardedClick.h>
#include <LibWeb/Page/Page.h>

namespace Web::DOM {

// Defined in Bindings/Rust/src/html/navigable_scrolling/scroll_into_view.rs.
extern "C" void web_dom_scroll_part_of_element_into_view(Node&, CSSPixelRect const&, Bindings::ScrollLogicalPosition, ScrollIntoViewMode);

}

namespace Web {

// A click whose events are still to come.
struct ActiveGuardedClick {
    GuardedClick click;
    // The local root the press went to, from when it reached the page until it is cancelled.
    Optional<Optional<HTML::CrossProcessId>> pressed_root;
    // Once the click ended, what is still to come of it is dropped.
    bool ended { false };
    // The page has had the press of a drag, whose release is none of the click's events.
    bool awaits_release_of_drag { false };
};

// NB: A page that a script or a dialog holds up has the events of a click long after it ended, and one whose events
//     another process dropped never has them.
static constexpr size_t maximum_guarded_clicks = 64;

static Vector<ActiveGuardedClick>& guarded_clicks()
{
    static NeverDestroyed<Vector<ActiveGuardedClick>> clicks;
    return *clicks;
}

// A click whose release the page has had, until the tasks queued by then have run.
struct ReleasedClick {
    PageId page_id { 0 };
    u64 serial { 0 };
    Function<void(bool clicked)> on_finish;
};

static Vector<ReleasedClick>& released_clicks()
{
    static NeverDestroyed<Vector<ReleasedClick>> clicks;
    return *clicks;
}

static void finish_once_queued_tasks_have_run(PageId page_id, Function<void(bool clicked)> on_finish)
{
    static u64 s_last_serial = 0;
    auto serial = ++s_last_serial;
    released_clicks().append({ page_id, serial, move(on_finish) });
    // NB: The tasks that the release queued, such as the navigation of a form it submitted, run before this one.
    HTML::queue_a_task(HTML::Task::Source::Unspecified, HTML::main_thread_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(serial), [](auto& serial) {
        auto index = released_clicks().find_first_index_if([&](auto const& released) { return released.serial == serial; });
        if (!index.has_value())
            return;
        auto released = released_clicks().take(*index);
        released.on_finish(true);
    }));
}

static void end_click(ActiveGuardedClick& active)
{
    active.ended = true;
    if (auto on_finish = move(active.click.on_finish))
        on_finish(false);
}

static void end_expired_clicks()
{
    auto now = MonotonicTime::now();
    for (auto& active : guarded_clicks()) {
        if (!active.ended && active.click.expiry < now)
            end_click(active);
    }
}

void guard_click(GuardedClick click)
{
    end_expired_clicks();
    if (guarded_clicks().size() >= maximum_guarded_clicks)
        guarded_clicks().remove_first_matching([](auto const& active) { return active.ended; });
    guarded_clicks().append({ move(click), {} });
}

static GC::Ptr<HTML::LocalNavigable> root_with_id(Page& page, Optional<HTML::CrossProcessId> const& root_id)
{
    if (!root_id.has_value())
        return page.has_local_traversable() ? page.local_traversable().ptr() : nullptr;
    return as_if<HTML::LocalNavigable>(page.navigable_with_id(*root_id).ptr());
}

static void cancel_press(Page& page, Optional<HTML::CrossProcessId> const& root_id)
{
    if (auto root = root_with_id(page, root_id))
        (void)page.handle_mousecancel(*root);
}

void cancel_guarded_click(Page& page, u64 request_id)
{
    auto index = guarded_clicks().find_first_index_if([&](auto const& active) {
        return active.click.page_id == page.client().id() && active.click.request_id == request_id;
    });
    if (!index.has_value())
        return;
    auto& active = guarded_clicks()[*index];
    active.ended = true;
    active.click.on_finish = nullptr;
    auto pressed_root = exchange(active.pressed_root, {});
    if (active.awaits_release_of_drag)
        guarded_clicks().remove(*index);
    if (!pressed_root.has_value())
        return;
    // NB: No handler of the page runs inside a script that waits, as in a dialog. The task runs once the script is done.
    if (HTML::main_thread_event_loop().execution_paused()) {
        HTML::queue_a_task(HTML::Task::Source::Unspecified, HTML::main_thread_event_loop(), nullptr, GC::create_function(GC::Heap::the(), GC::captures(GC::Ref { page }, *pressed_root), [](auto& page, auto& root_id) {
            cancel_press(*page, root_id);
        }));
        return;
    }
    // NB: The handlers of the page that this runs can have other clicks come and go.
    cancel_press(page, *pressed_root);
}

void forget_guarded_clicks(PageId page_id)
{
    guarded_clicks().remove_all_matching([&](auto const& active) { return active.click.page_id == page_id; });
    released_clicks().remove_all_matching([&](auto const& released) { return released.page_id == page_id; });
}

bool has_guarded_press(PageId page_id)
{
    return any_of(guarded_clicks(), [&](auto const& active) {
        return active.click.page_id == page_id && active.pressed_root.has_value() && !active.ended && !active.awaits_release_of_drag;
    });
}

GC::Ptr<DOM::Node> node_hit_from_local_root(HTML::LocalNavigable& root, CSSPixelPoint visual_viewport_position)
{
    auto document = root.active_document();
    if (!document || !document->is_fully_active())
        return {};
    // NB: The hit test goes into the documents of same-process frames, which are laid out as they would be for an event.
    for (auto& navigable : root.hosted_inclusive_descendant_navigables()) {
        if (auto navigable_document = navigable->active_document(); navigable_document && navigable_document->is_fully_active())
            navigable_document->update_layout(DOM::UpdateLayoutReason::EventHandlerHandleMouseDown);
    }
    return root.event_handler().target_node_for_mouse_position(visual_viewport_position);
}

bool is_in_flat_tree_of(DOM::Node const& element, DOM::Node const& node)
{
    for (auto const* around = &node; around; around = around->flat_tree_parent()) {
        if (around == &element)
            return true;
    }
    return false;
}

void scroll_text_into_view(DOM::Text& text)
{
    auto& document = text.document();
    auto range = DOM::Range::create(text, 0, text, text.length());
    document.update_layout(DOM::UpdateLayoutReason::ElementScrollIntoView);
    DOM::web_dom_scroll_into_view(nullptr, range.ptr(), Bindings::ScrollBehavior::Instant, Bindings::ScrollLogicalPosition::Center, Bindings::ScrollLogicalPosition::Center, DOM::ScrollIntoViewMode::IfNeeded);
}

void scroll_part_into_view(DOM::Element& element, CSSPixelRect const& part, ScrollPartIntoView scroll)
{
    if (scroll == ScrollPartIntoView::ToTheMiddle)
        DOM::web_dom_scroll_part_of_element_into_view(element, part, Bindings::ScrollLogicalPosition::Center, DOM::ScrollIntoViewMode::IfNeeded);
    else
        DOM::web_dom_scroll_part_of_element_into_view(element, part, Bindings::ScrollLogicalPosition::Nearest, DOM::ScrollIntoViewMode::Always);
}

static bool hits_target(GuardedClick const& click, DOM::Node const* hit)
{
    if (!hit)
        return false;
    return click.target.visit(
        [&](UniqueNodeID element_id) {
            auto const* element = DOM::Node::from_unique_id(element_id);
            return element && is_in_flat_tree_of(*element, *hit);
        },
        [&](HTML::CrossProcessId frame_id) {
            auto const* container = as_if<HTML::NavigableContainer>(*hit);
            return container && HTML::content_navigable(*container) && HTML::content_navigable(*container)->id() == frame_id;
        });
}

GuardedClickDecision decide_guarded_click(Page& page, HTML::LocalNavigable& root, Optional<HTML::CrossProcessId> const& root_id, MouseEvent const& event, Function<void()>& after_dispatch)
{
    end_expired_clicks();
    auto page_id = page.client().id();
    auto is_release = event.type == MouseEvent::Type::MouseUp;
    if (is_release)
        guarded_clicks().remove_all_matching([&](auto const& active) { return active.click.page_id == page_id && active.click.root == root_id && active.awaits_release_of_drag; });
    auto index = guarded_clicks().find_first_index_if([&](auto const& active) {
        return active.click.page_id == page_id && active.click.root == root_id && active.click.event_ids.contains_slow(event.id);
    });
    if (!index.has_value())
        return GuardedClickDecision::NotGuarded;

    auto& active = guarded_clicks()[*index];
    auto is_last = event.id == active.click.event_ids.last();
    if (!active.ended && !hits_target(active.click, node_hit_from_local_root(root, page.device_to_css_point(event.position)).ptr()))
        end_click(active);
    if (active.ended) {
        auto cancel_press = is_last && active.pressed_root.has_value();
        if (is_last)
            guarded_clicks().remove(*index);
        return cancel_press ? GuardedClickDecision::DropAndCancelPress : GuardedClickDecision::Drop;
    }

    if (event.type == MouseEvent::Type::MouseDown)
        active.pressed_root = root_id;
    if (is_last) {
        auto on_finish = move(active.click.on_finish);
        auto is_for_element = active.click.target.has<UniqueNodeID>();
        auto request_id = active.click.request_id;
        if (is_release)
            guarded_clicks().remove(*index);
        // NB: The page can host documents around the frame of the element too, each root of which has a guard.
        after_dispatch = [page_id, request_id, root_id, is_release, is_for_element, on_finish = move(on_finish)]() mutable {
            if (!is_release) {
                for (auto& pressed : guarded_clicks()) {
                    if (pressed.click.page_id == page_id && pressed.click.request_id == request_id && pressed.click.root == root_id)
                        pressed.awaits_release_of_drag = true;
                }
            }
            if (on_finish && is_for_element)
                finish_once_queued_tasks_have_run(page_id, move(on_finish));
        };
    }
    return GuardedClickDecision::Dispatch;
}

}
