/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! What the hints, the outline and the element actions of WebContent ask of the elements of a page, for C++.

use core::ffi::c_void;
use core::ptr::NonNull;

use crate::dom::bindings::OnMainThreadByContract;
use crate::dom::collection::for_each_label;
use crate::dom::cssom_view::client_rects_of;
use crate::dom::editability;
use crate::dom::element_visibility::CheckVisibilityOptions;
use crate::dom::element_visibility::check_visibility;
use crate::dom::entry_node::EntryNode;
use crate::dom::node::NodeCell;
use crate::dom::range::RangeCell;
use crate::dom::range::RangeException;
use crate::dom::range::SetBoundaryPoints;
use crate::dom::range::range_set_boundary_points;
use crate::dom::selector_query::with_query_selector_all;
use crate::dom::slots::assign_slottables_of_slot_if_needed;
use crate::html::aria_role::role_name;
use crate::html::aria_role::role_or_default;
use crate::html::date_time_fields;
use crate::html::inertness::blocking_modal_dialog;
use crate::html::input_interaction;
use crate::html::input_state;
use crate::html::label::is_labelable;
use crate::layout::FfiCssPixelRect;

/// Takes a node, with the context that the caller gave.
type PushNode = unsafe extern "C" fn(*mut c_void, NonNull<NodeCell>);

/// Gives `name` the ASCII code units of the name of the role of `element`, a static string, and answers whether it has a
/// role.
/// https://w3c.github.io/core-aam/#roleMappingComputedRole
#[unsafe(no_mangle)]
pub extern "C" fn rust_page_computed_role(element: EntryNode<'_>, name: &mut ak::Span<'static, u8>) -> bool {
    let (mut main_thread, element) = element.enter();
    let Some(role) = role_or_default(&mut main_thread, element) else {
        return false;
    };
    *name = ak::Span::new(role_name(role).as_bytes());
    true
}

/// The value of `input`, an input element, as the raw word of a reference to a string that passes to the caller.
/// https://html.spec.whatwg.org/multipage/input.html#dom-input-value
#[unsafe(no_mangle)]
pub extern "C" fn rust_page_input_value(input: EntryNode<'_>) -> usize {
    let (mut main_thread, input) = input.enter();
    input_state::value(&mut main_thread, input).into_raw()
}

/// The user picked `color`, a simple color whose raw reference passes in, for `input`, and closed the picker. Runs
/// script.
///
/// # Safety
///
/// `color` must be a raw reference to a string.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_page_pick_color(input: EntryNode<'_>, color: usize) {
    let (mut main_thread, input) = input.enter();
    // SAFETY: The caller passes one reference to the string.
    let color = unsafe { ak::Utf16String::from_raw_owned(color) };
    input_interaction::did_pick_color(&mut main_thread, input, color, true);
}

/// The user picked `value`, whose raw reference passes in, in the date picker of `input`. Runs script.
///
/// # Safety
///
/// `value` must be a raw reference to a string.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_page_pick_date(input: EntryNode<'_>, value: usize) {
    let (mut main_thread, input) = input.enter();
    // SAFETY: The caller passes one reference to the string.
    let value = unsafe { ak::Utf16String::from_raw_owned(value) };
    date_time_fields::date_picker_closed(&mut main_thread, input, Some(value));
}

/// https://html.spec.whatwg.org/multipage/interaction.html#editing-host
#[unsafe(no_mangle)]
pub extern "C" fn rust_page_is_editing_host(node: EntryNode<'_>) -> bool {
    let (main_thread, node) = node.enter();
    editability::is_editing_host(&main_thread, node)
}

/// The dialog that blocks `document`, if any.
/// https://html.spec.whatwg.org/multipage/interactive-elements.html#blocked-by-a-modal-dialog
#[unsafe(no_mangle)]
pub extern "C" fn rust_page_blocking_modal_dialog(document: EntryNode<'_>) -> Option<NonNull<NodeCell>> {
    let (_, document) = document.enter();
    blocking_modal_dialog(document).map(|dialog| NonNull::from(dialog.cell()))
}

