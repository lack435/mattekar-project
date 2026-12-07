# Decal vendor buy-list actions

The installed Decal 2.9.8.3 Core interop exposes three `IACHooks` methods.

| COM method | Parameters |
|---|---|
| `VendorBuyListAdd` | `LONG lID`, `LONG lAmount` |
| `VendorBuyListClear` | none |
| `VendorBuyAll` | none |

The installed Adapter names the first two wrappers `VendorAddBuyList(templateId,
count)` and `VendorClearBuyList()`. Its documentation describes the input ID
as the GUID of the merchant's template or item, and the quantity as the
number of items to add. It requires an open vendor window. `VendorBuyAll()`
uses the current buy list and requires sufficient currency and pack space.

## Stock observations

All three methods return `S_FALSE` with the vendor closed. A closed call
sends no Buy request. An Add with an open vendor resolves the item by its
IID in the current stock. Unknown IDs return `S_FALSE`. Passing the Apple
weenie class ID (258) in place of its current stock IID also returned
`S_FALSE`.

An accepted Add returns `S_OK` and sends no game action. A zero amount on an
empty list staged one item. A repeated IID changes the amount on its existing
list entry. For example, adding two apples, one bread, and three more apples
produced one entry of five apples followed by the bread entry. A negative
amount reduces the existing quantity, so adding four apples and then adding
minus two produced a two-apple entry. Stock also included a nonpositive row
in a request when there was no existing line to reduce.

Clear with an open vendor returns `S_OK` and empties the buy list locally.
BuyAll with an open vendor returned `S_OK` on the populated list and on the
empty list. It sent one Buy request and cleared the list on submission. An
immediate repeat, a submit after Clear, and an initial empty submit all
sent a request with zero rows. In the generated stock control, both populated
and empty requests on the open pyreal vendor received VendorInfo for the
submitted vendor and a successful UseDone. Switching to another vendor
discarded the staged list and targeted the new vendor on the next submit.
Reopening the same vendor sent a fresh VendorInfo and preserved its staged
list. Teleporting away closed the vendor, and a subsequent BuyAll returned
`S_FALSE`.

The server transaction is the [Buy GameAction](inventory-events.md#outbound-types)
`0x005F`. It carries the current vendor ID, a counted ItemProfile list and a
currency data ID. The observed rows carried the stock IID and the signed
amount, without an item description. The pyreal merchant used currency data
ID zero. The existing [vendor UI observations](ui-vendor.md#buying) document
the local affordability and capacity checks.

## Native contract

The action request hands the hook off to the native client, which owns the
open vendor and submits through its normal vendor transaction path. The
current vendor's SDK buy list can send an empty order and follows the ordinary
Buy response path. Add uses the current stock IID, a default of one for zero,
and a signed delta for an existing line. Native deliberately refuses an Add
that would create a nonpositive line or make an existing line nonpositive.
It returns `S_FALSE` and leaves the existing list intact. Every submitted row
must pass the ordinary native order validation, including its positive-quantity
rule.

Action v16 appends `VendorBuyListAdd` (26), `VendorBuyListClear` (27), and
`VendorBuyAll` (28). Add carries the stock IID in `First` and the signed
32-bit amount in `Second`. All other argument words are zero. Clear and All
carry no arguments. The request, reply, and message-ring layouts are unchanged.

The native list belongs to the current vendor acquisition. Both first-party
views and SDK callers share it. The UI sets absolute quantities, while SDK
Add applies a signed delta to the same row. A same-merchant refresh preserves
entries still offered and removes entries that left the stock.

First-party orders bind the stage revision and remove submitted rows on
success. An edit made after send survives the earlier receipt. SDK BuyAll
still clears on queue admission, including an empty submit. A combined
first-party sell and buy waits for the sale's refreshed quotes and checks
that the approved buy IDs and quantities still match. This projection is
in-process and adds no protocol fields.

Buy Now uses the existing row if the item is staged. If it creates a
temporary row and fails, it removes only the exact revision of
that row in the same merchant acquisition. Unrelated edits do not prevent
the cleanup, and a newer edit to that item survives.

A buy order carries the profile's currency data ID, including zero for
pyreals. Quote validation recognizes the default pyreal currency in that wire
form and in the UI's explicit currency representation. Alternate-currency
orders match the active offer's currency.
