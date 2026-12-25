# Decal TradeAdd

The public `IACHooks.TradeAdd(long)` is a raw whole-item trade request. It is
distinct from dragging a selected quantity into the first-party trade window.
The server remains authoritative over offers and ownership.

## Stock observations

A typed SDK observer ran on a generated primary and a separate generated
partner, hidden sim-only. The fixtures were a fresh six-Apple stack and an
empty Sack. No TradeAccept call was made; the trade was reset and cancelled,
and both items remained rooted under the primary.

- Before opening a trade, TradeAdd returned S_OK and sent F7B1/0x1F8 with the
  original Apple IID and slot zero. No trade registration or offer echo
  followed that closed request.
- Ordinary use of the exact nearby partner opened the trade. RegisterTrade
  named the exact primary and partner.
- With two of six Apples selected, TradeAdd again returned S_OK and sent
  the original Apple IID at slot zero. It sent no split. The source count
  stayed six and the server echoed that original IID on the self side.
- Repeating TradeAdd on that already-offered IID returned S_OK and sent
  another identical request. The server sent another self-side AddToTrade
  echo, rather than a failure in this control.
- After reset, adding the unselected Apple and then the Sack sent each
  original IID with slot zero, including the second distinct item. Both
  requests received the matching self-side echoes.
- TradeEnd sent CloseTradeNegotiations and the server confirmed CloseTrade.

The private typed observer, calls and captures are retained locally under
`out/decal-trade-add/` in the measuring checkout. Unknown objects, foreign ownership and
nonempty-container behavior were not qualified by this control.

## Trade answers

`IWorldEvents` reports what the server says about an open trade (#9569). The
host raises each one from its game event, before the message reaches plugins:

| Game event | Dispatch id | Event |
| --- | --- | --- |
| 0x0202 AcceptTrade | 9 | `AcceptTrade(trader)` |
| 0x0203 DeclineTrade | 10 | `DeclineTrade(trader)` |
| 0x0205 ResetTrade | 11 | `ResetTrade(trader)` |
| 0x0207 TradeFailure | 12 | `FailToAddTradeItem(item, reason)` |
| 0x0208 ClearTradeAcceptance | 13 | `FailToCompleteTrade()` |

Message order in a stock session with Mag-Tools' Auto Trade Accept on:

- The partner's AcceptTrade arrives, Mag-Tools sends one accept, the server
  echoes AcceptTrade for the player, and the completed trade is a ResetTrade.
- An item added after an accept brings AddToTrade alone, with no clear message.
  The server drops the earlier accept: completion waits for a fresh one.
- A completion the server refuses (an overburdened receiver) is both
  AcceptTrade events, then ClearTradeAcceptance. Mag-Tools does not accept again.

The native client did the same in all three cases, for an add from either side.

## Native route

Action protocol v17 appends TradeAdd (29) after v16's buy-list actions. First
carries the item IID; Second, Third, ConfirmationRecord, Quantity and AutoStack
are zero. The 48-byte request layout is unchanged. Rebuild matching host and
editor after syncing the version bump.

The host submits the item directly, without consulting or resetting the
selected stack count. The native transport thread validates a known owned
item and uses the ordinary trade encoder and shared game-action sequence.
It sends AddToTrade at slot zero. Closed and duplicate requests retain the
measured raw behavior; they do not create local offer or ownership state.
Server events populate the ordinary trade reducer and visible offer lists.
Repeated add echoes keep one offer row and clear both acceptance flags, as
other add echoes do.
There is no pending acknowledgement for this raw SDK request, since a closed
request may receive none. The SDK result acknowledges local request dispatch,
not a completed trade or server acceptance.

The native session retains its conservative rejection of unknown, foreign
or nonempty-container sources, and respects an already busy or failed trade
operation. The host uses the existing retail-request normalization for Busy
and Refused; malformed requests and transport failures retain their errors.
These unqualified source cases are not claimed as measured retail parity.

The ordinary player trade planner keeps its existing open-trade, duplicate,
capacity and append-slot checks. Its partial drag still splits first, as
described in [the secure-trade UI contract](ui-trade.md).
