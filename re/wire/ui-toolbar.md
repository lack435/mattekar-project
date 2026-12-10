# UI toolbar

How the 2015 client draws and drives its floating toolbar (`gmFloatyToolbarUI`, element type
`0x10000051`; layout `0x21000070`, `classic_floatytoolbar`, root `0x10000602`
`RootFloatyToolbar_Field`, 310 x 100): the frame, the seven panel buttons, the combat-mode button and
its ammo count, the Use and Examine buttons, the selected-object display with its health and mana
meters and stack splitter, and the two rows of nine item shortcuts. Element trees, states, meters and
draw order are in [ui-panels.md](ui-panels.md), pointer input and drag marks in
[ui-input.md](ui-input.md), the shortcut wire messages and persistence in
[player-state-actions.md](player-state-actions.md).

`gmFloatyToolbarUI` derives from `gmToolbarUI` (type `0x10000007`), which owns everything inside the
frame. Its layout element is the whole of `classic_toolbar` (`0x21000016`, root `0x10000191`
`RootToolbar_Field`, 300 x 122): the floaty layout places that tree, unchanged, as element `0x1000001B`
at (5, 5) inside a 5-pixel frame. Boxes below are in that inner tree's coordinates (add 5 for the floaty
root). Layout values are hex, as the layout record stores them.

## Elements and properties

**Frame** (children of the root, all Z 0, read order 2..17, so drawn over the inner tree, read order 1):

| Element | What |
|---|---|
| `0x10000623` .. `0x1000062A` | the `_Locked` set: top-left, top, top-right, left, bottom-left, bottom, bottom-right and right borders (fields, type 3), images `0x060074C3`, `C4`, `BF`, `C0`, `C5`, `C1`, `C6`, `C2`; hidden in the layout |
| `0x1000062B` .. `0x10000632` | the unlocked set in the same order: drag bars (type 2) for the top, left, right and upper corners, resize bars (type 9, `0x2A` border-bottom on) for the three bottom pieces. Corners `0x06006129`, top `0x0600612A`, left `0x0600612B`, bottom `0x0600612C`, right `0x0600612D` |

The root's limits are maximum height `0x84` (132), maximum width `0x136` (310), minimum height `0x64`
(100) and minimum width `0x136`: the width is fixed and only the height can change, by dragging a bottom
resize bar. The bottom pieces move with the height and the side pieces stretch (edge modes, ui-panels.md).
The inner tree keeps its 300 x 122 box (edges `1112`) and is clipped by the root: at 100 the window shows
the panel strip, the selection row and the first shortcut row; at 132 it also shows the second row.

**Inner tree** (`gmToolbarUI`):

| Element | Box | What |
|---|---|---|
| `0x10000192` `PeaceModeButton` | (0, 0) 55 x 58 | button, state 1 `0x06004CEC`, 3 `0x06004CED` |
| `0x10000193` `MeleeModeButton` | (0, 0) 55 x 58 | button, `0x06004CEE` / `0x06004CEF`, hidden |
| `0x10000194` `MissileModeButton` | (0, 0) 55 x 58 | button, `0x06004CF0` / `0x06004CF1`, hidden; its text is the ammo count: font `0x40000001`, white, centred, bottom-justified, bottom margin 4 |
| `0x10000195` `MagicModeButton` | (0, 0) 55 x 58 | button, `0x06004CF2` / `0x06004CF3`, hidden |
| `0x10000196` | (55, 0) 7 x 27, Z 2 | separator image `0x0600112B` at the left end of the panel strip |
| panel buttons | top strip, Z 1 | see the next table |
| `0x1000019C` | (236, 0) 10 x 27, Z 2 | separator image `0x0600112C` at the right end of the strip |
| `0x1000019D` `PanelButton_UseSelectedButton` | (55, 27) 23 x 31 | button, state 1 `0x06001129`, 3 `0x0600112A`, `0x0D` ghosted `0x0600120E` |
| `0x1000019E` `SelectedObjectField` | (78, 27) 140 x 31 | field, image `0x06001126`; named states `0x1000000B`, `0x1000000C`, `0x1000000D`, each passed to the children |
| `0x100001A5` `PanelButton_ExamineSelectedButton` | (218, 27) 22 x 31 | button, state 1 `0x06001127`, 3 `0x06001128` |
| `0x100001A6`, `0x100001B0` | (0, 58), (294, 58) 6 x 32 | end caps of row 1, image `0x06004CC2` |
| `0x100006B6`, `0x100006C0` | (0, 90) 6 x 32, (294, 90) 8 x 32 | end caps of row 2, the same image |
| `0x100001A7` .. `0x100001AF` | (6 + 32 n, 58) 32 x 32 | row 1 shortcut lists (`ShortcutBar_Shortcut1Button` ..), slots 0..8 |
| `0x100006B7` .. `0x100006BF` | (6 + 32 n, 90) 32 x 32 | row 2 shortcut lists (`ShortcutBar2_Shortcut1Button` ..), slots 9..17 |

