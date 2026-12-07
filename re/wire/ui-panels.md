# UI element trees, meters and text labels

How the 2015 client turns a layout descriptor into a drawn window: resolving inherited
descriptors, placing elements, choosing state media, the draw order, meter fills and
single-line text labels. Record formats are in [ui-layout-dat.md](ui-layout-dat.md) and
the pixel rules (blits, tiling, glyphs) in [ui-art.md](ui-art.md). The core implements
this note in `AcUiPanel.h`. Boxes are inclusive `(x0, y0, x1, y1)` with `W = x1 - x0 + 1`;
`trunc` truncates toward zero (`_ftol`, VA `0x5DF4C4`); `half(n)` is C integer `n / 2`.

## Resolving a descriptor

`LayoutDesc::InqFullDesc` (VA `0x69B400`) copies a complete element (nonzero type)
unchanged. A type-zero element names a base layout and element key. The base is found in
that layout, resolved first (recursively), and the type-zero element is then incorporated
on top. A missing base, or a (layout, key) pair seen twice in one chain, fails. Each child
is resolved separately when it is created, so inheritance works at any depth.

`ElementDesc::Incorporate` (VA `0x69C430`), with the resolved base receiving the derived
descriptor:

- The embedded states merge through `StateDesc::Incorporate` (VA `0x69DB30`): the
  incorporation flags are OR-ed; bit `0x01` copies the pass-to-children byte and bits
  `0x02`, `0x04`, `0x08`, `0x10`, `0x20` copy X, Y, width, height and Z; properties replace
  same-named properties whole (arrays and structs are not merged per element) or are added;
  media entries are appended after the base's.
- The element ID, default state, four edge modes and read order come from the derived
  descriptor. The type, base references and names stay the base's, so a type-zero element
  becomes the base's widget type.
- Named states merge per state ID the same way; a state only the derived descriptor has is
  added.
- Children merge by key, recursively. A child only the derived descriptor has is added with
  its read order increased by the number of base-only children.
- When the merged width or height differs from the base's, every base-only child is
  re-anchored to the new size with the rules below (VA `0x69B6A0`), recursively.

Every property merges the same way: `StateDesc::Incorporate` hands the derived state's
properties to `PropertyCollection::UpdateCollection` (VA `0x6817E0`) with its replace flag
set, which sets each one whatever the property master says. The master's per-property
inheritance byte (read by `BasePropertyDesc::Serialize`, VA `0x42A600`) is not consulted by
the merge or the lookup, so a template's base-state property reaches every element derived
from it.

