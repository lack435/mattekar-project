# External stack drag quantity

The Original View toolbar's split quantity applies to a stack dragged out of an
open corpse, chest or portable container, as it does to an owned stack. The drop
names the owned destination pack and its item place. A source session that closed
or changed while the drag was held cannot become a ground pickup.

With a partial quantity, placement first tries a compatible carried stack in the
destination pack. When the whole carried quantity fits, the server merges it into
that stack; otherwise a split creates the requested quantity in the destination.
An ordinary pickup key takes the whole item, independently of the drag quantity.
Ownership and counts change only through the server's inventory messages.

A paired generated-character observation used an own corpse containing 5,000
Pyreals and an owned stack of 5,000. With 7 visible in the toolbar, dragging the
corpse coin tile onto the Backpack left the external IID at 4,993 and the existing
owned IID at 5,007; no owned fragment appeared. Ordinary R on the remainder then
emptied the corpse and restored the same owned stack to 10,000.

The same corpse refused an incoming owned Round Shield without moving it. Its
type-26 notices were, in order, "You cannot put Round Shield in that." and
"The Round Shield can't be put in the container".

This supplements the split-to-container call and source checks in
[inventory-wield](../offsets/inventory-wield.md#taking-part-of-a-ground-stack-2290).