**Panel buttons.** All are toggle buttons (`0x0B` on) whose panel is property `0x10000029`
(`UICore_Element_PanelID`) and whose click action is property `0x12` (an input action id). State 1
shows the off image, state 6 the on image; state 3 (pressed) has no media, so a press keeps the image
already showing.

| Element | Box | Panel (`0x10000029`) | Action (`0x12`) | Off / on images |
|---|---|---|---|---|
| `0x10000197` `PanelButton_SocialButton` | (55, 0) 35 x 27 | `0x0C` Social | `0x1000000D` ToggleSocialPanel | `0x0600111F` / `0x06001121` |
| `0x10000198` `PanelButton_MagicButton` | (85, 0) 34 x 27 | `0x0D` SpellManagement | `0x10000010` ToggleSpellManagementPanel | `0x06001119` / `0x0600111B` |
| `0x10000199` `PanelButton_SkillManagementButton` | (115, 0) 34 x 27 | `0x0B` SkillManagement | `0x10000013` ToggleSkillManagementPanel | `0x06001122` / `0x06001124` |
| `0x1000055A` `PanelButton_QuestManagementButton` | (145, 0) 34 x 27 | `0x19` QuestManagement | `0x10000127` ToggleQuestManagementPanel | `0x060069AE` / `0x060069AF` |
| `0x1000019A` `PanelButton_WorldButton` | (175, 0) 34 x 27 | `0x10` World | `0x10000016` ToggleWorldPanel | `0x06001116` / `0x06001118` |
| `0x1000019B` `PanelButton_OptionsButton` | (204, 0) 34 x 27 | `0x0A` Options | `0x1000001A` ToggleOptionsPanel | `0x0600111C` / `0x0600111E` |
| `0x100001B1` `InventoryButton` | (238, 0) 63 x 58, Z 0 | `0x07` Inventory | `0x10000019` ToggleInventoryPanel | `0x06004CF7` / `0x06004CF8`, alpha (draw mode 3) |

The Inventory button carries `0x1000046C` (`BigBackpack_Icon_DragAccept`, 32 x 32 at (31, 0)), a drag
mark with the item-slot states `ItemSlot_DragOver_Normal` (`0x1000003F`, hidden), `_Accept`
(`0x10000040`, `0x060011F9`), `_Reject` (`0x10000041`, `0x060011F8`) and `_DropIn` (`0x10000046`,
`0x060011F7`), each alpha-blended.

**Selected-object field** `0x1000019E`:

| Element | Box | What |
|---|---|---|
| `0x1000019F` `SelectedObjectText` | (0, 0) 140 x 31, Z 0 | text: font `0x40000002`, white, centred, top-justified, wrapping. States `0x1000000C` and `0x1000000D` make it left-justified, one line (`0x20`), truncated to fit (`0xC7`) with the truncated text as tooltip (`0xD0`, tooltip `0x47` = `0x10000395`, layout `0x48` = `0x21000041`). State `0x0D` greys it (`0xFF4C4C4C`) |
| `0x100001A0` | (0, 0) 140 x 31, Z 1 | overlay: no image in the embedded state, `0x06001937` in `0x1000000B`, `0x06004CF4` in `0x1000000C` |
| `0x100001A1` `ToolbarHealthMeter` | (0, 0) 140 x 31, Z 2 | meter, image `0x0600193E`, fill (id 2) `0x0600193F` 140 x 31; direction 1, smooth movement (`0x6A`) on; hidden |
| `0x100001A2` `ToolbarManaMeter` | (0, 0) 140 x 31, Z 2 | meter, image `0x060022D5`, fill (id 2) `0x060022D6` 146 x 31; the same properties; hidden |
| `0x100001A3` `StackSizeEntryBox` | (0, 13) 50 x 14 | editable text (`0x16`), image `0x06004CF5`, font `0x40000000`, white, right-justified, centred vertically, right margin 2, input map `0x4E` = 9, selects all on focus, loses focus on accept; state `0x0D` greys it |
| `0x100001A4` `StackSizeSlider` | (50, 13) 90 x 14 | horizontal scrollbar (`0x7B`) that jumps to the pointer (`0x7C`); thumb (id 1) 16 x 14 `0x06005DC3`, track (id 4) 90 x 14 `0x06004CF6`, both alpha |