An element reads a property through `UIElement::InqProperty` (VA `0x463A00`): first the
element's own attribute table (what `SetAttribute_*` wrote, `UIElement::SetProperty`, VA
`0x464C90`), then its current state's descriptor, then the merged base state. What a
template's property means can still change on creation: `UIElement::Initialize` (VA
`0x462D70`) sets the default state through the virtual `SetState`, and for buttons that
writes attribute `0x0D` (see [Buttons](#buttons)).

## Placing elements

`UIElement::UpdateForParentSizeChange` (VA `0x462720`) runs when an element is attached and
whenever its parent's size changes, always starting from the element's original box `O`
(its resolved descriptor placement). For a child, `P` is the parent's original box and `Q`
its current box. For a root element, `P` is the layout's reference display and `Q` the
screen. With `dW = W(Q) - W(P)`, `dH = H(Q) - H(P)`, `sx = W(Q) / W(P)` rounded to float32
and `sy = H(Q) / H(P)` (each 0 when the divisor is 0), the edge modes (left, top, right,
bottom) give:

| Mode | x0 | x1 | y0 | y1 |
|---:|---|---|---|---|
| 1 | `O.x0` | `O.x1 + dW` | `O.y0` | `O.y1 + dH` |
| 2 | `O.x0 + dW` | `O.x1` | `O.y0 + dH` | `O.y1` |
| 3 | `half(W(Q)) - half(W(O))` | `half(W(Q)) + half(W(O)) - 1` | `half(H(Q)) - half(H(O))` | `half(H(O)) + half(H(Q)) - 1` |
| 4 | `trunc(O.x0 * sx)` | `trunc(O.x1 * sx)` | `trunc(O.y0 * sy)` | `trunc(O.y1 * sy)` |
| 0 | current edge | current edge | current edge | current edge |
| other | `O` edge | `O` edge | `O` edge | `O` edge |

The resulting size is then clamped by the element's maximum and minimum width
(properties `0x3D`, `0x3F`) and height (`0x3C`, `0x3E`). Positions are parent-local; mode
3 centres within the parent without adding the parent's origin. Retail places its game
windows (Vitals, Inventory) by its own saved positions, so a window drawn alone is built
with the screen equal to the layout's reference size.

## Draw order

`UIRegion::AddChild` (VA `0x6A1580`) keeps a parent's children ordered by Z level
descending and, at equal Z, read order ascending (`UIElement::CompareZLevel`, VA
`0x45FD40`). `UIRegion::DrawChildren` (VA `0x6A0B20`) draws that list from the front, so the
lowest Z, and within it the highest read order, ends up on top. An element draws its own
image (tiled, ui-art.md) and, for a text element, its text, then its children, each
clipped to the intersection of its own box and its ancestors' clips. An element with
property `0x53` set (`UICore_Element_DrawAfterChildren`, the region flag
`m_bDrawAfterChildren`) draws its children first and its own image and text over them
(`UIRegion::DrawHere`, VA `0x6A08B0`): a dialog button's label over the pieces of its frame. An element without an
image draws nothing of its own; its children still draw. The image tiles from the box's
corner shifted by the element's `ImageTileOffset_X` and `_Y` (properties `0x54` and `0x55`,
signed): the texel at a box column `x` is `x + offset_x`, wrapped. The main chat's input
strip has `0x54 = -46`, so its image starts under the entry it frames (live-verified against
the 2015 client's window).

## States and media

`UIElement::Initialize` (VA `0x462D70`) runs after the element's children are created and
initialized: it plays the embedded state's media, then sets the default state.
`UIElement::SetState` (VA `0x464FA0`):

1. An unknown state ID becomes 0, the embedded state. Setting the current state does
   nothing.
2. When the new state (or, for 0, the embedded state) has the pass-to-children flag, every
   child gets the same state first.
3. Properties are the embedded state's, overlaid by the named state's.
4. Media restarts only when the chosen state has media entries. A named state without
   media keeps the previous image; an image entry with file 0 clears it. Entries play in
   order, so after incorporation the derived image is the one that shows.

A named state's own placement is not used. Of the properties, the base element's attribute handler
(VA `0x462E60`) acts on `0x3B`, hidden: the element hides while it is true and shows when it is
false, both when it is created and on each state change that carries it. `SetState` compares the old state's
properties (the embedded state's overlaid by the old named state's) with the new state's the same way and runs the
handler only for a property whose value differs; one the two share is not applied again. So an element its embedded
state hides and code shows (`SetVisible`) stays shown through state changes that leave `0x3B` alone, as the map's house
marker does while hovered ([ui-map.md](ui-map.md)). The core applies the hidden property this way; it leaves the
element as it is when the new state lacks the property the old one had.

Step 2 passes the resolved id: a state the element lacks becomes 0 for its children as well. A child that lacks the
passed state falls to its own embedded state the same way and plays its embedded media.

**The media machine** (`MediaMachine`, reset by `SetState` at VA `0x4652DE`) plays a state's media entries in order:
an image shows (file 0 clears it), a pause waits between its minimum and maximum seconds (the DATs set them equal), and
a state entry changes the element's own state through `SetState` when a roll in [0, 1) falls below its probability
(`MediaMachine::Update_State`, VA `0x465790`). Entries of other kinds (movie, alpha, animation, cursor, jump, message,
sound, fade) are not played by the core. A state change that restarts the machine (its new state has media) ends the
old sequence; one that does not leaves the old sequence running, and retail then calls `SetState` again each frame
with no effect. The core runs the machine on a clock the caller advances (`FUiPanel::AdvanceMedia`), takes a state
entry when its probability is 1 or more, and stops at the end of the sequence.

The toolbar's selection field shows the machine at work (live-verified against the 2015 client with a hook on
`SetState`): its state `0x1000000B` holds a 0.25-second pause and then asks for state 1, which it lacks, so the field
and its children return to the embedded state 250 ms after a selection and the selection overlay is a flash; its state
`0x1000000C` pauses 0.25 seconds and then goes to `0x1000000D`, which the overlay lacks, so the stack overlay clears
too while the name keeps its left alignment.

## Meters

A meter (type 7, `UIElement_Meter`) whose frame-meter property (`0x67`) is off clips its fill
child, the descendant with element ID 2, when it draws it (`UIElement_Meter::DrawChildren`,
VA `0x46FF90`). With `B` the fill child's full box, `v` the value (property `0x69`, a float32,
never clamped) and the direction from property `0x6F` (default 1):

