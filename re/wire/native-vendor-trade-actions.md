# Native vendor and trade requests

The [inventory wire layouts](inventory-events.md) describe VendorInfo,
ItemProfile, and the secure trade actions. Prices, ownership, and completed
transfers come from the server. The native route checks a quote or offer
against its current world state before encoding a request.

## Vendor

The vendor uses the profile from VendorInfo. A buy uses the vendor's sell
price and a sale uses its buy price. VendorProfile::InqAcceptability
(`0x5D2A90`) checks the item type mask, the retained flag, and the
per-unit value against the vendor's minimum and maximum. A stack's
per-unit value is integer division by its current stack size. Vendors
that exclude magical items check the magical appearance effect.

ShopSystem's buy price (`0x6B7060`) floors the value, multiplier and
quantity product after adding 0.1. The sell price (`0x6B70C0`) takes its
ceiling after subtracting 0.1. A zero quote becomes one. A coin item type
(`0x40000`) uses 1.0 when the merchant buys or 1.15f when the merchant
sells. The native route refuses an out-of-range quote.

BuySingleItem and SellSingleItem also test available currency, pack space
or that a container is empty. A sale passes whole stacks from the sell
list. Retail's vendor acceptability check uses the item description
and accepts qualifying worn items. The vendor window asks for confirmation
on a worn sale. ItemProfile requests use tag zero. A buy includes the alternate currency
id or the pyreal class (`0x111`). A retail purchase on ACE confirmed `0x111`
in the final word. A retail one-item resale sent the iid with amount one.
ACE sent a move to the vendor, VendorInfo, a payment move, and UseDone.
Closing the vendor locally sends no game action. ViewContents describes
the named container and leaves the vendor session active.

## Secure trade

AttemptToOpenTradeNegotiations (`0x56EC90`) requires peace mode and a
target id. Using another resolved player enters the secure trade path.
Native world use and the selected-object Use binding identify that player
from the native world state and submit the same open request as the Trade
button. The ordinary inventory Use path still handles non-player targets.
Trade_Register (`0x5BB030`) retains the partner and server stamp and
sets the trade record status to two. The initiator word is true for the
initiating player. CloseTrade ends that registration.

The offer lists follow the order of AddToTrade, with the server's slot
used as an insertion index (`0x5BB2F0`, `0x5BB240`). The ContentProfile
in this list has the object id and zero container properties; the slot
is the list position. A client cannot add the same object on either side
again. Only an owned item can be offered, and a pack offered as an item
must be empty. A remove reindexes the rest.
Reset clears the offer lists. Acceptance changes and closure come from
the server.

AcceptTheTrade checks that both offer lists fit the visible trade panel
before sending. AcceptTrade (`0x56E7A0`) sets the sender's acceptance
word to one in its request. The native route uses the server registration
stamp, both ordered lists, the initiator word, and the last confirmed
partner acceptance. The request acknowledges the offer as it stands.

The native client waits for RegisterTrade, the matching self-side
AddToTrade, local acceptance or decline, ResetTrade, or CloseTrade
before completing the corresponding request. A partner update alone
does not confirm the local action. ACE sends TradeFailure with the item
id and reason when it rejects an add. Both acceptance flags clear on
AddToTrade and TradeFailure, as in retail's trade window. See the
[retail trade notes](../offsets/trade.md#server-events-game-events-cm_tradedispatchui_recv_).
If a reply times out while a trade is open, the native client requires
a confirmed close before it can act on another offer.

After a capacity refusal, ACE sends ClearTradeAcceptance (0x0208) and clears
both server-side lists. The trade stays registered. Clear both local lists
too, so the players can offer the same items again after making room. An
empty offer cannot be accepted. The native trade footer shows completion
when it receives the server's TradeComplete notice (WeenieError 0x529).