The state names are `ObjectSelected` (`0x1000000B`), `StackedItemSelected` (`0x1000000C`) and
`StackedItem` (`0x1000000D`).

The selection overlay is a flash. The field's `ObjectSelected` media pauses 0.25 s and then asks for state 1,
which the field does not name, so the embedded state returns. The overlay's embedded image is file 0, which
clears it. `StackedItemSelected` pauses 0.25 s the same way and then changes to `StackedItem`. Each new
selection flashes the green overlay for a quarter second.

**Shortcut lists** (type `0x10000031`, item lists): `IsShortcut` (`0x10000012`) on, `FixedListSize`
(`0x10000015`) and `AllowDragging` (`0x10000016`) on, one column and one row (`0x5F`, `0x60`),
container (`0x36`) on; `IsVendor`, `AtLeastOneEmptySlot`, `IsContainer`, `SingleSelection` and both drag
scrolls off. `ItemSlotID` (`0x1000000E`) names each cell's slot element: `0x1000043B` .. `0x10000443`
(`ItemSlot_Shortcut_01` .. `_09`) on row 1 and `0x100006C1` .. `0x100006C9` (`_10` .. `_18`) on row 2. The
slot number is not a property: it is the list's position in the array `InitShortcutArray` builds
(below).

## Set-up (`gmToolbarUI::PostInit`, VA `0x4BF710`)

- Finds the Use button `0x1000019D`, the Examine button `0x100001A5`, the field `0x1000019E` and inside it
  the name, the two meters, the entry box (given a digits-only input filter) and the slider.
- Builds the panel-button table in this order, reading each button's `0x10000029`: Social, Magic,
  Skills, Quest, World, Options, Inventory.
- Finds the backpack drag mark `0x1000046C`.
- `InitShortcutArray` (VA `0x4BE9E0`) appends the lists `0x100001A7` .. `0x100001AF` then
  `0x100006B7` .. `0x100006BF`, so slot `n` is the `n`-th of those 18; registers the toolbar as each list's
  drag handler; and empties every list (`FlushShortcuts`, VA `0x4BE0B0`).
- Hides both meters, the entry box and the slider.

`gmFloatyToolbarUI::PostInit` (VA `0x4D0470`) reads the window id (`0x1000007E`), runs the above, then
finds the 16 frame pieces, casting the unlocked ones to drag bars (type 2) or resize bars (type 9, the
bottom three) and the locked ones to fields.

## Frame, lock and placement

- **Lock** (`gmFloatyToolbarUI::UpdateLockedStatus`, VA `0x4D0210`): with the UI locked
  (`PlayerModule::LockUI`, VA `0x5D4330`) the eight unlocked pieces hide and the eight `_Locked` images
  show; unlocked, the reverse. It runs on global message `0x0D` (`ListenToGlobalMessage`, VA `0x4D0800`,
  which then forwards every global message to the toolbar's own handler) and after the saved placement
  is applied.
- **Placement** (`UpdateFromPlayerModule`, VA `0x4D0830`): reads the window's saved options through the
  player module's per-window option table (`PlayerModule::InqChatWindowOption`, VA `0x5D6690`, keyed by
  the window id): opacities `0x10000080` / `0x10000081`, then `Option_Placement_X` / `_Y`
  (`0x10000086` / `0x10000087`, a move), `_Width` / `_Height` (`0x10000088` / `0x10000089`, a resize)
  and `_Visibility` (`0x1000008A`). The position and size are skipped when a player-system flag (byte
  `+0x240`) is set; what that flag is was not traced.
- **Resize** (`ResizeTo`, VA `0x4D0A90`): applies the limits above, then saves the new width and height
  back to the same option table. That is how the second shortcut row is opened and kept.

## Panel buttons