| Direction | Shown part of `B` |
|---:|---|
| 1 | `x1 = B.x0 + trunc(W * v) - 1` |
| 2 | `y1 = B.y0 + trunc(H * v) - 1` |
| 3 | `x0 = B.x0 + trunc(W * (1 - v))`, `x1 = x0 + trunc(W * v) - 1` |
| 4 | the same as 3 vertically |
| other | all of `B` |

The image is cropped, not scaled, and stays anchored at `B`. A value at or below 0, or below
`1 / W`, shows nothing; one at or above 1 shows everything. In directions 3 and 4 the two
truncations can leave the far pixel unfilled. Frame meters (`0x67`) and slide meters
(`0x68`) are not covered here. The Vitals window (`gmVitalsUI::Update`, VA `0x4C0AB0`) sets each
meter to `current / maximum` in float32.

## Text labels

`UIElement_Text` (type 12) reads these properties (`OnSetAttribute`, VA `0x46A8D0`); absent
ones keep the constructor's defaults:

| ID | Meaning | Default |
|---:|---|---|
| `0x14`, `0x15` | horizontal, vertical justification: 1 centre, 2 left, 3 right, 4 top, 5 bottom | 2, 4 |
| `0x1A` | fonts, an array whose first element is the font | `0x40000002` |
| `0x1B` | colours, an array whose first element is the text colour | `0xFFFFFFFF` |
| `0x21` | outline | off |
| `0x22` | outline colour | `0xFF000000` |
| `0x23` to `0x26` | left, right, top, bottom margins | 0 |

Margins are clamped: top to the height, bottom to the height less the top margin, and the
same horizontally. A label that fits its width lays out as one line. The line's width is
the sum of each glyph's layout width, which `Font::GetCharWidth` (VA `0x443550`) forms as
leading bearing + trailing bearing + width added as unsigned bytes and kept to 8 bits. The
line's height is the font's maximum character height. A unit the font does not cover
(`Font::ContainsChar`) lays out and draws as nothing; retail then tries its Korean and
Japanese fonts, which the core does not.

`UIElement_Text::CalcJustification` (VA `0x4674F0`) gives the pen offset from the element's
near edge. The extent is the larger of the element's size and the text's size including
margins, less both margins, as an unsigned 32-bit value. Centre gives
`(extent >> 1) - (content >> 1)`, right and bottom give `extent - content`, and anything else
gives 0. The near margin is added. The pen starts at `x0 = E.x0 + offset(line width)` and
`y0 = E.y0 + offset(max(font height, text height + vertical margins))`
(`UIElement_Text::DrawSelf`, VA `0x467D30`), and the glyphs are drawn as ui-art.md describes,
with flag `0x1000`.

A newline in the text starts the next line a font height below. The core lays the lines out
together: the text height is the line count times the tallest glyph font, and each line is
justified across the element on its own. An edit field (with a caret) stays one line. The map's
`"Date: ...\nTime: ..."` label (ui-map.md) is the case that needs it. Retail's own line breaking
in `DrawSelf` was not read line by line, so the per-line horizontal placement is checked only
against that label live.

The Vitals labels are a string-table template (`ID_Vitals_VitalBarLabel` in table
`0x23000001`) with the pieces `""`, `"/"` and `""` around the variables CUR and MAX, so
current 120 and maximum 150 read `120/150`.

## Buttons

