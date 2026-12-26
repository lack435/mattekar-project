# Component restock

The 2015 client treats `/fillcomps` (also `@fillcomps`) as local vendor
staging. It never submits Buy. Desired counts are the existing player-module
component table, keyed by purchasable WCID; see [player-state-actions.md](player-state-actions.md).
The spellbook edits that table and the server persists it.

## Command and category

With no arguments, fill all categories. One argument is a category or a
positive signed integer maximum price. Two arguments are category then maximum
price. Names are case insensitive: Scarab(s), Herb(s), PowderedGem(s) or
Powder(s), AlchemicalSubstance(s) or Potion(s), Talisman(s), Taper(s), Pea(s).
Their category values are 0 through 6 in that order; 8 means all. A supplied
price must be positive. Invalid input leaves staging alone.

`clear` clears desired counts through the existing 0x0224 action (WCID 0,
level -1), clears the local table and prints "Component list cleared."
(`0x570C1C`); it sends no options save. It does not empty an
already staged order and requires no open vendor.
Native requires `clear` to be the sole argument, so a malformed category/price
command cannot erase the saved desired list.

## Staging

An open vendor is required. Visit desired keys in ascending hash bucket order,
newest insertion first within a bucket. Loading prepends each wire entry; use
the retained insertion order and bucket count, not sorted WCIDs. Existing-key
edits keep their position.

For each matching category with owned count below its desired count, find the
vendor's item of that WCID. Count owned units across carried stacks, including
packs. Subtract units already on that item's buy line from the deficit. Add
only the positive remainder, capped by available stock and the normal 5000-unit
line limit. Missing or insufficient stock is reported. Preserve unrelated buy
lines and all sell lines. Repeating the command does not add the deficit again.
Use the ordinary vendor quote and staging validation from
[native-vendor-trade-actions.md](native-vendor-trade-actions.md).

The optional price is retail's iteration threshold, not a partial-unit budget.
Accumulate the quote of additions during this invocation. At the start of each
next desired-key iteration, if the nonzero limit has been reached, remove the
last whole buy line, report `Buying aborted; max price reached.`, and stop.
There is no final threshold check after the last desired key. Existing staged
cost does not enter this accumulator. Do not automatically buy the result.

Native intentionally narrows that rollback to the last line changed by this
invocation. Remove a newly added line, or restore its prior quantity when it
already existed. Retail updates existing lines in place, so its unconditional
RemoveTail can instead delete an unrelated purchase the player staged. Native
preserves that purchase; the ordinary empty-order result remains identical.

## Primary observations

Installed client command handler 0x00570B20 defaults to category 8 and price 0;
its category parser is 0x0056F040. The vendor fill entry is 0x004C5130 and its
notice sender is 0x00479F90. Verified on the client's render thread with the
installed function signatures, desired counts 691 -> 5 and 1643 -> 12, one
owned unit each, and Magus Guthima the Wise's stock: all stages Blue Taper 11
then Lead Scarab 4; category 0 stages only Scarab 4; category 5 only Taper 11.
Limits 1 and 100 remove the first added taper line before the scarab iteration,
leaving an empty order. No purchase was submitted. Raw observations stay local.

Native execution sends a local restock event through the session's ordinary
ordered UI events. Bind it to the player and vendor session that accepted it;
a changed or closed session cannot apply it to a different vendor. The inventory
domain applies it after current snapshots and reuses the normal buy list. This
route also serves native Decal RunCommand, without sending `/fillcomps` to ACE.
