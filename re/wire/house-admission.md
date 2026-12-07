# Retail house admission

## Where the barrier comes from

Retail stores a restriction marker IID on a physics cell. An outdoor cell
takes its marker from the landblock info record (`0xFFFE`). Bit 16 of the
combined building count indicates the packed map after the buildings. The map
contains full u32 cell IDs and u32 marker IIDs. Retail copies the marker onto
each land cell when initializing its block (`0x531780`, lookup `0x52FBD0`).
An indoor cell takes the marker from its EnvCell restriction field (flag 8).
A single marker can cover an outdoor plot and several indoor cells. For
example, installed DAT cell `0x8B6D000C` and rooms `0x8B6D0109` through
`0x8B6D010F` refer to marker `0x78B6D1A1`.

Both land and room collision paths check entry before terrain or room BSP
(`0x533C60`, `0x52CD40`, common guard `0x52C2E0`). The check applies to a
mover recognized as a player by `OBJECTINFO` bit `0x0100`. A privileged mover
can bypass it. The retail predicate at `0x58D330` requires both weenie
description flags `0x00100000` and `0x00400000`. The latter is the bit changed
by the cell-barrier immunity setter (`0x58CBC0`). A cell with no marker lets
ordinary collision proceed. A marked cell refuses entry if the marker object
or its weenie is unavailable. When a loaded marker refuses entry, the outdoor
cell supplies a horizontal normal from the mover's current position relative
to the cell (`0x533DB0`). The indoor handler adds no normal (`0x52CDD0`).
Normal collision handling then determines the realized position.
Keep the barrier's normal within that movement attempt so later attempts
recheck the current marker data, including while the movement key stays held.

## Admission data and effects

The loaded marker admits the player if it has no owner, the player is the
owner, or the marker has no restriction database (`0x58E870`). Otherwise the
database admits an open house, a matching nonzero monarch IID, or a nonzero
player IID present in the guest table (`0x5AF9A0`). Guest table membership is
enough for entry. These checks use the marker's description, so the local
housing management panel is independent of the collision decision.

The marker's `PublicWeenieDesc` carries the owner, restriction database and
physics script. See [CreateObject](create-object.md#restrictiondb). The
[Update Restrictions event](housing-events.md#available-houses) replaces the
database on a loaded marker. Retail ignores zero and local-player targets and
rejects older u8 stamps (`0x586860`, `0x6B3860`). Equal stamps can replace the
data. Across a difference of 128 or more, the numerically smaller stamp is the
newer one.

A loaded marker that denies entry can play its physics script on the blocked
player. Script zero and Disable House Restriction Effects (player option 22)
suppress playback. The refusal still applies. Retail scales the magnitude of
the mover's cached velocity by 0.1 and clamps it to [0, 1] (`0x58E870`). The
getter (`0x58D2F0` -> `0x511E90`) reads the body vector at offset `0x150`.
The movement commit writes that vector from resolved displacement over the
preceding substep, after its transition returns. See [Commit and carry](object-update.md#commit-and-carry).
An attempted step can still dispatch the script at zero intensity after the
preceding step made no progress. The 0.5 fallback applies if the mover has
no physics body. The native movement callback runs inside the mover's body
sweep, so it always has a cached vector, including a valid zero.

The hidden stock visitor at the closed-access apartment in `0x900001A5`
dispatched the script on each denied transition against the open door. The
123 observed intensities ranged from 0.000 to 0.289.