- **Click** (`UIElement_Button::HandleButtonClick`, VA `0x472210`): a button with a click action
  (`0x12`, other than 1) sends that input action, as a key press with toggle type 3, to the UI manager when
  the input manager is active. So a panel button does exactly what its toggle key does; the toolbar
  itself does not handle the click.
  Live in Cragstone, the Options button opens Options on Gameplay and lights up. A second press closes
  Options and clears the on image. Its click action is the same `ToggleOptionsPanel` as F11.
- **Overlapping Attributes page**: at 1024 x 768 the Quest button (`0x1000055A`) contains (880, 686).
  With the panels window at (714, 396), an Attributes row covers that point and the press selects it.
  Moving the panels window to (714, 341) puts its passive footer over the same point; stock opens Contracts.
  The footer takes no pointer, so the hit test goes on to the toolbar beneath it
  ([ui-input.md](ui-input.md#the-entered-element)). Original View passes such a press the same way, and the
  toolbar owns its press and release as usual.
- **Following the panel** (`gmToolbarUI::RecvNotice_SetPanelVisibility`, VA `0x4BDF90`): the panel frame
  sends this notice (panel id, shown) whenever one of its panels changes visibility
  (`gmPanelUI::ListenToElementMessage`, VA `0x4BD300`). The toolbar finds the first button with that panel
  id and sets state 6 when shown, 1 when hidden. On a toggle button these set or clear its on property
  (`0x0E`) rather than the state itself (`UIElement_Button::SetState`, VA `0x472160`), so the on image
  follows the panel. A panel with no button is ignored.
- The panel frame shows one panel at a time (`gmPanelUI::RecvNotice_SetPanelVisibility`, VA `0x4BD380`):
  opening one hides the one showing, which sends its own hidden notice. When all seven strip panels live
  in that one frame (inferred, not traced), at most one strip button is on.

## Combat-mode button and ammo

- **Mode** (`gmToolbarUI::RecvNotice_SetCombatMode`, VA `0x4BE2A0`): shows the button for the new mode and
  hides the other three: peace for 1 (`NONCOMBAT`), melee 2, missile 4, magic 8. It also records whether
  the shortcuts are active (any mode but magic) and redraws each filled slot's number, ghosted in magic
  mode (`UIElement_UIItem::SetShortcutNum`, VA `0x4E2220`: overlay array `0x10000042`, ghosted array
  `0x10000043`, empty array `0x1000005E` when the icon is in `ItemSlot_Empty`).
- **Click** (`ListenToElementMessage`, VA `0x4BFB20`): a click on any of the four toggles the combat mode
  (`ClientCombatSystem::ToggleCombatMode`).
- **Ammo object** (`UpdateAmmoID`, VA `0x4BFEA0`): the player's item at `MISSILE_WEAPON_LOC`
  (`0x400000`) when its maximum stack size is above 1 (a thrown weapon), else the item at
  `MISSILE_AMMO_LOC` (`0x800000`), else none. A change redraws the count.
- **Count** (`UpdateAmmoNumber`, VA `0x4BF670`): the missile button's text is the ammo object's stack
  size, 1 when the size is 0, and empty when there is no ammo object.
- Run on login, on a server move that touches the player's missile slots (`RecvNotice_ServerSaysMoveItem`,
  VA `0x4BFF40`, location mask `0xC00000`), when the player's attributes change, and (count only) when the
  ammo object's attributes change (`RecvNotice_ItemAttributesChanged`, VA `0x4C0580`).

## Use and Examine

Clicks (`ListenToElementMessage`, VA `0x4BFB20`):

- **Use** `0x1000019D`: uses the selected object (`ItemHolder::UseObject`); with nothing selected, enters
  the use target mode (the cursor then picks a target).
- **Examine** `0x100001A5`: examines (appraises) the selected object; with nothing selected, enters the
  examine target mode.

The target modes, their picks and how they end are in [ui-target-modes.md](ui-target-modes.md).

The Use button is ghosted (state `0x0D`, which never clicks) when combat use is
zero, the item type has none of bits `0x2 | 0x4 | 0x8` (armour, clothing,
jewellery), and useability has bit 0 set. Otherwise the button is normal, including
with nothing selected. `HandleSelectionChanged` reads the selected
`ACCWeenieObject`'s combat use at `+0xEC` (VA `0x4C0435`), its item type via the
virtual accessor (field `+0xD0`), and its useability at `+0xD8` (VA `0x4C0425`).
The useability helper at `0x4FD860` returns `(~useability) & 1`; higher source or
target flags do not override a set bit 0. The public description's unpack reset
(`0x5ADD20`) defaults useability and combat use to zero when their wire fields are
omitted.

Bridge protocol v183 publishes the three fields for the resolved selected IID
under the selection seqlock. The native backend projects the same fields from its
public object description. The Examine button is never ghosted. The keyboard's
Use (R) and Examine (E) are the UI system's actions, separate from the toolbar.

## Selected-object display (`HandleSelectionChanged`, VA `0x4C0010`)

Runs on every selection notice and on `UpdateToolbarSelectionDisplay` (both VA `0x4C0600`).

1. **A new selection** (the id differs from the last one): clears the name, puts the field in its
   embedded state (no overlay), and for each meter that is showing cancels its query (health or item mana
   with id 0) and hides it; hides the entry box and slider.
2. **Nothing selected**: the Use button goes normal and the field stays empty. An id that does not
   resolve to an object leaves the field as step 1 left it.
3. **Name** (`GetObjectName`, the appropriate form): a coin stack the player owns reads
   `"%d %hs (of %d)"` -- the stack size, the name and the player's `COIN_VALUE_INT` (`0x14`) total; any
   other stack above 1 reads `"%d %hs"`; otherwise the name alone.
4. **Kind**:
   - A stack above 1: the split defaults to the whole stack, or to 1 for an item in the open vendor's own
     inventory whose type has a bit of `0x0DC41CB0`. The entry box shows the split as `"%d"`, the slider
     sits at `split / stack` (float32), and the field goes to `StackedItemSelected` (`0x1000000C`): the
     overlay changes to `0x06004CF4`, the name moves to a truncated left-aligned first line, and the entry
     box and slider show beneath it. No meter is queried.
   - Not a player, without a pet owner and not attackable: `ObjectSelected` (`0x1000000B`, overlay
     `0x06001937`), and the item's mana is queried when the player owns it.
   - Otherwise (a player, a pet or an attackable creature): `ObjectSelected`, and its health is queried.
5. **Use button**, as above.

The split box (`ListenToElementMessage`, VA `0x4BFB20`; `ListenToGlobalMessage`, VA `0x4BF170`):

- Gaining focus selects the box's text. Losing focus parses it (`wcstoul`) and clamps it to `[1, stack]`,
  rewriting the box when the clamp changed it; when the split changed, the slider moves to
  `split / stack` and a `StackSliderChanged(split, stack)` notice goes out.
- A slider move (message 10, whose value is `trunc(position * 1000)`, VA `0x4712E7`) sets
  `split = 1 - trunc(value * stack * -0.001)`, clamped to `[1, stack]`: one more than the slider's share,
  so the lowest position gives 1 and the top gives the whole stack. The box is rewritten and the notice
  sent.
- Escape (key action `0x27`) while the box has focus restores the current split and drops focus; other
  keys are ignored by the toolbar while the box has focus.
- A split-stack request for the selected stack (`RecvNotice_SplitStack`, VA `0x4BDF30`) puts the box into
  editing (two text-element virtuals, slots `0xFC` and `0x104`) and selects its text.
- A change in the selected object's stack size re-runs the display without the step 1 reset.

**Meters** (`RecvNotice_UpdateObjectHealth`, VA `0x4BDDA0`; `RecvNotice_UpdateItemMana`, VA `0x4BDD50`):
a reply for the selected object shows the meter if hidden and sets its position (`0x69`) to the fraction.
A mana reply that says the item has no mana cancels the mana query instead and leaves the meter hidden.
Replies for any other object are ignored.

## Shortcuts

The slot logic, wire messages and persistence are in
[player-state-actions.md](player-state-actions.md) "Item shortcuts"; this section adds what the window
does.

- **Use** (`UseShortcut`, VA `0x4BDFE0`): with a target mode pending, the slot's item is used on it (when
  the slot has an item) and the target mode is cleared; otherwise the item is used (`activate`) or
  selected. The object id is passed without a zero test.
