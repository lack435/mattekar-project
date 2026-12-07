# Decal DropItem

`IACHooks.DropItem(item)` returned `S_OK` for selected and unselected
owned items in the installed stock SDK. It also returned `S_OK` when
called again on the same item already on the ground. The repeat emitted
no Drop or Split action.

| Stock fixture | Queue 3 GameAction after `0xF7B1, sequence` |
| --- | --- |
| Selected Apple stack of six, selected count two | `0x0056`, source IID, signed amount `2` |
| Unselected Apple stack of four, another stack selected with count two | `0x001B`, source IID |
| Selected Apple stack of four, selected count four | `0x001B`, source IID |
| Unselected Sack (no stack count) | `0x001B`, item IID |

Both actions use the standard [inventory wire layouts](inventory-events.md#outbound-types).
The selected amount applies only to the selected item. A whole drop keeps
the original IID and receives `0x019A`. For a selected whole stack the SDK
continued to report its original IID and count after the drop.
The stock SDK returned after sending the request and before its server
response. Native replies after submission while the pending inventory
request still waits for the server to confirm the operation.

For the partial drop, `0x0197` reduced the original item to four under the
player. A new `0xF745` object described the ground stack with container
zero, the same item class, count two, and an initial position at the
player's horizontal location in the same cell. The SDK reported the new
IID as `CurrentSelection`, with current and maximum selected count two.
An ordinary Inventory drag in the Rithwic control also selected the new
fragment. The server placed it 1.1 m ahead of the player in the same cell.
For both entry points the native session correlates the source decrement
with a new ground stack at the player's position or the forward drop
position before switching selection. A whole drop confirms through the
matching server drop event. Ownership and amounts come from server updates
in both cases.

The generated stock control covered ordinary in-world calls and a repeat
on a loaded ground item. It did not measure unloaded IIDs, combat, or
overlapping inventory requests.
