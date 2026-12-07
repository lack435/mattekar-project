# UI pointer input: hover, press, scrollbars and drag marks

How the 2015 client's UI answers the pointer inside a window: which element the pointer is over, how
buttons show hover and press, how scrollbar arrows, tracks, thumbs and the wheel scroll an item list,
and the marks item slots show during a drag. Element trees and states are in
[ui-panels.md](ui-panels.md), item lists and slots in [ui-items.md](ui-items.md). The core implements
this note in `FUiPanel`'s pointer functions (`AcUiPanel.h`).

## The entered element

The hit test (`MouseHitTester::MouseOverCriteria_Recurse`, VA `0x459490`) walks the window topmost
first and finds one element: the deepest one under the pointer that takes the pointer. Every button
takes it (its mouse-visible test is a constant true), as does anything with a tooltip, such as an item
slot; plain images and labels do not, so the pointer over a thumb's caps is over the thumb.

The walk starts at the UI root and tries its children from the last (the topmost window) back, so the
windows are tried top first. An element is tried only when the point is inside its region, and it
answers only when it or a descendant takes the pointer. When no element of a window takes the point,
that window answers nothing, and the walk goes on to the window beneath it. So a press over the
empty parts of a window (its frame art, its page background, labels) reaches whatever window lies under
it there. An element takes the pointer when its mouse-visible flag is set: code set it
(`UIElement::SetMouseVisible`, VA `0x461F10`), or its class says so (`GetShouldBeMouseVisible`, vtable
slot `+0x124`). The base class says so for an element with a context menu (flag bit 7) or with tooltip
text (`UIElement::GetShouldBeMouseVisible`, VA `0x460290`). A text element also takes it when it
edits or selects text (`UIElement_Text::GetShouldBeMouseVisible`, VA `0x4676F0`: text bits 0 and 2).
Setting a tooltip recomputes the flag (`UIElement::SetTooltip`, VA `0x4618A0`).

Observed on stock at 1024x768, with the panels window over the toolbar: with Social, Spellbook or Quests
open, a press on the toolbar's Social button under the window reaches the button. With Skills, World,
Options or Inventory open, the page's content takes the point. With the Ust Salvage window over
Inventory, a press through its passive header can drag the underlying backpack item into a salvage slot.

Native hosts each retail window as its own surface (`UAcRetailUiHostWidget`). Native counts buttons,
registered text tabs, item slots and elements with tooltip text as taking the pointer
(`FUiPanel::TakesPointerAt`). A press passes to the surface beneath when neither the panel nor its
owner finds an input target. Every mouse button follows this hit test.
Owners whose stock page keeps the press (Options, World, a book, the vendor and housing pages) keep it.
A passed press can capture the pointer or start a drag on the surface that takes it. A forwarded drag
uses the source widget's Slate path so the usual movement threshold still applies.
Where nothing beneath takes it either, the window still keeps the press from the world.

`UIElementManager::SwitchMouseOver` (VA `0x45B640`) makes that element the entered one. While a press
holds the capture, only the captured element can be entered, and only while it is the hit; otherwise
nothing is. Exactly one element is "over" at a time (`MouseOverTop`, VA `0x4616B0`), so a button and
its parent are never both over.

## Buttons

A button's state follows `Button::UpdateState` (ui-panels.md, Buttons) from three inputs: over (it is
the entered element), pressed, and on (property `0x0E`, flipped by a click on a toggle, `0x0B`). It
runs whenever one of them changes.

- A left press (`MouseDownEvent`, VA `0x45DC40`) gives the entered element the capture, and a button
  becomes pressed (`Button::MouseDown`, VA `0x4723B0`): state 3 (8 when on) while the pointer stays on
  it, 2 (7) when it moves off, if the descriptor has that state.
- The release goes to the captured element (`MouseUpEvent`, VA `0x45DE30`). It clicks only when the
  pointer is over the button and it is not ghosted (`Button::MouseUp`, VA `0x4724A0`); a toggle then
  flips its on state. Pressed clears either way.
