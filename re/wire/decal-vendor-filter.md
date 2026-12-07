# Public Decal vendor reads

`IWorld.get_Vendor` returns a nonnull `IVendor` with `S_OK`, including before a
merchant is opened. The initial getters return zero and `Next` returns `S_FALSE`
with a null item and `VARIANT_FALSE`.

After a valid [VendorInfo](inventory-events.md#vendorprofile), the public fields
map as follows:

| Public getter | Accepted profile value |
|---|---|
| MerchantID | vendor IID, represented as signed `long` |
| BuyCategories | item type mask |
| BuyValue | maximum item value |
| BuyRate | buy price multiplier |
| SellRate | sell price multiplier |
| Count | number of described stock objects matching the active predicates |
| Quantity | sum of the matching objects' public stack contributions |

`Quantity` traverses the matching objects from the start and preserves the
caller's cursor. The installed DecalFilters.dll 2.9.8.3 implementation at RVA
`0x807E0` reads `Longs(keyStackMax, 0)` on each match. A maximum of at most
one contributes one item. For a maximum greater than one, the contribution
is `Longs(keyStackCount, 1)`. A missing count defaults to one, and an explicit
zero contributes zero. These are properties of the exposed stock object. The
profile's offered amount, including its unlimited sentinel, is independent of
the quantity calculation. The same per-object rule applies to the
[world iterator](decal-world-iterator.md#measured-stock-contract).

`Next` returns `S_OK`, a referenced world object and `VARIANT_TRUE` for an entry.
At the end it returns `S_FALSE`, null and `VARIANT_FALSE`. `Reset` restarts the
cursor. `GetByID` returns `S_OK` with the referenced matching item, or null for an
absent IID. `_NewEnum` is available even on the empty collection.

## Enumeration order

Stock `Next` and `_NewEnum` enumerate the same item IDs in the same order.
Both follow the order of a bucketed collection populated from the wire items.
The host reproduces that order for the described items in each accepted profile.

1. Start an empty list with eight buckets. Hash each IID's four little-endian
   bytes using 32-bit FNV-1a. Start with 2166136261, xor each byte and multiply
   by 16777619 with unsigned 32-bit wraparound. Mask with bucket count minus one.
2. Insert at the head of an occupied bucket. Append a new bucket group to the
   list when its first item is inserted.
3. After inserting an item that exceeds the bucket count, grow the table and
   reinsert the entire current list in its current order under the new mask.
   The tested growth steps are 8 to 64 and 64 to 512. The host follows the same
   container's doubling rule beyond 512, outside the measured range.

On stock, the rule predicts grocer, fletcher, armorer and mage inventories of
13, 39, 37 and 116 entries respectively. Reopening the same vendor after a
different merchant produces the same order for the same profile. Duplicate
names and weenie class IDs do not affect the order. The host retains wire order
for a profile that repeats an IID so lookup still returns its first occurrence.

The native host retains the latest accepted profile for the current character.
A replacement profile replaces its item list and restarts iteration; a session
reset clears the profile. A plugin may retain the vendor interface, an enumerator
or an individual item without depending on the lifetime of the world filter or
an earlier payload buffer. Enumerator and item references retain their snapshot.

Only modern public item descriptions are projected. Legacy/discarded descriptions
remain outside this measured slice. The profile's lifetime across a local
window close has not been measured separately; this slice does not infer a
close from frame changes or send any shop action.

## ApproachVendor notification

The installed Decal 2.9.8.3 public SDK exposes `IWorldEvents.ApproachVendor`
as DISPID 14 on IID `175F99F1-B937-47C5-846E-CACBB986AFD9`. Its dispatch has
one `VT_I4` argument containing the merchant IID, with all 32 bits preserved.
The managed Adapter's WorldFilter event reads the current vendor profile to
provide its `ApproachVendorEventArgs`.

For each decoded VendorInfo for the active character with a nonzero merchant
IID, publish the inventory and current hook identity, then notify the vendor
open helper before firing ApproachVendor. In the event handler, the merchant
IID, stock and prices must already be readable through `IWorld.Vendor` and
`IACHooks.VendorID`. A refresh for the same merchant carries a new profile and
fires after that profile is readable. A foreign character's event, a zero IID,
and a local vendor close do not report an approach.

UtilityBelt 0.2.7 builds its AutoVendor merchant cache in the Adapter's
ApproachVendor handler. The stock control opened Oneros in Shoushi and
purchased one Acid Emerald with the same generated actor and one-rule profile
that failed to find a merchant in Native. Showing the vendor panel and exposing
the vendor getters alone do not populate that cache. The callback only
announces the accepted profile. The existing native vendor session continues
to own all purchase and sale requests.

## Name filter

`IWorld.get_Vendor` creates an independent cursor over the current merchant
stock. `IVendor.ByName` copies the argument as a NUL-terminated UTF-16 string
and pushes a predicate that compares it case-sensitively against the full
public item name. Every stacked predicate must accept an item.
`Pop` removes the most recently added predicate and succeeds on an empty
stack. Neither call restarts the cursor. `Reset` rewinds the cursor while
retaining its predicates.

`Next` skips nonmatching rows in the stock order. `Count` counts matches
from the beginning without changing the caller's cursor. `GetByID` still
searches the merchant's stock regardless of the filter. The predicate stores
its own copy of the name. The native host returns `E_INVALIDARG` for a null
name and treats an empty name as an ordinary exact match.

The native enumerator uses a new, independently retained snapshot of the
matching items. Stock's `_NewEnum` forwards iteration to its vendor cursor.
The native host preserves its snapshot lifetime and uses the same filtered
order in both APIs. A new vendor profile rewinds retained native views and
keeps their own predicates.

Static reference: installed x86 DecalFilters.dll 2.9.8.3. The `IVendor`
vtable's ByName (slot 12, RVA `0x80540`) uses the string constructor at
`0x51DD0`, whose loop at `0x51E5D` stops at the first zero code unit. It then
pushes a predicate that compares the resulting name and the described name by
UTF-16 code unit and length (`0x4FD50`). Next (`0x801E0`) requires every
predicate to pass. Count (`0x80170`) saves and restores the source cursor,
and IWorld's vendor getter (`0x8A9B0`) creates a new vendor cursor.

The positive control used the same generated merchant definition on stock and
native. Native received a complete 13-entry profile while its former vendor
getter returned `E_NOTIMPL`. This projection changes public reads only; the
server and existing native inventory path continue to own purchases and sales.
