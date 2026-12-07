# Vendor session, pricing, and transactions

Module-relative RVAs in the 2015 `acclient.exe`, used by
`bridge/src/vendor_capture.cpp` (ADR 0017).

## Session callbacks and helpers

| Client path | RVA | Role |
|---|---:|---|
| `RecvNoticeOpenVendor` | `0x0C62E0` | Receives vendor IID, profile, stock list, and shop mode |
| `OpenVendor` | `0x0C5790` | Commits the retail vendor UI and materializes stock objects |
| `gmVendorUI::CloseVendor` | `0x0C3C10` | `thiscall(self, bool updating)`: resets the shop state before a new `VendorInfo` is applied. Its only caller is `OpenVendor` (`CloseVendor(prev == new)` while a session is open), so every refresh passes through it; it is not the player's close |
| `RecvNoticeCloseVendor` | `0x0C0F40` | The receiver (ECX `vendor_ui + 0x5F8`) of retail's own CloseVendor notice (`CM_Vendor::SendNotice_CloseVendor` `0x2AB1D0`); a non-forced close hides the vendor UI (`SetVisible(false)`). Not a server message: the protocol has no vendor close |
| `OnObjectRangeExit` | `0x0C0F70` | Closes the matching vendor after range loss (`thiscall(self, iid)`) |
| `gmVendorUI::UpdateDragOver` | `0x0C1030` | Main-thread vendor UI callback; the bridge refreshes its cached vendor UI pointer here |
| `gmVendorUI::SendShopEvent` | `0x0C0EA0` | `thiscall(self, vendor_iid, PackableList<ItemProfile>*, currency_wcid, shop_event)`; `shop_event` 0 = buy, 1 = sell |
| `VendorProfile::InqAcceptability` | `0x1D2A90` | Returns the retail acceptance result for an owned item |
| `VendorSellPrice` | `0x1D2B00` | `int thiscall(profile, PublicWeenieDesc*, amount)`: exact player-pays price |
| `ShopSystem::BuyPrice` | `0x2B7060` | Exact vendor-pays price for an owned item |

The open-notice arguments are:

```
thiscall(self, vendor_iid, VendorProfile*, VendorItemList*, shop_mode)
```

## Stock list

The list header has its vtable at `+0x00`, first node at `+0x04`, tail at `+0x08`,
and count at `+0x0C`. Each 24-byte node is an `ItemProfile` (vtable, amount at
`+0x04`, item IID at `+0x08`, packet-owned `PublicWeenieDesc*` at `+0x0C`) followed
by next at `+0x10` and previous at `+0x14`. An amount of `-1` is unlimited base
stock. A finite amount at a normal-currency vendor is temporary shared Recently
Sold stock; finite alternate-currency stock is ordinary stock.

The packet descriptor does not survive the open callback: compute or copy exact
prices (`VendorSellPrice(profile, descriptor, quantity)`) before the original
receiver releases it.

Protocol v101 also publishes the materialized stock item's unrounded unit value
(`base_value / max(stack_size, 1)`). Purchase quotes use the retail
`ShopSystem::SellPrice` rule (RVA `0x2B70C0`): multiply the float32 vendor sell rate
by unit value and requested quantity, subtract 0.1, then ceil, with a minimum of 1.
Item type `0x00040000` uses `1.15f` instead of the vendor rate. Quotes outside the
positive signed-32-bit price range are refused. This is presentation and dispatch
validation; the client and server still perform the transaction.

## Vendor UI fields

| Offset | Meaning |
|---:|---|
| `notice_self + 0x10` | Committed vendor IID (visible to the notice receiver) |
| `vendor_ui + 0x608` | Vendor IID |
| `vendor_ui + 0x60C` | `VendorProfile*` |
| `vendor_ui + 0x640` | Available Pyreal currency |
| `vendor_ui + 0x644` | Last alternate-currency sale total |

A snapshot is accepted only after the original open path returns and the
committed IID matches the incoming IID. For alternate currency, available
currency is `profile trade number (+0x20) - last sale (+0x644)`, floored at zero.

