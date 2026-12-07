# UI vendor

How the 2015 client's vendor window (`gmVendorUI`, layout `classic_vendor` `0x21000012`, root `0x100000B7`) works. In the
floating environment panel it is the page `0x10000062` (panel id `0x17`; [ui-env-panel.md](ui-env-panel.md)), with the
same child ids. The vendor's wire messages, prices and the bridge's session are in
[re/offsets/vendor.md](../offsets/vendor.md). VAs are from the disassembly; text is the client's own strings.

## Elements

| Element | What |
|---|---|
| `0x100000B8` | the tab panel (type 8): tabs Items `0x100000B9`, Buying `0x100000BA`, Selling `0x100000BB`; pages `0x100000BC`, `0x100000C4`, `0x100000CD` |
| `0x100000BD` | Items: the vendor's goods (a strip, slot `0x1000033A`) |
| `0x100000BF` | Items: the type menu (type 6) |
| `0x100000C0`, `0x100000C1` | Items: the selected good's name and cost texts |
| `0x100000C2`, `0x100000C3` | Items: Buy, Add to List |
| `0x100000C5` | Buying: the buy list (a strip) |
| `0x100000C7`, `0x100000C8` | Buying: the total and purse texts (right-justified) |
| `0x100000C9` .. `0x100000CC` | Buying: Buy Item, Buy All, Clear Item, Clear List |
| `0x100000CE` | Selling: the sell list (a strip; the only list with a drag handler) |
| `0x100000D0`, `0x100000D1` | Selling: the total and purse texts |
| `0x100000D2` .. `0x100000D5` | Selling: Sell Item, Sell All, Clear Item, Clear List |
| `0x100000D6` | the close button |