- Ghosted (`0x0D`) shows state `0x0D` and never clicks, but the button still takes hover and capture.
  A button is ghosted at rest when its default state is `0x0D`, whatever `0x0D` its template carries
  ([ui-panels.md](ui-panels.md#buttons)). Nothing in the Inventory window ghosts.
- A hot button (`0x0F`) clicks on the press, then again after `0x10` seconds and every `0x11`
  seconds while held over it (`Button::ListenToGlobalMessage`, VA `0x472020`). Off the button the
  schedule waits, and it resumes at once on return; each repeat advances the deadline from the last.

An ordinary retail button accepts another left press and release at the same point. A new press
hit-tests the current pointer position even when the preceding release cleared the entered
element and the pointer has stayed still. The surface takes the ordinary press path when Slate
delivers the second press of a fast pair as a double-click event. A control with its own
double-click action, such as a loot slot, handles that event before the ordinary press path.

Observed on the retail Inventory, not traced to an instruction: a scrollbar thumb shows its hover
state, never its pressed one, while it is held and dragged. A release clears the entered element,
so a thumb released under the stationary pointer shows at rest until the next press or move.

## Scrollbars

`Scrollbar::ListenToElementMessage` (VA `0x471C30`) handles its parts. The list it serves moves by
its line or page step (`ListBox`, VA `0x46DFD0`): a line is the content height over its rows, at most
the view (one 32 px row on the Inventory grid), and a page is the view (96 px). Each step clamps the
offset to `[0, E - V]` and moves the thumb to the offset's share of that room
(`Scrollable::SetScrollableXY`, VA `0x474480`).

- **Arrows.** Both are hot (`Scrollbar::SetupDefaultHotClick`, VA `0x470510`, gives `0x10` = 0.5 s and
  `0x11` = 0.125 s where the descriptor has none; the Inventory's arrows carry 0.5 s and 0.1 s). The
  increment arrow (property `0x77`, placed at the top) steps a line toward the start, the decrement
  arrow (`0x78`, at the bottom) a line toward the end.
- **Track.** The scrollbar itself is a hot button unless it jumps to the pointer (`0x7C`). Each click
  pages toward the pointer: a page back when the pointer is above the thumb, forward when below it,
  nothing while level with it (`HandlePageClick`, VA `0x470A90`). While the thumb lies under the
  pointer the track is not entered, so the repeats pause.
- **Thumb.** A press starts a drag (`StartWidgetDrag`, VA `0x471370`) that records the pointer along
  the bar and the position `p0`. Moving sets `p = p0 + d / A`, clamped to `[0, 1]`, with `d` the pointer's
  travel along the bar and `A` the track length between the arrows less the thumb's
  (`ScrollNPixelsFromReset`, VA `0x4713E0`); the list follows at `offset = trunc((E - V) * p)` and the thumb
  at `p` itself. With the pointer more than 100 px beside the bar, both return to `p0` until it comes
  back.
- **Wheel.** Each notch over a list with a vertical scrollbar steps it a line, forward toward the start
  (`Scrollbar::HandleMouseWheel`, VA `0x471810`); over the scrollbar itself the wheel does nothing.

Arrow, page and wheel steps keep whole rows on the grid; a thumb drag can leave a row partly clipped.

## Drag marks on item slots

A drag starts once the pointer is 4 px from the press. The slot it leaves shows its ghosted part
(`0x10000349`) until the drag ends. Only the slot under the pointer is marked, on its drag-accept part
(`0x1000045A`), whose states the slot layout names `DragAccept_Normal` (`0x1000003F`, nothing shown),
`_Accept` (`0x10000040`), `_Reject` (`0x10000041`) and `_DropIn` (`0x10000046`). The mark is chosen once,
as the drag enters the slot (`ItemList_DragOver`, VA `0x4E4090`), and cleared as it leaves or drops:

| Dragged | Over | Mark |
|---|---|---|
| a pack | a pack slot | Accept |
| a pack | a grid slot | Reject |
| anything else | a grid slot | Accept |
| anything else | a pack slot holding a pack with room for an item | DropIn |
| anything else | any other pack slot | Reject |

A paper-doll slot shows Accept when the item may be worn there, else Reject
(`gmPaperDollUI::OnItemListDragOver`, VA `0x4A45E0`).

A press on a slot acts at once: an item is selected (its selection frame shows), a pack opens.

Retail draws the 32 x 32 drag picture centred on the pointer, independently
of the source slot and the destination mark. A stock Cragstone capture of a
Gem of Cleansing showed the same icon over the world, a pack, and a paper-doll
slot. Its transparent corners let the surface under it show through. Stock
also drew the same Flame Bolt I art when picked up from the Spellbook or the
combat spell strip. See [the icon composition](ui-items.md).

### Hosted drag presentation

Original View uses the installed DAT's front icon in its viewport host, with the
same screen-pixel placement for items from the ground and from retail windows.
The item builder selects this presentation from the active view for inventory
slots, the paper doll, pack slots, loot, shortcuts, and staged Salvage and housing
items. Spellbook and combat spell drags supply their composed spell art to the
same host. The payload and drop routing are independent of the picture. If the
retail picture is unavailable, the pointer and drop targets still work. Switching
views cancels the held gesture and releases its cursor lease.

The world drop target takes an inventory drag released over the scene, including
a give to an object in the scene. It supplies input only and draws no art. It
stays available during an item drag when the retail UI is hosted.

The Remastered tooltip and context menu each draw outside the HUD layer. In
Original View, the tooltip skips its hide delay and the kit menu stays closed.
Retail tooltips and menus remain with their hosted windows.

Not covered: drag scrolling at the grid's edges, keyboard input, and the 3D
figure's own drag mark. Tooltips are in [ui-tooltips.md](ui-tooltips.md).

## Verification

Fixture tests cover the button states, arrow repeats, track paging, the thumb drag and its snap-back,
the wheel and a toggle. On the installed DATs, with retail driven by the same pointer input, the core
draws the Inventory as retail does in sixteen states (at rest, the up arrow and thumb hovered, the thumb
pressed, mid-drag and released, an arrow step, the close and Slots buttons pressed, an arrow pressed
and left, and an item dragged over a grid slot, a pack and an empty pack slot, then dropped): every
opaque pixel of the chrome, grid, scrollbar and pack rail matches, the paper-doll field and retail's
drag icon aside.
