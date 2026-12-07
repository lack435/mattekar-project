# Item icons and item lists

How the 2015 client draws the items in its windows: the 32 x 32 icon it composes for each item,
and the item lists (the inventory's grid, its pack rail) that hold one slot per item. Element
trees, states and scrollbars are in [ui-panels.md](ui-panels.md), and the blit kernels in
[ui-art.md](ui-art.md). The core implements the icon in `AcUiItemIcon.h` and the lists in
`FUiPanel::SetItemList` (`AcUiPanel.h`).

## The icon

`IconData::RenderIcons` (VA `0x58DFB0`) builds an item's icon from five values of its public
description: the icon (`InqIconID`, VA `0x58D730`), the icon underlay and overlay, the item type
(`InqType`, VA `0x58D700`) and the UI effects. `IconData::UpdateIcons` (VA `0x58E800`) builds it
again whenever one of the five changes. For the player's own object (`IsThePlayer`, VA
`0x58D200`), whose slot is the main pack, the icon is instead the one the enum-to-id maps name for
value `0x10000004` in category 7, and the type is `0x200` (container).

Two more images come from the enum-to-id maps (`DBObj::GetByEnum`, VA `0x415730`; the master map
names a category's map, which names the value's image, as in [ui-strings.md](ui-strings.md)):

| Image | Category | Value |
|---|---|---|
| Backdrop | `0x10000004` | lowest set bit of the type plus one; `0x21` when no bit is set |
| Effect | `0x10000005` | lowest set bit of the effects plus one (0 when none); `0x21` when that value has no image |

The lowest set bit is the bit index from 0 (`LowestSetBit`, VA `0x685460`, returns -1 for 0). An
id of 0, or one that does not load, contributes nothing; there is no placeholder here.

The icon is composed on two new 32 x 32 surfaces in the UI format, each blit copying from the two
surfaces' top-left corners as far as both reach (`SurfaceWindow::Blit`, VA `0x442C70`, whose mode
argument is 0 Normal, 1 3Alpha, 2 4Alpha):

1. The front surface (retail's drag icon): the icon with Normal, then the overlay with 4Alpha.
   When the effect image is at least 32 x 32, every front pixel that is exactly `0xFFFFFFFF`
   (opaque white) becomes the effect pixel at the same position (`SurfaceWindow::ReplaceColor`,
   VA `0x441750`).
2. The icon: the backdrop with Normal, the underlay with 3Alpha, then the front surface with
   3Alpha. 3Alpha keeps the destination alpha, so the icon's alpha is the backdrop's.

A slot shows the icon with Normal over its icon element (`UIItem::SetIcon`, VA `0x4E2D10`).

## Item lists

An item list (`UIElement_ItemList`, element type `0x10000031`) has no image of its own; it draws
its slots. Each slot is created from a slot layout element in layout `0x21000037` (the list's
property `0x1000000E` names it; `InternalCreateItem`, VA `0x4E4200`), one per place in the list:
the list's fixed size (`0x10000015`), which the inventory sets from the shown container's item or
pack capacity. The list creates its slots empty, and an item fills the first empty slot in list
order (`AddItem`, VA `0x4E4A90`).

The list lays its slots out as a list box does (`UIElement_ListBox::UpdateLayout`, VA `0x46E820`).
With `N` slots and the maximum columns `c` (property `0x5F`, signed): a negative `c` puts every
slot in one row; otherwise there are `min(max(c, 1), N)` columns and as many rows as that needs.
Each column is as wide as its widest slot and each row as tall as its tallest, with no spacing.
Property `0x5C` fills across rows first when set and down columns first when not. Slots are
placed from the list's top-left corner, clipped by the list. The content size then sets the
scrollbars the list names (properties `0x72` vertical and `0x71` horizontal, element ids) as
ui-panels.md describes, with the list unscrolled.

## Slots

A slot (`UIElement_UIItem`, type `0x10000032`) finds its parts by element id: the icon
`0x1000033B`, the overlays `0x1000033C`, the name `0x10000344`, the selection `0x10000342`, the
open-container frame `0x10000450`, and the capacity and structure meters `0x10000347` and
`0x10000348` inside the overlays. `UIItem::SetState` (VA `0x4E2190`) passes its state to the icon,
the name and the overlays; the empty state `0x1000001C` also hides the selection. In the slot
layouts the empty state shows the empty-slot art on the icon and hides the overlays, and the
filled state `0x1000001D` shows the overlays and leaves the icon's image, which the item's icon
then replaces.

With an item:

- The selection shows while the item is selected (`SetSelectedState`, VA `0x4E1ED0`). A list follows the
  client's selected object (`ItemList::RecvNotice_SetSelectedItem`, VA `0x4E41F0`, clears the old object's slot
  and sets the new one's), so the main pack, whose object is the player, shows it while the player is selected.
- The open-container frame shows on the container whose contents the window lists
  (`SetOpenContainerState`, VA `0x4E1E90`).
- The capacity meter (`UpdateCapacityDisplay`, VA `0x4E2370`) shows on a pack list's slot when the
  container's item capacity is at least 1 and it holds items (`GetNumContainedItems`, VA
  `0x58CCE0`): the value is held over capacity, clamped to 0 to 1. Otherwise it hides.
