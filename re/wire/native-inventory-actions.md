# Native inventory and use requests

The [inventory wire layouts](inventory-events.md#outbound-types) give the
GameAction payload order. These requests run on the character's game queue.
The server confirms the result through inventory and use events. Queuing a
request leaves the owned inventory graph unchanged.

## Retail pre-send rules

`ACCWeenieObject::IsPlayerReadyToMakeInventoryRequest` (`0x58DE80`) checks
for an outstanding inventory request and active attack, in that order. Put,
drop, give, merge and split record their item as pending after invoking their
wire builders (`0x58E450` through `0x58E6EF`).

The attack flag it reads (`0x871EE0`) is set by AttackCommence (`0x01B8`,
`0x56BA60`) and cleared only by AttackDone (`0x01A7`, `0x56D250`), so a
repeating attack leaves it clear between shots: on ACE about 1 s of every 2 s
with a bow and of every 3 s with a thrown axe. ACE sends AttackCommence only
from the second shot of a repeat (its source says retail did too), so nothing
is refused during the first. GDLE sends the next AttackCommence right behind
AttackDone. `ItemHolder::UseObject` checks it; the target click
(`ItemHolder::TargetAcquired`, `0x589D20`) and a plugin that calls
`Event_UseWithTargetEvent` (`0x6AD3E0`) itself, as RynthCore does, do not. ACE
takes a healing kit in the middle of a shot, and heals after it (live,
2026-12-25).

The native session does not lose a use of a carried item (a potion, a kit)
asked for during a swing or shot. It holds it until AttackDone and sends it
then, before the next message is read (#9623). If the player dies first, it is
refused. An attack the server started
and never ends is ended here after 10 s, with a cancel and a warning in the
log. Retail has no such bound. The slowest attack measured on ACE, a two-handed
axe at the lowest attack speed, lasts 3.8 s. A player's or
Decal plugin's use with target waits too: retail would have refused the first
click on the kit. RynthHost's use with target goes out at once. A move, and a
use of something in the world, is refused at once as in retail.

`ItemHolder::UseObject` (`0x5898B0`) requires a resolved object and spaces
attempts at least 0.2 seconds apart. It checks inventory readiness next and
skips items held by the open vendor. `DetermineUseResult` (`0x589290`) can
hand the action to `CPlayerSystem::UsingItem` (`0x563D10`) before the normal
useability checks. This includes using equipment to put it on or take it off.

In the ordinary use branch, trade items cannot be used. An item whose least
restricted source use is wielded needs a wield location. The least restricted
source bit is chosen in the order remote (`0x20`), viewed (`0x10`), contained
(`0x08`), wielded (`0x04`), self (`0x02`). `ItemUses` (`0x4FD860` through
`0x4FD8F0`) takes target flags from the upper 16 bits. With any target flags
set, Use starts target selection or checks the current target. A nontargeted
Use sends only when useability bit zero is clear. For a door with no usable
direct or targeted action, `ItemHolder::UseObject` emits the type-26 line
"You can't open or close this <door name> that way" locally and sends no
Use. Other refusals that send nothing: `You must wield the %s to use it`; for
an attackable creature in peace `To attack %s, click on the dove icon first`,
in combat nothing; else `The %s cannot be used`. Dropping an offered item says
`You are trading the %s, it cannot be dropped`. Native says the same, except
`To attack %s, enter combat mode first`, as its toolbar has no dove. Native follows this rule for direct Use. Ordinary usable doors still
send Use, including locked doors whose refusal comes from the server. PK and
NPK altars and volatile rares can require confirmation before the send.

`ItemHolder::TargetCompatibleWithObject` (`0x588350`) checks ownership when
the least restricted source or target use is contained or wielded. A target
in trade is refused. A self target additionally requires target flag `0x02`.
The tool's target-type mask must intersect the target's item type. Mana
stones and salvage tools can require confirmation (`0x589D20`). The target
cursor asks the same check quietly for the hovered object (#1946); native
answers it from its own shadow (`AcCore::IsUseTargetCompatible`, #7113), so a
target the tool will not take shows the "will not take" cursor. The direct
Use or UseWithTarget branch increments UI busy and the server returns
UseDone. The busy count is distinct from the pending inventory request.

The busy count only drives the cursor. "You can only move or use one item
at a time" comes from `IsPlayerReadyToMakeInventoryRequest` (`0x58DE80`),
which refuses while a recorded request is outstanding (and "You cannot move
or use an item while attacking" during an attack). Only container
placement, drop and vendor shop events record such a request
(`RecordRequest`); direct Use and UseWithTarget do not. So a Use whose
approach never ends, such as a barkeeper behind a counter the server's
MoveTo cannot reach, blocks nothing: the next Use or move is sent at once,
subject only to the 0.2 s spacing between Use requests. A live stock run
at Holtburg's tavern showed exactly this: "Approaching Barkeeper Wilomine",
a stop at the counter with no reply or message, then an immediate second
Use on another NPC.

Retail announces accepted direct Use as type-26 screen text, "Approaching
<creature>" or "Using the <item>". Targeted Use announces a compatible pair
as "Using the <item> on <player>" or "Using the <item> with the <target>"
when the target is acquired, before any item-specific confirmation.
Native publishes the targeted notice once after its local refusal checks,
before presenting any confirmation. The server's reply remains separate.

For container placement, `IsItemLegal` (`0x587EF0`) rejects unknown objects,
the local player, creatures, a non-pickup object on the ground, another
character's wielded item, and portable containers that can themselves hold
containers. `IsContainerLegal` (`0x5887E0`) checks the destination exists,
is distinct from the item, is the player or openable, and is not in trade.
House hooks have their own placement rules. `WillItemFitInContainer`
(`0x588B90`) checks the item or container list against its capacity (`-1`
means unlimited). An item already occupying a slot can move within a full
list. `AttemptToPlaceInContainer` (`0x588F70`) tries a valid drop target,
the designated container, then its side packs for automatic placement.
It sends SplitToContainer for a partial stack and PutInContainer otherwise.

### Direct use of the local player

The plugin entry point `IAsheronsCall::UseObject` (`0x55A8A0`) calls
`ItemHolder::UseObject(iid, 0, 0)` and returns `S_OK`. When the ordinary
use path finds no target bits and bit zero set, it calls the player-system
use handler with its using argument cleared. The local player's ID
suppresses the usual refusal text. This path sends no inventory request,
adds no UI busy count and expects no UseDone.

In a retail login the local player object had useability `0x00000001`.
Dispatching an untargeted use for that object produced no outbound Use and
no UseDone in the message ring. Mag-Tools 2.2.0 supplies the local player
ID in just such an untargeted UseItem request at startup. Native completes
that resolved self-use locally. The object ID still has to resolve to the
active player.

## Native route

World selection is session-local. World use, selected-item bindings and the
inventory window submit typed intents. The worker validates the latest
known objects and item graph and shares the existing GameAction sequence
with movement and chat. The inventory window reads the session's owned
graph. It updates on decoded inbound messages.

The simple pickup and stow route tries the main pack and then side packs.
A ground pickup can prefer the open side pack. When receiving a ground item,
automatic pickup tries a compatible stack that can absorb it whole within the
destination before placing the item in a free slot. Move to Inventory stows
worn items and tries to merge an unworn carried stack into a compatible main-pack
stack. The server-confirmed merge selects the surviving stack as in
[Decal inventory](decal-inventory-events.md#selection-after-splitting-or-merging).
Without a merge destination, Move to Inventory puts a nonstackable item
already in the main grid in its first slot. It completes silently for a main
stack without a merge target, an item already first, or a nonstackable item in
the active side pack. Other side-pack items try the main pack and then other
side packs. Exact moves check
the selected destination. Split, merge and give check
the current stack counts. The single in-flight item route releases on a
corresponding inventory event or UseDone, an inventory failure, or the
local timeout. A timeout reports an unconfirmed outcome. It does not
change the inventory graph or resend the request.

Merging a whole stack from the ground is confirmed differently by server.
ACE sends 0x0024 (remove) for the ground stack. A Classic Dereth server
sends no event for it, only the carried stack's new size (0x0197) and the
ground object's deletion (0xF747), so the client ends the request when it has
seen both. From an open container the Classic server sends 0x0024 as well,
and a plain put is confirmed by 0x0022 on both servers.

A sent direct Use or UseWithTarget waits for its UseDone without holding
the route: the next item action from the player (a Use, a move, a vendor
order, a confirmed altar Use or a shortcut pickup) is accepted and replaces
that wait, and the abandoned Use is reported as sent. The server settles
the abandoned approach. UseDone carries no item, so a late UseDone for the
abandoned Use can complete its replacement early; that only frees the route
sooner. Such a wait times out silently, since retail has no timeout to
report. A Use that is queued but not yet sent still holds the route, and a
plugin's Use keeps it until its reply, as plugins expect one reply per
request.

A direct item Use notice names the source as it was before dispatch. It
uses the singular for one item and the stack name for multiple items.

InventoryFailure (`0x00A0`) is a refusal even when its trailing numeric
error code is zero. In a paired ACE observation, putting a nonempty Pack
into an open Chest returned `0x00A0` with that Pack's IID and code zero,
without a placement event or ownership change. Retail-backed reported
failure. Native retains this failure separately from its numeric
detail; it cannot confirm a move or advance an equipment continuation.

Weapon and paired jewellery replacements can stow an occupant before
wielding the new item. The continuation waits for the server to confirm the
stow. Clothing and armour Use check coverage layers and name conflicting
equipment. See [equipment messages](inventory-events.md#weapon-ready-replacement).
Vendor orders and trade negotiation have their own session rules.

### Dragging an item onto the world

Retail's `ItemHolder::AttemptPlaceIn3D` (VA `0x589430`) decides where an
inventory item released over the world goes, by the object under the
pointer, in this order:

1. The player's own character: into the packs, as a drop on the toolbar's
   Inventory button (the main pack first, then a side pack with room).
2. Not carried: "You must first pick up the %s". In the player's own trade
   offer: "You are trading the %s, it cannot be dropped".
3. A vendor (description flag `0x200`): a split stack is refused ("You must
   split the stack before selling it."). Otherwise the item goes on the sell
   list of the open vendor, or the vendor is used and the item waits for it
   to open, on the Selling tab (`0x564DB0`, vendor reply at `0x566AB0`).
4. Another player, with option 23 ("Drag item on player opens secure trade")
   on: into the trade with them, or the player is used and the item waits for
   the trade to open (`0x56ED30`). In a trade with someone else: "You are
   already trading with someone else."
5. Any other creature (item type `0x10`: an NPC, a pet, a player with the
   option off): given.
6. A container (flag `0x800000` or a capacity): "The %s is locked" without
   the openable flag, "You must open the %s first" unless it is the open one,
   else put in it (`0x588F70`).
7. Anything else, or bare ground: dropped, unless the player is not standing
   on walkable ground: "You cannot do that in mid air".

`AcCore::PlanWorldDrop` follows that order. An item waiting for a vendor or a
trade is forgotten when any vendor or trade opens; ours also forgets it after
a minute, or when the trade is refused. The server walks the character to the
other player before it opens the trade.

Chosen differences: retail goes on to drop the item on the ground when the
open container does not take it, and ours keeps it and says why. Retail
merges an item dropped on a matching stack on the ground, and ours drops it
beside. A creature a few pixels off the pointer still takes an item that
would otherwise fall.

### House-hook placement

The hook's Place action addresses slot zero of the currently open, empty
hook. Its source is an owned, unworn item in an item slot. A normal
container move cannot target a hook. The hook must still be openable and
have an item slot available.

For a hook with nonzero hook type and item-type masks, retail's
`ItemHolder::CheckHookStatus` (VA `0x587CC0`) requires a nonzero owner ID.
The item's hook type must share a bit with the hook type, and the item's
item type must share a bit with the hook's item-type mask. The native
planner uses the corresponding PublicWeenieDesc fields. The server
decides whether the player has permission to change the hook.

A valid Place sends the ordinary PutInContainer action (`0x0019`), with
item IID, hook IID, and signed slot zero. The normal server placement
event for that item and hook confirms the inventory operation.
The retail-backed floor-hook exchange also received CloseContainer after
placement. A fresh Use opened the hook with the item's contents. The
native pane can stay open and show the placed item immediately.
