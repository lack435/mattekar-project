# Decal vendor sell-list requests

The public `IACHooks.VendorSellListAdd`, `VendorSellListClear` and
`VendorSellAll` operate on the current vendor's staged sell list. The native
session owns the list and constructs game messages through its normal vendor
and inventory authority.

## Stock observations

An ordinary typed SDK control ran on a generated character at an admin-staged
Suriya the Grocer (WCID 404), hidden sim-only, using fresh Apples (258) and an
empty Sack (166). All qualified open-vendor calls returned S_OK.

- Adding a selected quantity of two from six Apples immediately sent
  SplitToContainer (F7B1/0x55), to the player's pack at slot zero. The source
  became four; the new two-item stack was selected and staged. No local item
  ownership change preceded the server's split result.
- Adding the now-unselected source staged its whole remaining four. SellAll
  sent one F7B1/0x60 order with the split stack (two) followed by the source
  stack (four). A partial sale is a whole-item sale after splitting, not a
  partial quantity attached to the source's sale row.
- An empty Sack has no public stack-count key and contributes one. Adding
  that same whole item twice produced a single sell row.
- Clear removed the staged Sack. Submitting the cleared list did not sell it.
- Empty and repeated SellAll still emitted 0x60 with the merchant and a zero
  row count. Nonempty sales received refreshed VendorInfo; the captured empty
  orders did not. The SDK returned immediately rather than waiting for that
  refresh.
- After nonempty sales the public object Container values named the merchant,
  confirming the server's transfer of the fresh fixture items.

The source, ordered typed calls and outgoing messages remain private at
`AC/Reports/6926/20261204-stock/` on the LAN share. This read did not qualify
closed/invalid sell HRESULTs or immediate calls racing an unfinished split.

## Native route

Action protocol v15 appends VendorSellListAdd (23), VendorSellListClear (24)
and VendorSellAll (25). The 48-byte request layout is unchanged. Add carries
the item in First and the selected quantity in Quantity; the other argument
words are zero. For an unselected source the host uses its whole public stack
count, defaulting to one. Clear/All use zero argument words. Both native host
and editor must be rebuilt after the action version changes.

The native worker keeps insertion-ordered unique staged item IDs and quantities for the
current vendor generation. A merchant switch, close or character reset clears
the list and any pending automatic staging. A same-merchant refresh preserves
it. Clear does not undo a split that has already reached the server.

A partial Add uses the ordinary inventory split planner. Only the uniquely
correlated new stack from that split is eligible for automatic staging. Failed,
ambiguous, stale or cleared splits never select another owned item for sale.
Whole-stack staging and submit use current server-confirmed ownership, count,
acceptance and prices. A changed stack count refuses the old staged row rather
than silently selling a larger quantity. Nonempty submit retains the ordinary vendor completion
path; no ownership is written optimistically.

The internal vendor command's `bAllowEmptyOrder` defaults false. SDK submit
opts in, permitting a zero-row, zero-quote order at the same valid current
merchant. The wire codec permits the grammatical empty Buy/Sell envelopes;
nonempty rows retain their validation. After successfully sending an allowed
empty sell order the native inventory reservation completes immediately, since
there are no item changes or VendorInfo reply to await. This early completion
is sell-only: stock empty buys do receive VendorInfo and UseDone and retain
their ordinary completion path. UI callers retain their existing empty-stage
guard and default policy. The same allowance flag is available to the
separately measured SDK buy-list route.

Native Refused maps to S_FALSE for vendor methods, while Busy follows the
existing retail-request S_OK convention. Malformed requests and transport
failures retain their errors. Closed/invalid sell results remain an explicitly
unqualified stock boundary, rather than a claimed parity observation.

## Presentation boundary

Native Original View and Remastered show and edit the same worker-owned
stage as the SDK. The UI decorates the staged IDs and exact quantities with
its current inventory and merchant quotes. Its partial sale uses the same
split correlation as SDK Add, with the UI's ordinary destination slot.
Either surface can clear pending staging while the split itself completes.

First-party confirmation and submission bind the merchant acquisition and
stage revision. A sale consumes the submitted rows when it completes. A failed
sale leaves unsold rows, and an edited or re-created row survives an earlier
order's receipt. SDK SellAll retains its clear-on-admission behavior. The
retail-backed client continues to own its own lists.
