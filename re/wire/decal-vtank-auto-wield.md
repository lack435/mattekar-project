# VTank automatic wield

VTank equips weapons, shields and ammunition through two private Hooks lookup keys
(the receiver lookup in [native-decal-skill-receiver.md](native-decal-skill-receiver.md)):

| Key | Stock value | Use |
|---|---|---|
| `91e54efac7288ed8cee2640123ab64db` | `0x0087119C`, the player-system singleton's slot | VTank reads the receiver from it |
| `9f36187ce96fbc3eae90d48eb4fe8f67` | `0x005617D0`, `CPlayerSystem::AutoWield` | thiscall `bool(item, side, quiet, unblock, autoSort, retry)`, `ret 0x18` |

The prototype is the one in [../offsets/inventory-wield.md](../offsets/inventory-wield.md)
("Paper-doll drop, swap and unequip"). `side` is the retail slot side: 0 none, 1 left.

## Stock control

Four calls on a generated character with the stock client and stock Decal, each
`AutoWield(item, side, 0, 1, 0, 0)` with VTank's argument words, observed on the wire and in
the player's authoritative inventory afterwards (private capture on the LAN share under
`AC/Reports/7034/`):

| Case | Call | Result | Outgoing |
|---|---|---|---|
| A, empty hands | dagger, side 0 | true | one GetAndWield `0x001A` at `0x00100000` |
| B, swap | dagger, side 0, a Short Sword wielded | true | two byte-identical PutItemInContainer `0x0019` (the sword to the player, place 0), each answered by an inbound `0x0022`; then one `0x001A` for the dagger at `0x00100000`, answered by `0x0023` |
| C, off hand | Kite Shield, side 1, the dagger wielded | true | one `0x001A` at `0x00200000`; the dagger stays wielded |
| D, ammunition | seven arrows, side 0, a Shortbow wielded | true | one `0x001A` for the stack's single id at `0x00800000`; no count, no StackableSplitToWield `0x019B`; the wielded stack stays seven |

No stock call printed a notice. The call returns true once the request is sent, before the
server answers. The quiet, unblock, auto-sort and retry words were measured only at VTank's
values (0, 1, 0, 0); the client sends the retry itself after a displacement.

## Native route

The sidecar answers the slot key with the address of a host-owned pointer to an opaque
receiver, and the callback key with a thiscall-compatible entry (six stack words popped by the
callee, the result in AL). A call through any other receiver, or with no character logged in,
answers false and sends nothing.

Action channel v23 appends `AutoWield` as action 44: First is the item, Second the side (0 or
1). Every other argument word is zero; the four retail flag words are not carried. The native
session maps side 0 to the ordinary automatic wield intent (the item's own valid locations, the
ready slot for a weapon) and side 1 to the off-hand slot wield, `0x00200000`. Any other side is
an invalid argument. The existing inventory planner owns ownership, location and displacement:
a swap stows the wielded weapon in the main pack at place 0 and retries the wield after the
server confirms, as the inventory window's wield does; a whole ammunition stack is one
GetAndWield.

As stock, the callback answers true once the first inventory action is sent (for a swap, the
stow), and the session finishes the continuation on its own, so the plugin's request deadline
never spans it. Differences from stock, kept deliberately:

- A wield the planner refuses answers false, and so does one made while another inventory
  action is pending (Busy); stock's answer in that state is unmeasured.
- A swap sends the displacement once, where stock sent it twice.
- Side 2 (right wrist and finger) and the retail flag words are unmeasured and unsupported.

Both the native session and the sidecar must be rebuilt for v23.
