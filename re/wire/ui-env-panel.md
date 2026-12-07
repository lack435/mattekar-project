# UI environment panel

How the 2015 client shows the windows a game object opens beside the world: the loot window, the vendor, secure
trade, salvaging and the slumlord. They are pages of one floating window, the environment panel
(`gmFloatyEnvPanelUI`, element type `0x1000004E`; layout `0x2100006D`, `classic_floatyenvpanel`, root `0x100005FB`
`RootFloatyEnvPanel_Field`, 610 x 120), which shows one page at a time. The gameplay layout places it as element
`0x100005FD` (window id 6, tag `ENVP`; [ui-layout-state.md](ui-layout-state.md)). Element trees, item lists and
scrollbars are in [ui-panels.md](ui-panels.md) and [ui-items.md](ui-items.md), pointer input in
[ui-input.md](ui-input.md); the open-container session the bridge publishes is in
[re/offsets/external-container.md](../offsets/external-container.md).

## The window

The root's limits are maximum height `0x78` (120), maximum width `0x3E8` (1000), minimum height `0x78` and minimum
width `0x19A` (410): the height is fixed and the width runs from 410 to 1000. The root is hidden in the layout
(`0x3B` = 1).

| Element | What |
|---|---|
| `0x10000663` .. `0x1000066A` | the `_Locked` frame: corners and borders (fields, type 3, `0x3B` = 1), images `0x060074C3`, `BF`, `C4`, `C0`, ... |
| `0x1000066C`, `0x10000670` | drag bars (type 2): the top and bottom borders |
| `0x1000066B`, `0x1000066D`, `0x1000066E`, `0x1000066F`, `0x10000671`, `0x10000672` | resize bars (type 9): the four corners and the two sides, each on its left (`0x2B`) or right (`0x2C`) edge, so a resize moves only a side |
| `0x1000005D` `ExternalContainer` | the loot page (`gmExternalContainerUI`), panel id `0x12` |
| `0x1000005E` `SalvagePanel` | [salvaging](ui-salvage.md), panel id `0x13` |
| `0x1000005F` `SecureTrade` | secure trade, panel id `0x14` |
| `0x10000060` `Slumlord` | [the slumlord](ui-slumlord.md), panel id `0x15` |
| `0x10000062` `Vendor` | the vendor (`gmVendorUI`), panel id `0x17` |

Each page stands at (5, 5), 600 x 110 (edges `1112`, so it follows the width), and names its panel in property
`0x10000029`. The frame's bars and lock work as every floating window's ([ui-layout-state.md](ui-layout-state.md),
"Window controls").

## One page at a time

`gmEnvPanelUI::SetupChildren` (VA `0x4CD6B0`, from `PostInit`, `0x4CD7F0`) records each page with its panel id and
hides it. A page that shows or hides raises element message `0x18`; the panel's listener (`0x4F64F0`) turns that
into `CM_UI::SendNotice_SetPanelVisibility(panel id, shown)` (`0x47A4A0`). The floating panel's
`RecvNotice_SetPanelVisibility` (`0x4F6560`):

- **Shown:** a different page that was showing hides (and its own notice says so), the new page shows, and the panel
  shows.
- **Hidden, the page showing:** the page hides; with no page to return to (none of the pages asks for one), the panel
  hides.
- **Hidden, another page:** that page hides; the panel stays.

So the panel shows exactly while one of its pages does, and opening one page closes the one before.

At 1024x768 with Decal off, three visible stock opens at Oneros showed the Vendor page at its settled bounds
on the first captured frame, including two reopens after closing the page. The frame, goods, quote and Close
button were all in place together. Original View uses the same floating frame for Vendor, chest and corpse
loot, trade, salvage and the slumlord. Each page should first appear at the panel's current placement and size.

## The loot page

`gmExternalContainerUI` (`0x1000000D`), layout `classic_externalcontainer` (`0x21000008`), placed in the floating
panel at 600 x 110 over image `0x06004CC2`:

| Element | What |
|---|---|
| `0x10000064` `Container` | the ground object itself: one fixed place (`0x10000015` = 1), at (5, 5) 36 x 36 |
| `0x10000067` `ContainerList` | the ground object's packs: a strip (max columns -1) of 36-pixel places with its horizontal scrollbar `0x10000066` |
| `0x10000068` `CloseExtContainerPanelButton` | the close button, top right |
| `0x1000006A` `Ext_Container_ItemList` | the open container's items: a strip of 32-pixel places, 584 wide, with its horizontal scrollbar `0x1000006B` under it |

`PostInit` (`0x4CC9D0`) finds the three lists, hangs the item list under both the top slot and the pack strip
(`ItemList::SetChildList`), so a press on the ground object or on a pack opens that container in the item list, and
hides the page.

- **Opening:** `SetGroundObject` (`0x4CC7C0`) puts the ground object in the top slot, its packs in the strip, opens the
  ground object itself in the item list, registers a range handler at the object's use radius and shows the page,
  which shows the panel.