- The structure meter (`UpdateStructureDisplay`, VA `0x4E2430`) hides when the maximum structure
  is 0 or the structure equals it, and otherwise shows structure over maximum, clamped.

- **The shortcut number** (`UIItem::SetShortcutNum`, VA `0x4E2220`): an item on the toolbar's shortcut slot `n` (0
  to 17) shows a badge, the slot's descendant `0x1000034A` inside the overlays. A negative number hides it. Otherwise
  the badge's own image array picks the art at index `n`: `0x1000005E` while the icon is in the empty state, else
  `0x10000043` when ghosted (the toolbar ghosts its numbers while the player is in magic mode) or `0x10000042`; the
  image is set with draw mode 3 (alpha) and the badge shows. In the DATs slots 0 to 8 carry the numbers 1 to 9 and
  slots 9 to 17 one blank image. The object's shortcut number reaches every slot showing it, so an item in the
  inventory grid shows the same badge (`ACCWeenieObject::SetShortcutNum`, VA `0x58CF30`).

Scrolling a list and the marks a drag puts on slots (the ghosted source, the drag-accept states) are
in [ui-input.md](ui-input.md).

## Picking up into an occupied pack slot

An item dragged off the ground onto an occupied Inventory grid slot goes into the open pack at
that slot's item ordinal. Items at and after that ordinal move down. On stock in Cragstone, a
Round Shield released on the left half of slot 0 and on the right half of slot 2 called
`UIAttemptPutInContainer` with the player IID and ordinals 0 and 2. Each pick-up landed at the
observed ordinal. A drop uses the slot itself, independent of the half under the pointer.

An item dragged from an open external container uses the same exact destination placement, with
its source session validated as described in [external container offsets](../offsets/external-container.md#preferred-and-exact-take).
Dropping on an occupied slot in a full pack is refused even when another pack has room.
Dropping a pack among the items is refused. The pack-icon and empty-grid routes give the item
an available place in the pack. The paper doll starts an owned-item drag. A toolbar
shortcut drags its alias, whose release outside the toolbar removes the shortcut.

## Moving a carried item onto the Backpack icon

In the paired stock and native sweep for #6865, a single whole item from a carried Sack
landed at main-pack ordinal zero when released on the Backpack icon and when the main pack
had room. The same item and stack count appeared before the items already there on both stock
takes. Stock can combine with a compatible stack before inserting. Hosted Original View checks
for a whole-stack merge in the main pack first and otherwise requests ordinal zero. The slot
hit test above applies to releases on an explicit item-grid cell.

## Equipped-item selection

An occupied equipment slot or the paper-doll figure's worn-item region selects that exact item for
gameplay as well as highlighting it locally. In a live stock Holtburg control, clicking a wielded
Training Wand selects its IID; `0` (Create Item Shortcut) assigns that item to the first empty toolbar
slot, and `1` uses the assigned wand (taking it off when wielded, putting it on when carried).

Hosted Original View sends the same native SELECT command for equipment clicks as an unmodified
backpack-grid click. Empty equipment places send none; clicking a figure region without a worn item
keeps its separate player-selection behavior.

## Carried-item selection with Ctrl

In the paired stock and native sweep for #6863, stock Ctrl-click on an occupied item slot selected
the clicked IID globally. The click replaced the selected item in the main pack and replaced the
open Sack's selection when its contents were shown. Hosted Original View uses the same single
selection as a plain click for Ctrl by itself. Selecting one item this way ends any local bulk
selection, so a later drag of that item carries only its IID. The paired sweep covered Ctrl alone.
Remastered keeps its existing modifier and range selection.

Not covered: the quantity text, cooldowns, the sell and trade marks, and spell icons (drawn with
3Alpha).

## Verification

Fixture tests cover the composition (backdrop and effect lookups and fallbacks, the white
replacement, the overlay, the player's pack icon and the kept backdrop alpha) and a list's grid,
slot states, selection, capacity meter and scrollbar.

On the installed DATs the core draws the Inventory window (`0x21000023`) of a character carrying
14 items in its main pack and one side pack. Against retail's backbuffer at 1024 x 768, outside
the paper-doll field, every opaque pixel matches: 31,282 of the chrome, 18,432 of the item grid
and 10,368 of the pack rail. Retail's repeat captures are identical there. The main pack's meter
shows 14 items of 102. The paper-doll field (47,936 pixels) is not compared.
