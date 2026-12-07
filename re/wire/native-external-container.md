# Native external container sessions

A ground container use sends game action `0x0036` with the root object's IID.
The resulting player game event `0x0196` (ViewContents) names the container and
lists its contents as object IID and container properties pairs. A nonzero
container properties word selects the pack list. Item and pack ordinals are
independent. The public descriptions of the root and its contents are separate
object messages. A listed IID can be known before its public description.
The whole contents list replaces the named container's prior list. Inventory
placement, removal and stack events update those contents after the initial list.
The `0x0022` placement carries the destination ordinal in its item or pack
list. Removing a row leaves a packed list, so a later placement can reuse the
last ordinal without changing the order of the remaining rows.

Retail distinguishes an approach from a completed open. The approach may be
interrupted without opening a pane. The named ViewContents for the requested
ground root is the native open confirmation. A list for a different container
can update that container's inventory without selecting a new ground root.

The explicit Close button uses the open root again. The server's `0x0052`
(CloseContainer) carries the root IID, with no close reason word. The client
can recognize an explicit local Close, a range exit, or a root replacement
from the corresponding local state. A server notice for an old IID must leave
the new root alone. See [external-container offsets](../offsets/external-container.md)
and the [retail loot page](ui-env-panel.md#the-loot-page) for the close paths.
The retail range handler uses the root's use radius, which `SetGroundObject`
reads as a float at weenie offset `0xdc`. The test Chest exposed a radius of
one metre. In native PIE, walking away while the Chest was still resident
produced an ACE `0x0052` for that root. With no cause on the wire, that event
publishes a server close. A root that leaves object residency closes as range
loss.

On retail ACE, a Drudge Skulker corpse published item capacity 120 and pack
capacity 10. A newly opened empty Chest (WCID 143) published both as signed -1
and zero nodes. The bridge stores the signed capacity in an unsigned word.
The loot page uses -1 to size the empty strip to the available viewport.

Native loot rows and the owned pack use the same
[singular item display names](commerce-presentation.md#item-display-names).