/// Whether `element` has a box and its visibility is visible, and, where `check_opacity` says so, neither it nor what it
/// is in is transparent. Brings layout up to date.
/// https://drafts.csswg.org/cssom-view/#dom-element-checkvisibility
///
/// # Safety
///
/// The element must be live, and the call must be made on the main thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_page_is_visible(element: &NodeCell, check_opacity: bool) -> bool {
    let options = CheckVisibilityOptions {
        opacity_property: check_opacity,
        visibility_property: true,
        ..Default::default()
    };
    // SAFETY: Guaranteed by the caller.
    check_visibility(unsafe { OnMainThreadByContract::new() }, element, options)
}

/// Hands the rects that getClientRects() answers for `element` to `push_rect`, in order.
/// https://drafts.csswg.org/cssom-view/#dom-element-getclientrects
///
/// # Safety
///
/// The callback must be sound to call with `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_page_client_rects(
    element: EntryNode<'_>,
    context: *mut c_void,
    push_rect: unsafe extern "C" fn(*mut c_void, FfiCssPixelRect),
) {
    let (mut main_thread, element) = element.enter();
    for rect in client_rects_of(&mut main_thread, element) {
        // SAFETY: Guaranteed by the caller.
        unsafe { push_rect(context, rect.into()) };
    }
}

/// Has `range`, a live range, select the contents of `node`.
/// https://dom.spec.whatwg.org/#dom-range-selectnodecontents
///
/// # Safety
///
/// The range and the node must be live, and the call must be made on the main thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_page_select_node_contents(range: &RangeCell, node: &NodeCell) -> bool {
    // SAFETY: Guaranteed by the caller.
    let exception = unsafe {
        range_set_boundary_points(
            OnMainThreadByContract::new(),
            range,
            node,
            SetBoundaryPoints::SelectNodeContents,
        )
    };
    exception == RangeException::None
}

/// Hands the labels of `element` to `push`, in tree order.
/// https://html.spec.whatwg.org/multipage/forms.html#dom-lfe-labels
///
/// # Safety
///
/// The callback must be sound to call with `context`, and must neither run script nor change the DOM.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_page_labels(element: EntryNode<'_>, context: *mut c_void, push: PushNode) {
    let (mut main_thread, element) = element.enter();
    if !is_labelable(element) {
        return;
    }
    for_each_label(&mut main_thread, element, |label| {
        // SAFETY: Guaranteed by the caller.
        unsafe { push(context, NonNull::from(label.cell())) };
    });
}

/// Hands the elements in `root` that `selectors`, whose raw reference passes in, matches to `push`, in tree order.
/// Answers false where it is no valid selector.
/// https://dom.spec.whatwg.org/#dom-parentnode-queryselectorall
///
/// # Safety
///
/// `selectors` must be a raw reference to a string. The callback must be sound to call with `context`, and must neither
/// run script nor change the DOM.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_page_query_selector_all(
    root: EntryNode<'_>,
    selectors: usize,
    context: *mut c_void,
    push: PushNode,
) -> bool {
    let (mut main_thread, root) = root.enter();
    // SAFETY: The caller passes one reference to the string.
    let selectors = unsafe { ak::Utf16String::from_raw_owned(selectors) };
    with_query_selector_all(&mut main_thread, root, &selectors, |elements| {
        for element in elements.as_slice() {
            // SAFETY: Guaranteed by the caller.
            unsafe { push(context, NonNull::from(element.cell())) };
        }
    })
    .is_ok()
}

/// Brings the nodes that are assigned to `slot` up to date.
#[unsafe(no_mangle)]
pub extern "C" fn rust_page_assign_slottables(slot: EntryNode<'_>) {
    let (mut main_thread, slot) = slot.enter();
    assign_slottables_of_slot_if_needed(&mut main_thread, slot);
}
