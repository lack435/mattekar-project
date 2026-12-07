# Decal world iterator filters

The installed stock Decal SDK exposes mutable filters on `IWorldIterator` as
well as filtered acquisitions on `IWorld`. A native iterator must preserve the
filter stack and cursor independently: changing a predicate does not restart
enumeration.

## Measured stock contract

An ordinary typed public SDK reader ran on a generated character with 41 known
world objects and 16 inventory objects. It used observed container IDs and
object classes, without input injection or world mutations.

- `ByContainer(id)` matches the object's effective direct container (including
  the wielder represented by its public Container getter).
- `ByObjectClass(class)` matches that public object class. Predicates compose
  with AND, including contradictory classes yielding an empty result.
- A root `IWorld.ByContainer` acquisition installs an initial filter frame:
  adding a class reduced 16 objects to one, Pop restored 16, and the next Pop
  restored all 41. The root class/container composition produced the same
  one-object set in reverse order.
- `Pop` removes the last frame, succeeds on an empty stack, and does not rewind.
  Adding a filter also leaves the cursor in place. `Reset` rewinds it without
  removing filters.
- `Count` covers all matching objects, independently of cursor exhaustion.
  The measured inventory had Count 16 and Quantity 10264.
- `_NewEnum` forwards the iterator cursor: consuming it left `Next` exhausted.
  `Next` reports S_FALSE with a null object and false Found at exhaustion.
- Separately acquired iterators have independent cursors and predicate stacks.

Private source and ordered public-call output are on the LAN evidence share at
`AC/Reports/6914/20261204-stock/`. The stock client was logged off and closed
normally; the original character park, shared files, plugin flags and active
profile were restored.

An offline trace of stock DecalFilters 2.9.8.3 confirms the Quantity aggregation
at RVA 0x8B890 (iterator vtable RVA 0x98DB8, slot 18). It preserves the cursor,
walks the filtered set, and reads `Longs(keyStackMax, 0)`. Maximums at most one
contribute one. Only a maximum greater than one reads `Longs(keyStackCount, 1)`;
that value, including an explicitly stored zero, is the contribution.
[Vendor Quantity](decal-vendor-filter.md) uses the same per-object rule.

## Native ownership boundary

Each native acquisition retains a snapshot of known object references. Root
predicates are evaluated while the world exists and stored as owned matching
IDs; no world pointer or caller-owned BSTR is captured in a retained iterator.
Pop can restore the acquisition's full source snapshot. Container/class
mutators capture their scalar arguments and inspect the retained objects.

The predicate helper owns only the AND stack. Source membership, cursor,
enumeration and rewind behavior belong to the iterator. Vendor filtering can
share the helper without changing its independently documented enumeration
boundary.

Membership changes after acquisition, a retained enum's visibility across later
filter changes, enum Clone behavior, and iterator
mutators outside ByContainer/ByObjectClass/Pop were not measured in this read.
The native acquisition membership remains a snapshot. This slice does not
claim those additional live-update contracts.