A button shows state 1 when enabled and `0x0D` when ghosted (its layout's disabled image).

## Set-up, opening and closing

`PostInit` (`0x4C1590`) builds three sub-windows over the pages: the items page (`0x4C1150`: the goods list, the type
menu, the texts and buttons), the buy page (`0x4C1310`) and the sell page (`0x4C13D0`, which registers the sell
list's drag handler). It listens for the notices OpenVendor (`0x4DD20E`), AddItemToSell (`0x4DD218`), SetSelectedItem
(`0x186AA`), ItemAttributesChanged (`0x186AB`), ItemListBeginDrag (`0x4DD256`), ServerSaysMoveItem (`0x186A8`),
CloseVendor (`0x4DD253`) and FillComponentBuyList (`0x4DD259`), for global message 3, and for the player's int
qualities `0x14` (CoinValue) and 5. It opens no tab; the page stays hidden.

`OpenVendor` (`0x4C5790`), on the vendor info:

1. totals the player's money (`UpdateTotalValue`, `0x4C54D0`);
2. closes a vendor already open, keeping the lists when it is the same vendor;
3. stores the vendor, registers a range handler at its use distance, copies its profile and stock (a client object per
   stock item), and on a refresh drops buy lines whose item left the stock;
4. opens a tab: a new vendor opens Items, or Selling when it was opened by dropping an item on it (shop mode 3); a
   refresh keeps the tab;
5. opens the items, sell and buy sub-windows in that order, and shows the page, which shows the environment panel.

The close button: with both lists empty the page hides. Otherwise it asks "You have not completed all transactions.
Are you sure you want to leave this vendor?" and hides on Yes. Walking out of range (`0x4C0F70`) hides it. The hide
(`OnVisibilityChanged`, `0x4C4410`) closes the sub-windows, drops the range handler, deletes the stock objects,
flushes both lists and ends the client's vendor session (`ClientUISystem::CloseVendor`). Nothing goes to the server.

### Remastered placement

In the htpc comparison (#6847), stock and native Original View exposed the
whole purchase panel at 1024x768. In Remastered at 150% UI Scale, a Vendor
frame that fit the viewport could still open with its right edge clipped
when there was too little room to dock it beside Inventory. The undocked
default keeps the frame centered horizontally with its top in reach. When
the frame fits, the player can use Buy and Close without moving it first.
The window manager still resolves docking and the player's saved placement.

## Tabs

The tab panel's own `OpenTab` (`0x46C110`) shows a tab's page; the vendor's listener (`0x4C62F0`, message `0x2C`)
refreshes the page that opened (the goods list, the buy page or the sell page). While an item is dragged over the
window and the Selling page is not open, it opens Selling (`UpdateDragOver`, `0x4C1030`).

## Items

**The type menu** (`0x4C22C0`): there is no "All" entry. An entry shows only when a stock item's item type has a bit in
its mask. In this order:

| Entry | Mask |
|---|---|
| Armor | `0x2` |
| Books, Paper | `0x2000` |
| Clothing | `0x4` |
| Containers | `0x200` |
| Food | `0x20` |
| Gems | `0x800` |
| Jewelry | `0x8` |
| Keys, Tools | `0x20004000` |
| Miscellaneous | `0x490` |
| Services | `0x100000` |
| Spell Components | `0x1000` |
| Trade Notes | `0x40000` |
| Weapons | `0x101` |
| Mana Stones | `0x80000` |
| Magic Items | `0x8000` |
| Alchemical Items | `0x4800000` |
| Cooking Items | `0x400000` |
| Fletching Items | `0x9000000` |

Each entry keeps its mask in property `0x10000039`. The menu keeps its selected index (clamped to the entries shown; 0
for a new vendor), and choosing an entry fills the goods list.

The first visible list after opening the vendor or choosing a type already
highlights the first available good and displays its name and quote. The
hosted page has the stock and price data for this presentation before the
normal gameplay selection reaches the next published frame.

**The goods list** (`UpdateItemsList`, `0x4C2A90`):
- the stock in the server's order, the items whose type matches the chosen entry;
- an unlimited item (amount -1) that stacks shows as a stack of its maximum;
- a finite one shows what is left after the buy list's amount (none left: not shown), at most a stack.

**The selection:**
- The selected good's remaining finite amount shows over it (`0x4C18B0`).
- A new selection defaults to one unit for stock with an item type in the toolbar's single-unit mask. At
  Avalenne Hilmad in Cragstone, the Health Draught displays a stack of 100, starts at split 1 and quotes 124p.
  The offer's supply governs its display and quantity cap. The item type governs its starting split.
- Live stock control at Holtburg's bowyer: selecting unlimited Arrow starts the toolbar split at the display stack
  of 1,000, names `1000 Arrows`, and quotes 1,350p. Add to List stages 1,000 for 1,350p. Reducing the toolbar slider to
  439 changes the selected quote and staged total to 593p; Buy sends 439 and charges 593p. A Shortbow stays one item
  at 270p. These observations use rendered stock controls, not injected vendor packets.
- The name text is the item's name, or "%d %hs" (the quantity and the plural name) for more than one.
- The cost text is "%s %hsp (you have %hsp)": "costs" for one or "cost" for more, the price and the player's money,
  both comma-grouped.
- In another currency, the cost text is "This item costs %d %s. You have %d %s.".
- The price is the vendor's sell price, ceil(sellRate x value x quantity - 0.1), at least 1; trade notes use 1.15.
- With no good selected, both texts are empty and Buy and Add to List are ghosted.

**Buttons and presses:**
- **Buy** buys the selected good at once.
- **Add to List** adds the quantity (or 1) to the buy list; a repeat adds to the same line. Past 5000 on a line:
  "I can't possibly sell you that much! Please be a little more reasonable."
- A double-click on a good buys it at once (`0x4C4CC0`).

The hosted page shares the toolbar's split quantity. Before a toolbar edit, both use the stock item type rule above.
The page caps the quantity at the displayed stack and the finite amount not already staged. It quotes the same
whole-quantity price as the staged line (round once, not rounded unit
price times quantity). Native name queries project vendor goods at their display count -- the maximum stack for
unlimited stock, or at most that stack for finite stock -- without changing the world's server-supplied item count.
The shared page also fixes the retail-backed hosted path; direct stock rendering already has this behavior.

## Buying

### Purchase affordability refusal

Retail `gmVendorUI::BuySingleItem` resolves the selected stock object and
computes its extended price before sending a purchase. When the price exceeds
the available vendor currency, it displays exactly `You don't have enough money`
(no final period) as a local centre-screen notice, type 26 (`0x1A`), and returns
without sending. The wording is the same for pyreals and alternate currency.
Equality is affordable; a missing stock object returns before this notice.

A matched rendered stock/native control at Oneros the Gem Seller in Shoushi
selected Acid Emerald, quoted 270 pyreals with 25 available, then pressed Items
Buy with insufficient funds. Stock remained on Items and emitted one type-26
notice; native remained on Items silently. Neither transferred currency or the
item. This establishes the direct-buy refusal in addition to Buy All below.

The hosted purchase path distinguishes valid but unaffordable lines from stale
inventory/vendor data, invalid lines, an empty purchase, a pending operation,
and dispatch failure. Only the affordability refusal produces this notice.
This applies to Items Buy/double-click, Buying Buy Item/Buy All, and confirmed
purchases. A rejected immediate buy leaves the Buying list as the player staged it,
including an empty list. A rejected staged purchase keeps its lines. Neither sends
a purchase request.
Selling alone does not produce a purchase-affordability notice.

**The list:** the buy list, a stacking line as one stack and any other as that many items.

**Texts:**
- **Total:** "Buying %d %s worth %hsp", with the count, "item" or "items", and the comma-grouped sum of the
  prices; in another currency, "Buying %d %s worth %d %s.".
- **Purse:** "You have %hsp", from the player's CoinValue; in another currency, "You have %d %s.".

**Buttons:**
- **Buy Item** buys the selected line at once.
- **Buy All:**
  - "You don't have enough money" when the total is more than the purse;
  - "You must empty some slots in your backpack first" when the pack has too few free places;
  - otherwise it sends the whole list and empties it.
- **Clear Item** removes the selected line (one of a non-stacking one).
- **Clear List** empties the list.
- A double-click on a line removes one ("Removing %s from shopping list").

**Ghosting:** Buy All and Clear List are ghosted while the list is empty, and Buy Item and Clear Item while the
selection is not in it. Too little money never ghosts a button.

On the staged Buying Leather Bracers, the selected-item R bound to Use was silent. F bound to Move to Inventory
displayed `Not all the items are avaliable.` and `The Leather Bracers can't be put in the container`, both type 26.
The selected good remained staged and neither shortcut bought it. The hosted native shortcuts apply this behavior
to an exact good still on the current Buying list. The owned item in a Selling row keeps its ordinary Use and
Move to Inventory behavior.

For both lists, the hosted page emits `Removing <item> from shopping list` as type 26 after successful
double-click removal. Clear Item uses its separate silent button path. A paired Peddler control observed this on
one staged Bracers purchase and one staged Parchment sale, with no transaction, funds change, or ownership change.

## Selling

**How an item gets onto the list** (no double-click adds one):
- a drop on the sell list;
- a drop on the vendor itself (AddItemToSell, from `ClientUISystem::AttemptSellToVendor`, `0x564DB0`; for a vendor
  not open yet the item waits for its vendor info).

While dragging, the slot shows accept (`0x10000040`) or refuse (`0x10000041`).

**Refusals** (`DragItemAcceptable`, `0x4C2CB0`):

| Case | Text |
|---|---|
| an item the player is not carrying | "You can only sell items you are carrying" |
| a type the vendor does not buy, or a retained item | "That item cannot be sold here" |
| no value | "That item has no value and cannot be sold" |
| below the vendor's minimum | "That item is too cheap to sell here" |
| above its maximum (trade notes exempt) | "That item is too valuable to sell here" |
| anything else | "You cannot sell that here" |

A drop on the sell list (`VendorSellUI_AcceptDragObject`) runs the check on each dropped item with its quiet flag
off, so every refused item shows its text on the notice line (`ECM_UI_SendNotice_DisplayStringInfo`, chat type
`0x1A`) and nothing goes on the list for it. A pack's contents are checked quietly.

Native (#6726): the reason comes from the bridge's sell-candidate flags (`AC_VENDOR_ITEM_REJECTED_*`; a magic item
takes the last case). Two refusals are the server's, which this check never sees: a pack with something in it gets
Sell Item's "Cannot sell container that isn't empty", and an item the server will not buy gets the last case.

**Packs and stacks:**
- A pack with items adds its acceptable contents ("Selling contents of %s").
- Part of a stack is split off on the server first ("Splitting the %s before selling them"; "Cannot split the stack to
  sell it"). The part is the drag's: a stack dragged with the toolbar's split below its size. The drop splits it
  into the stack's own container, puts the whole stack on the list, and swaps the line to the new object of the
  same weenie and the split's size when it shows (`VendorSellUI_ItemAttributesChanged`). A failed split adds nothing.
  Native, on the Original View vendor page, splits through the vendor's split sale (#1968's `StageVendorSell`) but
  lists nothing until the part's stack shows, so a split that fails later never leaves the whole stack to be sold.

**Texts:**
- **Total:** "Selling %d %s worth %hsp", summing the vendor's buy price, floor(buyRate x value x stack + 0.1), at
  least 1 (0 for an item it will not take; trade notes at 1.0).
- **Purse:** "You have %hsp".

**Buttons:**
- **Sell Item** sells the selected line; it refuses "Cannot sell container that isn't empty" and "Cannot sell part of
  a stack".
- **Sell All** sends the whole list, with no confirmation.
- **Clear Item** and **Clear List** take items off the list.
- A double-click on a line or the item leaving the player also takes it off.
- Starting a drag from Selling silently removes that line while the item picture follows the pointer. The
  item stays owned and the purse stays fixed. Dropping onto the vendor, empty ground, Inventory or Selling
  still leaves the line removed. Escape during the drag leaves it removed too (#7240).

**Ghosting:** as on the Buying page.

## The transaction

- **Sending:**
  - Buying sends `CM_Vendor::Event_Buy` (`0x6AB050`) with the vendor, the lines and the currency.
  - Selling sends `Event_Sell` (`0x6AAF60`).
- **Lists:** they empty at once; the server answers with a new vendor info, which runs `OpenVendor` for the same
  vendor (the stock refreshes and buy lines no longer in stock go).
- **Dialogs:** only closing asks.

## Not traced

- The tab buttons' selected state (the tab template's states `0x0B` and `0x0C`).
- The int quality 5 listener.
- The range handler's distance.