## Vendor profile

| Offset | Type | Meaning |
|---|---|---|
| `+0x04` | `uint32` | Accepted item-type mask |
| `+0x08` | `int32` | Minimum accepted value |
| `+0x0C` | `int32` | Maximum accepted value |
| `+0x10` | `uint32` | Accepts magical items |
| `+0x14` | `float` | Vendor-buy multiplier, applied when the player sells |
| `+0x18` | `float` | Vendor-sell multiplier, applied when the player buys |
| `+0x1C` | `uint32` | Alternate currency WCID; zero means Pyreal (WCID 273) |
| `+0x20` | `uint32` | Alternate-currency trade number |
| `+0x24` | string | Alternate currency name |

- Owned-item type, retained, and value acceptance is evaluated by the retail helper
  against the `PublicWeenieDesc` embedded at `ACCWeenieObject + 0x98`; the bridge
  maps its result to explicit rejection flags. That helper does not inspect the
  profile magic field, so the bridge applies the remaining rule directly: when
  `accepts_magic` is false, an owned item carrying `UI_EFFECT_MAGICAL` is rejected.
  Readers reject any contradictory accepted snapshot.
- The static buy-price helper takes unit value, item type, the vendor-buy
  multiplier, and quantity. Retail overrides the multiplier to 1.0 for item type
  `0x00040000`; call the helper rather than duplicating its floating-point rounding.

## Transactions

The bridge builds a `PackableList<ItemProfile>` on its own heap (list vtable RVA
`0x3B6110`, `ItemProfile` vtable RVA `0x3E9A34`, `pwd` null, quantity <= 5000 per
line), re-checks that `vendor_ui` still holds the requested vendor IID and a
profile, and calls `SendShopEvent`. For an alternate-currency buy it first writes
the order total to `vendor_ui + 0x644`. The client-owned sender does the packing,
request tracking, and busy-state publication.
`re/tools/frida/vendor_transaction_probe.js` exercises the same seam from
`UpdateDragOver`.

