# Classic Decal views

This note describes stock Decal 2.9.8.3 behavior and the native sidecar boundary for
classic plugin views. The ABI reference is the public Decal `Inject` and `Controls`
type libraries and their primary interop assemblies, as used by the
[Decal SDK plugin templates](https://www.decaldev.com/templates/). The
[SkunkWorks examples](https://skunkworks.sourceforge.net/Skapi.html)
show classic view registration and fixed-layout XML. The live reference
is the stock client with Decal, using Alinco 2.0.5.6 and Decal Hotkey System (DHS)
on the same generated character used for the native comparison on htpc. Captures
are kept with the issue evidence outside the repository.

## Launcher and active window

- Stock draws a compact classic plugin bar at the top left, separate from the
  Virindi View Service (VVS) strip. The book opens DHS and the adjacent icon
  opens Alinco. The entries remain while both windows are closed. Their presence
  follows the views the loaded plugins register.
- In the observed one-window configuration, selecting a closed entry opens its
  window and hides the previous classic window. Selecting the open entry again
  or pressing the window's title-bar close control hides it. Closing a window
  leaves its launcher entry and the instance's controls available for reopening.
- The window has a title strip and a client rectangle. A press and drag on the
  DHS title moved the frame and its controls by the pointer delta. Dragging back
  restored the original position. Closing and reopening from the launcher kept
  the moved position. Dragging beyond the bottom-right fit stopped the whole
  window at the viewport edge. Shrinking the viewport clipped the same window
  at its saved origin. Restoring the viewport revealed the full window without
  moving it. The DHS list scrolled independently inside the frame. In Alinco,
  selecting Inventory replaced the visible notebook page with its character
  selector, search controls and list.

The public site interface creates an `IView` with `LoadView(BSTR, IView**)`.
The sidecar accepts the plugin's XML or its extracted file path, resolves names
on `get_Control` and exposes the same typed COM objects through `get_ControlEx`.
`IViewDisp` exposes title, icon, position and activation methods. `IView` also
exposes the activation flag, alpha and transparency. A transition to or from
the active state fires `IViewEvents.OnActivate` (DISPID 8) or `OnDeactivate`
(9). Opening a window from the launcher uses that same activation path. Control
state, overlay placement and launcher registration are separate concerns. The
view and its launcher entry are local to the plugin site that loaded it. Normal
site shutdown retires both, including on character switch.

Native title dragging holds the selected view and the initial grab point. Moving
the pointer updates that view's `IView::Position`, including an explicit zero
origin. Title movement clamps against the viewport using the full window size.
Viewport resize preserves the stored position and layout and clips coverage and
hit testing at the viewport edge. The launcher remains in front where they overlap.

## Input and controls

- An interaction targets the visible control at the pointer in client pixels.
  The selected notebook page supplies the controls. The inactive pages keep
  their state. Moving the window applies the same translation to its controls.
- Stock DHS enters add/edit mode when the user clicks a binding cell. Its list
  text changes immediately. Cancel restores the binding display and leaves the
  binding unchanged. List scrolling changes which rows are shown without
  changing the assigned keys.
- Alinco's Inventory search draws typed text while focused. Clicking the world
  ends the edit and the next `I` key leaves the search text as it was. The
  Clear button resets the search field on native.
- The SDK control connection points carry the control ID. `INotebookEvents.Change`
  (DISPID 6) adds the new page index. `IListEvents.Change` (6) adds the cell's
  column and row indices. Buttons raise `ICommandEvents.Accepted` (4).
  `IEditEvents.Begin` (10), `Change` (6) and `End` (11)
  carry the control ID, plus text on Change and success on End. Checkbox and
  choice Change (6) add the checked Boolean and selected index respectively.
  A choice also raises `DropDown` (12) when it opens.
  COM dispatch arguments go in reverse declaration order. Activation, control
  updates and the event sink all use the same live COM view and control state.
- A control's XML `ID` or `id` sets the number read by `IControl::get_ID` and
  sent to event sinks. `ID` takes precedence when both spellings are present.
  IDs assigned to other controls avoid the authored numbers. The native loader
  rejects duplicate authored IDs within one child collection to keep ID-based
  lookup unambiguous. DHS uses the authored Cancel ID to identify the button in
  its `Accepted` handler.
  See the [public Decal framework archive](https://sourceforge.net/p/decaldev/code/)
  for the SDK's XML ID convention.

Native input reaches the sidecar's existing hidden overlay window. Move and
button messages carry viewport coordinates. Wheel messages carry screen
coordinates, which the classic presenter converts for hit testing. Other sinks
receive the original message. The classic presenter handles input for the
launcher or the frontmost active classic surface it drew. An ongoing drag or
focused edit keeps the interaction until release, cancellation or dismissal. The
existing service and legacy sink chain handles input the classic view leaves
unconsumed. The existing keyboard verdict path returns uneaten gameplay keys
to UE. A classic control that consumes a press retains its paired release even
after Return or Escape ends editing. The shared keyboard normalization keeps
left and right modifiers and keypad Enter distinct. With a pending press
verdict, UE holds the release for replay. Keys held before overlay capture still
release in gameplay.
When native UE releases the Decal keyboard, it posts `WM_KILLFOCUS` to
the hidden host window so editing ends before mirrored gameplay keys resume.
An overlay press must not also select the world behind it. The title owns a
left-button drag through release, even off the panel. A native viewport capture
interruption posts `WM_CANCELMODE` before any synthetic button release. That
stops movement at the last applied position and abandons the original click.
The same cancellation continues through the service and legacy sink chain so
other plugins can release their pointer ownership.
Closing a view, losing its site or leaving the session clears that view's input
ownership.

## Drawing the native overlay

Stock shows the bar and classic views directly in the game image. The tested
VVS toolbar and HUDs still draw while a classic window is open. Native gives
classic views their own sidecar-owned presentation from the plugin-supplied
layout and runtime control state. That presentation uses Mattekar-drawn chrome.
The window, list and edit backgrounds tile their portal surfaces at the DAT's
original pixel size. Classic XML uses short decimal image numbers, which the
host resolves in the 0x06 RenderSurface namespace through the Decal Dat service.
The stock window tiles 0x0600126F. Checkboxes draw the stock checked and
unchecked surfaces (0x0600191A and 0x0600191F) with linear sampling in a 13-by-13
slot. Push buttons can name a portal image with `imageportalsrc`. The progress
control paints its COLORREF face, fill and border using its current value and
maximum, and draws its optional value label from the live COM state.
The launcher and open classic window compose into the existing Decal overlay
after the service and HUD passes, with matching hit-test order for overlap.
The existing overlay publisher produces premultiplied color and transparent
pixels around the surfaces. There is no change to the overlay mapping or to the
native action protocol. Device reset recreates drawing resources, while site
shutdown removes the view's coverage on the next frame. See the
[native Decal message and action contract](native-decal-actions.md) for the
sidecar session lifecycle.

## Acceptance controls

With load Decal enabled, use the classic launcher to open DHS and Alinco. Close
and reopen from the launcher, close from the title control and switch between
the two. DHS shows plugin-provided rows and scrolls. Alinco switches to its
Inventory page with the corresponding controls. Title drag moves the window and
contained hit targets together. A click consumed by either view leaves the world
selection alone. A character transition withdraws the previous site's views and
creates fresh entries with the new sites.
