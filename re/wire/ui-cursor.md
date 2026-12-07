# Native Original View cursor hover

The stock client applies the cursor after its world or UI pick. Read the final
UI manager state and the current found object together when checking the stock
result. The selection channel can retain a previous click after hover has moved.
The [cursor state observations](../offsets/cursor-state.md) describe the two paths.

Stock in Cragstone, at 1024 x 768 with the default cursor mode:

| Surface | Applied cursor |
| --- | --- |
| Open terrain | Arrow, `0x06004D68` |
| Town Crier, found IID `0x8000270F` | Action, `0x06004D69` |
| Occupied backpack slot and occupied item shortcut | Action, `0x06004D69` |
| Unfocused chat entry and an ordinary toolbar button | Arrow, `0x06004D68` |
| Floating chat title | Move, `0x06006119` |
| Main chat right edge | Horizontal resize, `0x06006128` |
| Main chat bottom-right corner | NW-SE resize, `0x06006126` |

The world pick briefly clears its found IID while another pick is pending. The
cursor stays on the action variant across this transient miss. Open terrain
clears the completed pick and returns to the arrow. A hosted item slot supplies
the item's IID when occupied. Window controls use the artwork for the handle's
move or resize direction. The recorded move and resize hotspots are `(16, 16)`.

Native Original View resolves hover from the native world pick and the hosted
controls. Hosted controls that consume world clicks also stop the world hover
cursor. Over those controls the arrow applies unless the UI supplies a slot or
window-control role. The viewport cursor subsystem owns artwork and visibility.
Hosted UI leases apply only to native Original View. When rendering the retail
backend's own UI, the completed retail cursor commit owns the role and mode.