How the answer comes back (live-traced 2026-09-28, #1855). `SendShopEvent` records the
request with `ACCWeenieObject::RecordRequest(vendor_iid, 10)` (RVA `0x18D050`; pending iid
global RVA `0x471ED4`, kind `0x471ED0`) and bumps the UI busy count. A carried-out buy or
sell is answered by a fresh `VendorInfo` (ACE `ApproachVendor`, a new bridge session);
`gmVendorUI::OpenVendor` then calls `RecordResponse(vendor_iid)` (RVA `0x18D8E0`), which
clears the pending request. A sale's coins arrive after that `VendorInfo`, a purchase's
charge before it; `UseDone` ends the reply. A refusal is an `InventoryServerSaveFailed`
(0x00A0, ACE names the player) and a `UseDone`, with no `VendorInfo`: the client's
`UIQueueManager::ProcessNetBlobData` substitutes the pending request's iid for the message's
object whenever one is pending, so `ACCWeenieObject::ServerSaysAttemptFailed` (RVA
`0x18F910`) and the notice `CPlayerSystem::RecvNotice_ServerSaysAttemptFailed` (the bridge's
hook, RVA `0x15F1B0`) name the vendor. That notice's only sender is the 0x00A0 dispatch.
A sell list is of whole items (`gmVendorUI::RecordContents` records each item's whole
stack), and ACE takes and pays for the whole item whatever amount a line names; ACE prices
a stack as a whole (a stack sold pays retail's `total_price` for it; five darts bought cost
13, not 5 x 3). ACE refuses items it will not buy (Academy gear, some arrows) with a
"The <item> is unsellable." transient string that retail's acceptability check cannot see.
Retail's check (`VendorProfile::InqAcceptability`, RVA `0x1D2A90`) reads only the item type,
the retained bit, the per-item value and the vendor's min/max; ACE's `VerifySellItems` also
refuses an item whose `IsSellable` (STypeBool 69) is false, a container that holds anything,
and an item in an open trade. `IsSellable` is an appraisal property (absent means true), so the
bridge's acceptance flags cannot carry it; the UE inventory model lays it, and the non-empty
pack rule, over the bridge's flags (#2445). `IsSellable` is the weenie's, so an appraisal of any
item of a WCID (the vendor's own stock included) refuses that WCID's unappraised items, and while a
vendor is open the background appraisal takes the accepted sell candidates first (#2552; live:
Arrow WCID 300 is `IsSellable = False` on ACE, Throwing Dart WCID 316 unset; both are Renald's
unlimited stock, so stocking is not the rule). An item is still offered while neither its own
appraisal nor one of another item of its WCID has refused it; the server's refusal of such an item
is reported after the sale.

## Closing a session

Every retail close ends in `UIElement::SetVisible(vendor_ui, false)` (`0x062390`, vtable slot
`+0x18`). When that changes the UI's effective visibility, `UpdateForParentVisibilityChange`
(`0x064090`) calls `gmVendorUI::OnVisibilityChanged(false)` (`0x0C4410`, slot `+0x130`), the
real teardown. It runs only when bit 17 of `vendor_ui + 0x554` is set, and then: closes the
three sub-UIs (`+0x634`, `+0x63C`, `+0x638`); unregisters the range handler; calls
`ResetShopState(false)` (`0x0C32C0`: drops the vendor's stock objects, flushes the buy and sell
lists, deletes the profile and item list, zeroes `+0x608`); calls
`ClientUISystem::CloseVendor(false)`; unregisters notice `0x4DD264`; and closes the close
confirmation dialog (global `0x440534`) if one is open.

| Client path | RVA | Role |
|---|---:|---|
| `ClientUISystem::GetUISystem` | `0x164D30` | `cdecl`, `mov eax, [0x871354]; ret` |
| `ClientUISystem::CloseVendor` | `0x164E10` | `thiscall(ui_system, bool updating)`, `ret 4`. If `ui_system + 0x20` (the open vendor IID) is set: a non-forced close zeroes it, then `CM_Vendor::SendNotice_CloseVendor(updating)` fans out to `RecvNoticeCloseVendor`. Retail's system-level close (a ground container opening, `CleanUpGameUI`) |
| `gmVendorUI::HandleButtonClicks` | `0x0C5CC0` | The retail close button: hides the UI when nothing is staged, else opens a confirmation dialog whose Yes sends the notice |
| `gmVendorUI::OnObjectRangeExit` | `0x0C0F70` | Walking away: ECX `vendor_ui + 0x600`, compares `+8` (the vendor IID) and hides the UI |

Nothing reaches the server: `CM_Vendor` has only Buy (`0x5F`) and Sell (`0x60`). ACE keeps the
player's vendor until they walk out of its use radius, and a new `VendorInfo` follows every buy,
sell or talk.

The bridge's `VENDOR_CLOSE` (protocol v100, `AcBridge_CloseVendorSession` in
`bridge/src/vendor_capture.cpp`) calls `ClientUISystem::CloseVendor(GetUISystem(), false)` from
the main-thread tick and checks that `ui_system + 0x20` and `vendor_ui + 0x608` read zero after.
Live-verified 2026-09-27 in the `sim_only` render mode by `re/tools/frida/vendor_close_probe.js`
(driver `ac_vendor_close_probe.py`), on the Holtburg blacksmith: with a vendor open,
`IsVisible(vendor_ui)` (`0x0603A0`) is 1 and `+0x554` reads `0x00020000` (bit 17 set), so the
teardown runs without a rendered frame. One call from `ClientUISystem::UseTime` (`0x165F90`, the
probe's main-thread seam; `EndScene` does not fire in `sim_only`) left the IID fields, profile and
item list zero and the UI hidden; the capture read closed, the session unchanged, and the next
talk opened the next session. With no vendor open the call does nothing. A walk away (or a
teleport) runs the same chain from `OnObjectRangeExit`: `SetVisible(false)` ->
`OnVisibilityChanged(false)` -> `ResetShopState(false)` -> `ClientUISystem::CloseVendor(false)`
-> the notice -> a re-entrant `SetVisible(false)` that changes nothing.