- **Closing:** the close button (element message 1 from `0x10000068`) hides the page. A hide of the initialized page
  (`OnVisibilityChanged`, `0x4CCB40`) runs `CloseCurrentContainer` (`0x4CC8A0`): it uses the ground object again
  (`ItemHolder::UseObject(id, 0, 0)`), which the server takes as a close, drops the range handler and empties the
  lists. Walking out of the use radius (`OnObjectRangeExit`, `0x4CC900`) and the server's stop-viewing notice
  (`0x4CC6F0`) hide the page the same way.
- **An open pack that leaves** (`RecvNotice_ServerSaysMoveItem`, `0x4CC720`) opens the first container again
  (`ItemList::OpenFirstContainer`).
- **Items:** a press selects the item; a double-click takes it into the player's pack (live on the retail client: a
  corpse's item moved into the pack and the corpse's list shrank by it). In a chest, double-clicking Tart Apples
  selects the stack and leaves it in the chest. A drop on the page is accepted when the item may go into the ground
  object (`DragItemAcceptable`, `0x4CC750`, through `ItemHolder::CheckHookStatus`).

### Places in a list

An item list's place count is property `0x10000015`. When a list shows a container's contents
(`ItemList::SetParentContainer`, `0x4E5660`), `UpdateContainerListSize` (`0x4E4670`) sets it:

- the container is openable (weenie bitfield `0x1`) or is the player: its capacity, containers capacity for a pack
  list and items capacity for an item list; a capacity of -1 (none) sets -1;
- otherwise: 0.

A count of 0 or more gives the list that many places (`UpdateFixedSlots`, `0x4E45A0`), the items first and empty
places after them. With -1, `UpdateEmptySlots` (`0x4E4390`) works from the view: on a strip (max columns -1) it adds as many empty places
as fit in the width left after the items, and when none fit and property `0x10000017` is set, one empty place after
the last item. Both loot strips have `0x10000015` = -1 and `0x10000017` = 1 in the layout. Live, a drudge's corpse
(items capacity 120, containers capacity 10) shows 10 pack places and 120 item places; an unlimited chest shows its
strips filled to their width.

### Strip scrolling

A list whose only scrollbar is horizontal scrolls across (`ListBox::ScrollToX`, `0x46D950`): its arrows step a place,
its track pages a view, its thumb drags it. The wheel scrolls only through a vertical scrollbar
(`Scrollable::ListenToElementMessage`, message `0x1C` codes 5 and 6), so it does nothing over the loot strips.

### Incoming owned-item drops

An owned item dropped into the loot page goes through the same container-placement path as an Inventory move:
`ItemHolder::AttemptToPlaceInContainer` names the destination container and place. The item list's parent is the
container it currently shows, including a pack opened from the upper strip. The root's own slot names the root;
the upper strip's occupied pack slot names that pack. A pack being carried is one object with its children, not a
request to place each of its contents separately.

With the selected toolbar amount below the source stack count, the placement calls
`ACCWeenieObject::UIAttemptSplitToContainer` and `CM_Inventory` sends the split directly to the destination. It
does not first split into the player's pack and then move the new item. A live stock drop with seven selected
from a 250-unit owned stack named the external root, place zero and amount seven. The server described a new
seven-unit item in that root. The placement emitted no preliminary "Splitting ..." notice. Whole items use the
ordinary container-placement request. The client waits for the server's item placement and stack updates.

Admission still matters: a live plain Chest (WCID 143) refused both an empty and a populated Pack, and an empty
Sack, with `The <name> can't be put in the container`. Giving that same test chest ten explicit pack slots did
not admit them. Their parent and child graph stayed intact. Capacity alone therefore does not establish that a
portable container may be placed there; the placement path and server retain the admission decision.

## What Original View's host does

`UAcRetailEnvPanelDomain` builds the panel from the player's DATs and hosts it at window `0x100005FD`'s saved box
while one of its pages is open: the loot page while the game has a container open, the vendor page while a vendor
is open ([ui-vendor.md](ui-vendor.md)), the trade page while the trade window is up ([ui-trade.md](ui-trade.md)),
the [Salvage page](ui-salvage.md) during a staging session, and the [Slumlord page](ui-slumlord.md) while
a marker profile is active.
The page opened last takes the panel, the others hiding; the panel goes when none is open.

The loot page:
- **Lists:** they come from the open-container session (the root's packs, then the open container's items, in the
  session's order), each list's place count as `UpdateContainerListSize` sets it.
- **Input:** a press on an item selects it (the client's own selection); a press on the ground object or a pack opens
  it in the item list; a double-click on an item takes it (the Inventory's Take), except food in the standard Chest
  (WCID 143).
  The close button closes the container.
- **Incoming drags:** owned items go through the existing Inventory store policy. The root icon chooses the root,
  an occupied pack slot chooses that pack, and the lower strip chooses its shown container. A partial toolbar
  quantity splits directly there; refused drops stay with the page and never fall through to a world drop.
- **Layout:** the core lays out the places and scrolls the strips as above.

Not yet on the host:
- the loot page's range handler (the bridge's session closes when the client's does);
- tooltips.
