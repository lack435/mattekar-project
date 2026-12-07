# Decal selected stack count

`IACHooks.SelectedStackCount` stores a plugin's requested selection count.
In a retail session on a generated test character,
both properties returned 1 with no selection. The setter returned `S_OK`
and round-tripped 0, 1, 2 and -1, with or without a selected item whose
maximum was 1. A later stock control selected a stack of 25 Yellow Tapers:
both properties immediately read 25. Selecting a two-item split read 2;
selecting the player read 1. A changed selection therefore initializes the
selected count from that object's full stack, with 1 for a non-stack or clear
selection. The earlier single-item control could not distinguish these cases.
`MaxSelectedStackCount` reads the selected object's stack size and defaults to 1.

Native selection publication can precede the object's create record in the
message ring. The host defers that selection's default until it knows the
object, reading 1 while it is absent. An explicit setter value takes precedence
over that deferred default. An ordinary getter never submits a game action.

VTank read the two counts, wrote 1, called `UseItem(item, 0)`, then restored
the prior count. The client sent the usual inventory use action,
`F7B1/0036`, containing the item id alone. The setter is synchronous in the
sidecar and the existing native `UseItem` action remains authoritative for the use.