`UIElement_Button` (type 1) derives from the text element and keeps its drawing: the
button's own image, then any text laid out as a text label, then its children. Its state
follows `UpdateState` (VA `0x4720B0`): 0x0D when ghosted (property `0x0D`); otherwise a base of
6 when highlighted (`0x0E`, a toggled-on button) or 1, plus 2 while pressed with the mouse over
it, or plus 1 while pressed with the mouse off it or hovered when it rolls over (`0x13`). The
state is applied only when the descriptor has it. `PostInit` (VA `0x4722F0`) runs it on
creation, so a button rests in state 1 (or 6) whatever its default state, unless it is ghosted.

Whether it is ghosted at rest follows its default state, not an inherited `0x0D`.
`UIElement::Initialize` (VA `0x462D70`) calls the virtual `SetState` with the default state,
and `Button::SetState` (VA `0x472160`; the scrollbar, option checkbox and effects indicator
share it) compares "the state is `0x0D`" with the `0x0D` it reads. When they differ it writes
that value as the element's own attribute and returns; otherwise it sets the state. So a
button whose template carries `0x0D` = 1 but whose default state is 1 rests unghosted (the
Quest Journal's green buttons, template `0x1000057E` of layout `0x21000066`, inherit it
from `0x1000047F` of `0x21000040`'s three-state templates), and a button with default state
`0x0D` rests ghosted with no property at all (the social pages' Swear, Break, Kick, Add,
Remove and Tell, the Raise buttons, the squelch buttons). Before the ghost check, a toggle
(`0x0B` present) asked for state 6 while off, or 1 while on, flips `0x0E` and returns
without touching `0x0D`; the core does not model that case. A later `SetState` with `0x0D` or any other state ghosts or unghosts the same way.

In visible stock, an Inventory toolbar press emits sound type 114 (`0x0A0003B3`) on
mouse-down. Holding the button for 822 ms keeps Inventory closed until mouse-up.
The same cue occurs on mouse-down on the Yes and No buttons in the `/die` question.

## Scrollbars

A scrollbar (type 0xB) is a button whose image is its track. The list it serves sets it
(`UIElement_Scrollable::UpdateScrollbarSize`, VA `0x474560`): with content extent `E` and view
`V`, `E <= V` disables the bar and resets the position, and the thumb fraction is
`min(V / E, 1)` (1 when `E` is 0). `UIElement_Scrollbar::UpdateLayout` (VA `0x471490`) then:

1. Moves the increment button (the child whose element id is property `0x77`) to the top
   left corner and the decrement button (`0x78`) to the bottom right corner, overriding their
   placement. The track runs between them.
2. When proportional (`0x82`), sizes the thumb (child id 1) to
   `max(trunc(L * fraction + 0.5), minimum)`, where `L` is the track length and the minimum is
   property `0x89`; resizing re-anchors the thumb's children (its caps and tiled middle).
3. Places the thumb at `track start + trunc((L - length) * position)`.
4. Lays out the fill parts around the thumb's centre `c = thumb's near edge + half(thumb length)`, each only when the
   bar has it, shown while the bar is enabled: child 4 at the bar's corner, `c` wide and the bar's height; child 6 from
   `c` to the far side; children 5 and 7 the same down the bar (VA `0x47163B` on). The toolbar's stack slider (track
   child 4, 90 x 14) reads as filled up to its thumb this way; the 2015 client leaves the columns past the thumb's
   centre undrawn (live-verified).
5. Shows the bar, or hides it when it is disabled and hides when disabled (`0x79`). This sets
   the visibility outright (VA `0x4717B1`), so it replaces whatever the hidden property (`0x3B`)
   last set.

## Menus

`UIElement_Menu` (type 6, VA `0x46CD70`) is a button that opens a pop-up list and shows the chosen entry. Its
properties:

| Property | Meaning |
|---|---|
| `0x01` | the entry selected at set-up (when non-zero) |
| `0x02` `UICore_Menu_listbox` | the list box (type 5) inside the pop-up |
| `0x03` | centre the pop-up across the menu |
| `0x05` | open the pop-up upward |
| `0x06` `UICore_Menu_popup` | the pop-up element in the pop-up layout |
| `0x07` `UICore_Menu_popup_layout` | the pop-up layout (else the menu's own) |
| `0x08` `UICore_Menu_selection_display` | the text child (type `0xC`) that shows the chosen entry |
| `0x09`, `0x0A` | each entry's element and layout (`UICore_Menu_text_item`, `_layout`) |
| `0x13` | rollover (as a button: state 2 or 7 while hovered) |

The vendor's type menu (`Menu_Vendor`, `0x1000034B`, layout `0x21000043`) has 2 = `0x10000350`,
6 = `0x1000034F`, 7 and 0x0A = `0x21000043`, 8 = `0x1000034D`, 9 = `0x10000352` (`Menu_Vendor_PopupItem`,
100 x 18).

**Set-up** (`MakePopup` `0x46D6F0`, `Initialize` `0x46D820`):
- The pop-up is built as a root of its own from properties 7 and 6, and hidden.
- It activates when it shows (properties `0x33`, `0x34`), and the menu listens to its messages.
- The menu keeps the pop-up's border: its width less the list's (120 - 100 = 20 for the vendor's) and the same for
  heights.

**Entries:**
- An entry is a text element from properties `0x0A`/`0x09` with the entry's string, made mouse-visible and inserted into
  the list (`InsertTextItem` `0x46D2F0`; `AddTextItem` `0x46D800` appends; `Flush` `0x46CE20` empties).
- Callers keep their own data on the entry: the vendor stores the item-type mask in `0x10000039`.
- Code reads `GetSelectedIndex` (`0x46CFD0`, -1 for none) and sets the selection with `SetSelectedItem` (`0x46D4B0`).

**Closed:** the selection display (`0x1000034D`, image `0x060012B3`) shows the chosen entry's text
(`NewSelection` `0x46D140`), in its own text properties. The arrow child `0x1000034E` shows `0x060012B1` in states 1
and 2 and `0x060012B2` in states 6 and 7.

**Opening and closing:** a click on the menu toggles it (`Open` `0x46D010`, `Close` `0x46D100`).
- **Open** does nothing with no entries. Otherwise it places the pop-up:
  - its left edge at the menu's left (centred across it with property 3);
  - its top on the menu's last row, overlapping it by a pixel (above the menu with property 5).

  It then shows the pop-up, sets the menu's highlighted property `0x0E` (states 6 to 8) and raises message 8.
- **Close** hides the pop-up, clears `0x0E` and raises message 9.
- **Closing elsewhere:** the menu also closes when the pop-up deactivates (message `0x2A`, a click elsewhere) unless
  the pointer is over the menu, and when the menu hides or deactivates. No Escape, key or wheel handling was found.

**The pop-up's size** (`RecalculatePopupSize` `0x46CED0`, on the list's extent change, message `0x32`): the list's
scrollable width plus the border across, when the list's left and right edges are mode 1, and the same down;
presumably capped by the pop-up's maximum height (126 for the vendor's).

**Entries' look:** the list sets an entry's state from its properties `0x5D` (normal, 1) and `0x5E` (selected, 6). The
menu sets hover (message `0x1B` from an entry): 1 becomes 2 and 6 becomes 7, and back. The vendor's entry has only
states 1 and 6, so a hovered entry falls back to its embedded state (untraced live).

**Choosing:** the list selects on the press (`ListBox` `MouseDown` `0x46E760`, click-select) and raises message 4 for a
new entry (`0x43` for the one already chosen). The menu then:
- on message 4, shows the entry in its display, raises message 7 (its entry and the entry's element) and closes;
- on `0x43`, only closes.

## Tab panels

`UIElement_Panel` (type 8) shows one page for one of its tab buttons.
- **Set-up:** its property `0x2E` is an array of `0x2F` records: tab (`0x30`), page (`0x31`) and initial (`0x32`).
  Setting it maps each tab to its page and back, makes the tabs mouse-visible, and opens the initial pair (the last one
  marked).
- **`OpenTab`** (`0x46C110`) opens a tab whose page maps back to it. Opening (`Update`, `0x46BFF0`; nothing when that
  page or tab is already open):
  - shows the page and sets the tab to state `0x0C`;
  - hides every other page and sets its tab to state `0x0B` (tabs never hide);
  - raises message `0x2C`.
- **A click** (message `0x19`) or an activation (`0x29`) on a tab opens it.
- **A page shown by code** opens its tab.
- **The panel's own visibility** shows only the open page, or hides every page.

A tab can be a text element. Even then it takes the left press and opens its page after release
over the same tab. A release elsewhere leaves the previously open page selected. The held-click
stock controls for Options, Social, Spellbook and Quests all waited for release, and moving off
Config before release left Gameplay open. Native registers each hosted page's text tabs with the
normal pointer capture and release path. Menus, sliders, item slots and vendor drag-over retain
their own activation rules.

## The panels window

The gameplay window `0x100005FF` (`PANS`, layout `0x2100006E`, root `0x100005FE`, `gmPanelUI`) holds the pages the
toolbar's buttons open, each 300 x 362 in the page container `0x10000180`, each naming its panel id in `0x10000029`:

| Panel id | Page |
|---|---|
| 1, 2 | abuse report, book |
| 3 | character information |
| 4, 5 | [positive and negative effects](ui-effects.md) |
| 7 | inventory |
| 8, 9 | link status, mini-game |
| 10, 11, 12, 13 | options, skills, social, spells (the spellbook) |
| 14, 15, 16 | urgent assistance, vitae, world |
| 25 | quests |

**One page at a time** (`RecvNotice_SetPanelVisibility`, `0x4BD380`):
- **Shown, the page showing:** it shows again, with the window.
- **Shown, another page:** the page showing hides (its own notice says so), the new page shows, and the window shows.
  A new page that has the bool `0x10000049` remembers the page it replaced, unless that page has it too.
- **Hidden, the page showing:** it hides. A remembered page shows again, and is forgotten; with none, the window hides.
- **Hidden, another page:** only that page hides.

Original View's host (`UAcRetailUiDomain::HostPanelPage`) closes a previous page when a new one takes the window.
[Character Information](ui-character-pages.md) has `0x10000049`, so closing it asks the covered page's owner to
reopen it. Switching directly to an ordinary page drops that reference. Leaving the host or losing the session
clears it as well.

Retail replaces the page in one frame. The hosted handoff lays out the shell and resizes its incoming page
before presenting the page's populated art in the same call. A newly constructed page draws at the shell's
container size on its first visible frame. The shell's brush keeps its size in DPI-adjusted layout units when it
moves between pages, so rebuilding its Slate image does not shrink the background for the first frame.

## First visible frame of a hosted surface

The same publication rule applies to a nested menu, a tooltip, a modal dialog, an
inline quantity editor, and the changed part of an already open panel. Use the
available row data, final bounds, selection state and clipping for the first
paint of the new content. A later server update is a new presentation. Do not
delay a complete current view for data that has not arrived.

The vendor category menu, book page menu and Options choice menus use a hosted
window inside their parent's canvas. Display the child at its final pixel size
converted to viewport layout units. Its brush, position and interactive bounds
must describe the same menu on its first paint. When a closed menu reopens or
its rows change, the visible child must use the new size and selection together.

For the vendor comparison, open the category menu with the pointer stationary
after the click. Compare the first visible menu crop to its settled crop in
each client, including its rows and highlight. For the other hosted surfaces,
compare the first paint after each open or content change to a settled paint
with the same input and game state. The retail control-tree recorder gives
positions and state. A composited frame capture can also detect a missing or
stale brush when the tree already describes the final layout.

## Verification

On the installed DATs the core draws the Inventory window (`0x21000023`) with retail's title,
labels, burden value and scroll ranges, and outside its paper doll, slots, pack rail and item
grid all 31,282 opaque pixels match retail's backbuffer. Retail's repeat captures are
identical there. [ui-items.md](ui-items.md) covers the slots, rail and grid.

On the installed DATs the core draws the floating Vitals window (`0x2100006C`) with full and
partial meters exactly as retail's backbuffer shows it at 1024 x 768: every one of the
window's 8,836 opaque pixels matches, for three sets of values. Retail's own repeat captures
of the window are identical. The remaining 444 pixels are translucent, so retail's capture
shows the scene through them and they are not compared. The detail toggle (state
`0x10000007`) was not observed in retail.