- **Keys** (`ListenToGlobalMessage`, VA `0x4BF170`): `UseQuickSlot_1` .. `_12` (`0x10000042` ..
  `0x1000004D`) use slots 0..11 and `_13` .. `_18` (`0x10000132` .. `0x10000137`) slots 12..17;
  `SelectQuickSlot_1` .. `_12` (`0x1000004E` .. `0x10000059`) and `_13` .. `_18` (`0x10000138` ..
  `0x1000013D`) select instead; `CreateShortcut` (`0x1000010D`) makes a shortcut to the selection in the
  first free slot, picking it up if needed and reporting refusals
  (`CreateShortcutToItem(selection, -1, true, false)`, VA `0x4BE750`). The factory keys are in
   `re/offsets/retail-keymap.md` (1..9 and Ctrl+1..9 use slots 0..8, Alt+5..9 slots 13..17, 0 and Ctrl+0 create).
   Native Original View and Classic use those creation chords. For an item on the ground the native session
   waits for the server's matching inventory transfer before adding the shortcut.
  The notice `UseShortcut` (VA `0x4BE5A0`) uses a slot the same way.
- **Login** (`UpdateFromPlayerDesc`, VA `0x4C04A0`): empties the lists and adds each of the player
  module's 18 entries to its slot without persisting, then finds the ammo.
