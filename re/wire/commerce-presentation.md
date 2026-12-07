# Retail commerce presentation

On the retail backend, Vendor and Trade default to the core projection.
Select `ac.DomainSource.Vendor bridge` or `ac.DomainSource.Trade bridge` for
the retail snapshot. The corresponding launch flags are
`-MattekarVendorSource=bridge` and `-MattekarTradeSource=bridge`.
`ac.DomainSources` reports the selected source and its availability.

## Vendor

The core projects VendorInfo stock and recently sold rows. The owned item
graph supplies sell candidates and currency, including coin changes after
an alternate-currency VendorInfo reply. The
[vendor rules](native-vendor-trade-actions.md#vendor) supply prices and
individual refusal reasons. The bridge supplies display order for matched
rows, inventory slot ordinals for matched sell candidates, and formatted
names and metadata presence bits. The local window close and range exit come
from the retail snapshot.

For currency, count the currently owned stacks of the vendor's alternate WCID,
or Pyreals (273) when the wire WCID is zero. Include items in owned bags and
exclude items whose ownership chain no longer reaches the player. VendorInfo's
currency count describes the balance at that reply; item updates can arrive
after it. Reusing that count after a purchase leaves native one purchase behind.
The live Panhsj control consumed one of two A'nekshay Tokens and stock's window
immediately displayed one; the native projection must follow the same inventory
change without waiting for another VendorInfo.

## Trade

The core projects the partner, initiator, ordered offer lists and acceptance
from the [trade events](native-vendor-trade-actions.md#secure-trade).
The bridge supplies the request result and the session generation used by
the retail action mailbox.

## Item display names

The singular form from `ACCWeenieObject::GetObjectName(0, 0)` uses the name and
material from the item's public description. With a recognized material, the
client removes case-sensitive occurrences of that material's name from the base
name. If it removed any, it trims whitespace at both ends of the remaining
name. It then prepends the material and a space. For example, `Aquamarine`
and `Foolproof` produce `Aquamarine Foolproof`.

The native projection uses the shared English material names for the pack,
external container, vendor stock and sell rows, trade offers, and selection.
Zero and unrecognized material IDs retain the base name. The original wire
name remains available in `PublicWeenieDesc`.

## Availability and actions

The reader samples the bridge generations before draining the message ring.
The retail tap records each reply before the retail client handles it, so a
projection can use the reply together with its corresponding retail
generation. Both domains keep sending through their retail action mailboxes.
A missing login description, ring loss, or an unavailable projection uses the
bridge snapshot until the core can publish for the current session.
A bridge write in progress leaves the current window state in place until a
coherent update arrives.
