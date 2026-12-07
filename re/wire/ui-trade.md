# UI secure trade

How the 2015 client's secure trade window (`gmSecureTradeUI`, layout `classic_securetrade` `0x2100000D`) works. In the
floating environment panel it is the page `0x1000005F` (panel id `0x14`; [ui-env-panel.md](ui-env-panel.md)), with
the same child ids. The trade's wire messages and the bridge's session are in [re/offsets/trade.md](../offsets/trade.md).
VAs are from the disassembly; text is the client's own strings.

## Elements

| Element | What |
|---|---|
| `0x1000007E` | the partner's name |
| `0x1000007F` | the partner's acceptance indicator: state 6 (`0x06004CBA`) accepted, `0x0D` (`0x06004CB9`) not |
| `0x10000080`, `0x10000087` | the partner's and your totals |
| `0x10000081`, `0x10000088` | the partner's and your item strips |
| `0x10000085` | "You" (the layout's own text) |
| `0x10000086` | the Trade button, a toggle: 1 not accepted (`0x06004CBC`), 6 accepted (`0x06004CBD`), `0x0D` ghosted (`0x06004CBB`) |
| `0x1000008A` | Clear All |
| `0x1000008B` | the close button |

## Opening

**Starting a trade:**
- Using another player (`ClientTradeSystem::AttemptToOpenTradeNegotiations`, `0x56EC90`) asks the server to open one.
  Out of peace mode it says "You need to be in peace mode to trade." instead.
- Dropping one of your items on a player opens the trade and adds the item once it opens (`AttemptToTradeItem`,
  `0x56ED30`). With another trade open it says "You are already trading with someone else."

**When the server registers it** (`RegisterTrade`, window notice at `0x4CB1B0`):
- the page shows, and the partner's name fills in;
- a range handler watches the partner at 5.0;
- both lists start empty, both totals read "Total Items: 0", the indicator is at `0x0D` and the Trade button ghosted.

## The lists

**Your list:**
- Items go on only by a drop on your strip (`HandleDropRelease`, `0x4CBA00`); a drop elsewhere on the page does
  nothing. While dragging, the slot shows accept (`0x10000040`) or refuse (`0x10000041`): the item must be one you
  carry and not already listed.
- A dropped item you do not carry: "You can only trade items you are carrying".
- A pack with items adds its contents ("Trading contents of %s"), not the pack.
- Part of a stack is split off first ("Splitting the %s before trading them"; "Cannot split the stack to trade it").
- Each item is marked in trade and sent with `AddToTrade` (`0x4CB370`).

In a live stock trade, dropping 7 of 250 arrows from the main pack inserted the new stack in the first pack slot
and offered only that stack. Hosted Original View uses the toolbar quantity for a single pack stack dropped on the
sender's strip. Native retains the unambiguous placement by request at the source stack acknowledgement, then
waits for the exact fragment's inventory description. On the retail-backed hosted surface players split the stack in Inventory
first. A wielded stack or the contents of a dragged pack stay whole. Clearing or closing the trade discards the
pending offer even if the split has reached the server.

**The partner's list** fills from the server's `AddToTrade` for the partner's side.

**Removing items:** there is no taking back one item; Clear All empties both lists.

**Totals** (`0x4CA4C0`, `0x4CA560`): "Total Items: N", each list's count.

## Accepting

**The Trade button toggles:**
- On (state 6), it accepts the trade as it stands (`AcceptTheTrade`, `0x4CA600`). When the client's own counts do not
  match the lists, it sends an empty acceptance, which the server takes as out of sync.
- Off (state 1), it takes the acceptance back (`DeclineTheTrade`, `0x4CA680`).

**The server's answer** sets your button and the partner's indicator: 6 when accepted, 1 / `0x0D` when declined.

**What resets acceptance:** any item added to or removed from either list sets your button back to 1 and the
indicator to `0x0D`; Clear All resets everything.

**Ghosting** (`UpdateTradeButtonState`, `0x4CA2F0`): the Trade button is ghosted while both lists are empty.

## Clear All and closing

- **Clear All** asks the server to reset the trade; the server's reset empties both lists, clears both acceptances and
  updates the totals (`Reset`, `0x4CACF0`). The server's `ClearTradeAcceptance` runs the same reset.
- **The close button** hides the page; hiding it ends the trade (`CloseTradeNegotiations`) and resets.
- **The partner leaving the range** ends the trade and resets; the page stays open.
- **The server's `CloseTrade`:** "The trade has been cancelled." in screen text (type `0x1A`), the lists reset
  and the name blanks; the page stays. Observed live when a peer closed the page and on a range exit.

## Completion

The window has no completion text of its own. The server sends a bare WeenieError `0x529`, which retail displays as
"Trade Complete!" in screen text (type `0x1A`). The server's reset empties the lists and the page stays open.
The bare TradeClosed notification (`0x451`) prints no line. The separate CloseTrade event owns the trade state and
its cancellation text. Both notification outcomes were checked through the stock communication handler `0x572760`.

## Not traced

- The flag that gates `Reset` (bit `0x20000` of `+0x554`, probably "initialized").
- The default button state before the first reset.