- **Refusals** go to the chat as `"You cannot make a shortcut to the %s"`, `"You are not carrying the
  %s"`, `"There is already a shortcut to the %s"` and `"There are no free shortcut slots"`.
- **Eligibility** (`IsShortcutEligible`, VA `0x4BDE60`): refused when the object is stuck (public bit
  `0x4`) or a creature (type `0x10`) and is not a player (`ACCWeenieObject::IsPlayer`, vtable slot 4, VA
  `0x58D6C0`), or when its container is the open vendor.
- **Drag over a slot** (`OnItemListDragOver`, VA `0x4BDDE0`): any object that is not an alias, or a
  shortcut alias, marks the slot Accept; nothing marks it Reject.
- **Drag over the Inventory button** (message `0x3E`): a non-alias drag marks the backpack DropIn
  (`HandleInventoryButtonDragOver`, VA `0x4BDE10`); no drag, or the drag leaving, returns it to Normal.
- **Drag out** (`RecvNotice_ItemListBeginDrag`, VA `0x4BE5C0`): starting a drag from a slot removes that
  shortcut at once (persisted) and remembers the slot.
- **Drop** (`HandleDropRelease`, VA `0x4BF450`; message `0x15`, which first resets the backpack mark):
  - on the Inventory button, a real object goes to the main pack: picked up into the player
    (`AttemptToPlaceInContainer`) when not carried, else `PlaceInBackpack`; a failure clears the
    object's waiting state;
  - on a slot, a real object replaces the slot's shortcut and a displaced different item moves to the next
    empty slot to the right, wrapping (`GetFirstEmptyShortcutToTheRightOf`, VA `0x4BE1F0`; the wrap scans
    from 0 up to and including the drop slot);
  - a shortcut alias replaces the slot and a displaced different item goes to the slot the drag started
    from, if that is still empty.
- **Items leaving**: a server move of a shortcut item that leaves it unresolved or no longer the player's
  removes the first slot holding it (`RecvNotice_ServerSaysMoveItem`, VA `0x4BFF40`). A stack fully merged
  into another moves the shortcut to the surviving stack in the same slot (`RecvNotice_FullMergingItem`,
  VA `0x4BF640`).

## Draw order

Within the inner tree (Z descending, then read order ascending; later on top): the two strip separators
(Z 2), then the six strip buttons (Z 1) Social, Magic, Skills, Quest, World, Options, then everything at
Z 0 in read order: the four combat buttons, Use, the field, Examine, row 1's left cap, its nine slots and
right cap, row 2's cap, slots and cap, and last the Inventory button. Inside the field the meters (Z 2)
come first in that order, then the overlay `0x100001A0` (Z 1), then the name, entry box and slider. The root
draws the inner tree first and the frame pieces over it.

The live client nonetheless shows a creature's health meter over the field's `ObjectSelected` overlay. For an item,
which shows no meter, the overlay paints the field green; for a creature or player, the meter's black top and red bar
show and no green does. `RecvNotice_UpdateObjectHealth` (VA `0x4BDDA0`) only shows the meter and sets its fraction, and
`UIElement::SetVisible` (VA `0x462390`) does not move it among its siblings, so why it lands on top was not traced. The
meter covers the whole field, so the two orders differ only in which of them shows.

## Retail oddities

- Adjacent strip buttons overlap by 3 to 5 pixels (Social ends at 89, Magic starts at 85, and so on), and
  each later button covers the earlier one's right edge. The separators sit under the buttons, not over.
- The Inventory button (238 + 63) and row 2's right cap (294 + 8) reach past the inner tree's 300-pixel
  width; the extra 1 and 2 columns are clipped.
