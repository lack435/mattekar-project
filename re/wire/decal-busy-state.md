# Decal BusyState

`IACHooks.BusyState` and `IACHooks.BusyStateID` tell a plugin that an item
action is waiting for the server, so it can hold its next one. The installed
Decal Adapter documentation (`Decal.Adapter.xml`, `HooksWrapper.BusyState`)
lists these values:

| Value | Meaning |
| --- | --- |
| 0 | Idle |
| 1 | Combining a stack |
| 2 | Splitting a stack |
| 3 | Unknown |
| 4 | Picking up an item from the ground |
| 5 | Moving or unequipping an item |
| 6 | Dropping an item to the ground |
| 7 | Equipping an item |

`BusyStateID` is the moving object's ID, or 0. The state matches retail's
recorded inventory request ("You can only move or use one item at a time";
[native inventory actions](native-inventory-actions.md)), not the UI busy
count that drives the cursor.

## Native

The session owns the request the server must answer. Once it sends one, it
publishes the state and item in `FNativeMessageSection::BusyStateBits`
(`MessagesPrefix` v9): the state in the high 32 bits and the item in the low
32 bits, written atomically. It clears them when the answer arrives or the
request expires. The sidecar reads the snapshot on every ring pump, alongside
the selection.

| Native request | BusyState |
| --- | --- |
| Merge stacks | 1 |
| Split to a pack, the ground or a wield slot | 2 |
| Put in a container, item not owned | 4 |
| Put in a container, owned item (includes unequip) | 5 |
| Drop | 6 |
| Get and wield | 7 |
| Any other (use, give, vendor buy and sell, trade) | 0, with item 0 |

The documentation gives no value for give or vendor trade. Those rows wait
for a stock measurement.