- The panel strip has no hover or pressed art: state 3 has no media and states 2, 7 and 8 are absent.
- The mana fill is 146 pixels wide in a 140-pixel meter, so the meter looks full from about
  `140 / 146 = 0.96` up (inferred from the meter rule in ui-panels.md).
- The overlay `0x100001A0` comes after both meters in the draw order, yet the live client shows the health meter over it (Draw order).
- The field's `StackedItem` state (`0x1000000D`), the name's and entry box's grey `0x0D` states, and the
  backpack mark's Accept and Reject states are never set by the toolbar; the slot marks never show
  Reject.
- A new selection cancels the previous object's health or mana query only when its meter was showing, so
  a query whose reply had not yet arrived is not cancelled.
- A stack never shows a health or mana meter.
- The slider's split is one more than its share of the stack (see the split box).
- The pending-target-mode path of `UseShortcut` clears the target mode even for an empty slot, and the use
  and select paths pass an empty slot's id 0 through (selecting 0 clears the selection). Whether an
  empty fixed-size list still yields a list item (so the call reaches that point) was inferred from
  `CreateShortcutToItem`, which treats an item id of 0 as a free slot.
- `AddShortcut` (VA `0x4BE630`) gives the object an unghosted number even in magic mode; it is ghosted
  again only at the next combat-mode change (inferred: the object passes its number on through its
  attributes-changed notice, which was not traced to the slot).
- The eligibility test lets a player character through (a stuck object or a creature passes when it is a
  player); creating the shortcut then fails on ownership. [player-state-actions.md](player-state-actions.md)
  calls that vtable slot an "ownership virtual"; it is `IsPlayer`.
- The toolbar's placement is saved through the chat windows' per-window option table.

## Original View's toolbar

Original View's retail UI host draws this window (`UAcRetailToolbarDomain`, the `0x10000603` window's box) from the
player's DATs at one texel per screen pixel. Its live parity with the 2015 client at the same box: the opaque pixels match
exactly (peace and magic modes, the shortcuts with their numbers and ghosting, and a selected player with its health
meter); the translucent parts show the world behind each.

- **Shortcuts**: the item-shortcut snapshot (slots 0..17) fills the 18 lists in the order above, each with its slot's
  number, ghosted while the player is in magic mode and the empty art on an empty slot. A press on a slot selects its
  item and a click (released over the same slot) uses it, through Mattekar's item-shortcut domain, which leaves the
  shortcuts inactive in magic mode as retail does. A pending target mode can pick the player's own ID from a
  main-pack shortcut. Live on the retail client, dragging a shortcut off its slot selected and removed it without
  activating it.
- **Drags**, as "Shortcuts" above has them: one carried item from the Inventory onto a slot replaces its shortcut.
  On the native backend the main pack can fill a slot with the player's own ID. A displaced item goes to the
  first empty slot to the right (refused while another shortcut edit is under way); a shortcut onto another slot
  swaps the two; a shortcut let go where nothing takes it is removed (Escape keeps it); an
  item on the Inventory button goes to the main pack (`PlaceInBackpack`, or an open container's picked up into the
  player) carrying the selected stack's split as `AttemptToPlaceInContainer` does: a split stack in a pack splits that
  many off to the main pack's end, a split stack in the open container has that many taken into the player's packs, and
  anything else (a worn stack too) goes whole. The slots and the backpack mark show Accept and DropIn while a drag is
    over them. An explicit empty Inventory grid cell accepts a partial drag of worn ammo, creating a carried stack of the
    selected quantity and leaving the remainder equipped.
- **Combat button**: the player's combat mode picks one of the four buttons; a click toggles the mode
  (`ClientCombatSystem::ToggleCombatMode`, through the native session or the retail client). The ammo count is the
  stack size of the equipped thrown weapon, else of the ammo.
- **Panel strip**: Social, Magic, CharacterSheet, Journal, Map and Inventory toggle through Mattekar's panel registry.
  Options uses F11's hosted Options toggle. Each button's on image follows the visibility of its hosted panel.
- **Use and Examine**: Use uses the selection (the player's own item through the Inventory, anything else as a use of
  it); Examine appraises it. With nothing selected they enter the use and examine target modes, and a shortcut press
  with a target mode pending picks the slot's item instead of selecting or using it
  ([ui-target-modes.md](ui-target-modes.md), "Mattekar").
- **Selection**: the name (`MakeSelectionTitle`'s retail forms, coin totals included), the field's state, the health
    meter once the selection's health is known (the overlay hidden under it, above), the mana meter once the selected
    item's mana is known (below), and for a stack the entry box and the slider at its split. A new selection or stack-size
    change starts at the whole stack, or at one for an item in the active vendor's stock matching the mask above.
    The vendor quote uses the same default on its first paint. A press and drag on the slider sets the split as retail's
    slider move does, the thumb staying where it is let go. A press on the entry box
  or `SelectionSplitStack` (Classic `T`) gives it the keyboard with its text selected for replacement. The first digit
  replaces it and the caret blinks at the end. Digits type,
  Backspace deletes, and every other key stays with the box, so neither movement nor a shortcut fires while it has focus.
  Enter, a press anywhere else and the box losing focus read the text as "The split box" above (the slider moving to
  `split / stack` when the split changed); Escape, from the box or the shell's Escape, which asks the box first, restores
  the split and closes nothing. A new selection, or the stack's size changing, drops the edit. The Inventory's drags of
  that stack carry the split (the inventory domain keeps it): onto a stack of its kind the split merges, a drop that
  would move the stack into a place or a pack splits that many off there instead, and a drop on the world or on someone
  gives or drops the split; the Give and Drop questions start at a split below the whole stack. The Use button's
  ghosting follows the selection; for a world object the bridge gives its item type but not its useability or combat
  use, so a creature (a player too) shows ghosted and anything else normal, where retail shows a usable creature (a
  vendor, an NPC one talks to) normal.
- **Item mana**: the hidden client's own toolbar still queries the mana of an owned item when it is selected. The bridge
  hooks the answer (`ClientUISystem::Handle_Item_QueryItemManaResponse`, VA `0x564D80`;
  [re/offsets/ui-semantic-events.md](../offsets/ui-semantic-events.md)) and publishes it with the selection (protocol
  v186 `AcSelectionMana`), as it does the health meter's health, and the host shows the mana meter at that fraction
  while the last answer about the selected item succeeded. The overlay is hidden under it as under the health meter;
  that retail draws the mana meter over the overlay too is inferred from the health meter (same Z, same `SetVisible`
  path), not seen live. A failed answer that follows a successful one for the same selection hides the host's meter,
  where retail's `RecvNotice_UpdateItemMana` returns and keeps it. The native session sends
  [selection health and item-mana queries](selection-vital-queries.md) directly. It publishes health in the existing
  selection fields and mana in the shared v186 fields the toolbar reads.
- **Native meter verification**: The queries and their UI model values were verified in a live native session.
  Meter rendering was checked in the UI-only developer preview. A live meter check in full native Original View
  emulation remains pending.
- **Frame, lock and height**: the window's own bars on the host (re/wire/ui-layout-state.md, "Window controls"): its
  top, sides and upper corners drag it, its bottom resizes it between 100 and 132 (one row or two), and the UI lock
  shows its locked frame. The surface takes the world's press while it shows.

## Not covered

- Meter smooth movement (`0x6A`): the fill's animation toward a new value.
- On the host: a selection shown in the split box (it has a caret but no highlight), a
  movement key already held as the box takes focus (it keeps moving until released; retail stops reading such a key when a text field takes focus, not checked for this
    box), the selected name's truncated-text tooltip (`0xD0`), and the use and examine target modes' own cursors (they wear
    the targeted-use ones). The shortcuts' hover tooltips follow [ui-tooltips.md](ui-tooltips.md), their cooldown marks
  [ui-item-cooldowns.md](ui-item-cooldowns.md). A shortcut's drag is removed only when its drop is not taken
  (retail removes it as the drag starts; the end state is the same).
- The root's `HideDetail` / `ShowDetail` states (`0x10000006` / `0x10000007`): nothing in the toolbar
  code sets them.
- The floaty root is itself a `gmToolbarUI` and the tree it contains is a second element of type
  `0x10000007` (`0x1000001B`). How retail keeps the two from both handling the same lists and keys was
  not settled; the bridge finds exactly one live element with the `gmToolbarUI` vtable.
- The saved opacities, the floaty's `MoveTo` and
  `SetVisible`, and the player-system flag that skips saved placement.
- Which element registers for each panel's toggle action (the UI manager's visibility-toggle listeners)
  and what happens to a toggle button's on state when its action does nothing.
- The meaning of the type mask `0x0DC41CB0` bit by bit.
