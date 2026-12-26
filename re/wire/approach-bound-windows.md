# Approach-bound windows

How the 2015 client closes the windows a player opens by walking up to something (a vendor, a chest or corpse, a trade
partner, a housing marker, a book lying in the world), and what opening one does to the player's other windows. VAs are
from the disassembly. Native Mattekar follows this in both views (#6481).

## The range check

`CPlayerSystem::RegisterObjectRangeHandler` (`0x561040`) adds a 0x40-byte record to the player system's range-check
list (`+0x2D8`); a record for the same handler and object already there is marked for deletion first.

| Offset | Field | What |
|---|---|---|
| `+0x00` | handler | the window's `ObjectRangeHandler` sub-object |
| `+0x04` | objectID | the object watched |
| `+0x08` | range | double, metres |
| `+0x10` | useRadii | byte: measure between the two bodies' cylinders, not their origins |
| `+0x11` | ignoreZDelta | byte: measure flat (x and y only) |
| `+0x18` | timeInterval | double, seconds between checks |
| `+0x20` | timeOut | double; 0 for none |
| `+0x28` | executeAtTime | now + timeOut |
| `+0x30` | nextUpdate | now + timeInterval: the first check is one interval after the registration |
| `+0x38` | queuedForDeletion | byte |

`CPlayerSystem::CalculateObjectRangeChecks` (`0x5600D0`) walks the list each frame. A record due (`nextUpdate` before
now) is rescheduled one interval on and checked with `ACCWeenieObject::ObjectsInRange` (`0x58CFD0`): both the object
and the player must be known (a missing one is out of range); with `ignoreZDelta` it compares the flat distance, else
`CPhysicsObj::get_distance_to_object` (`0x510270`), which with `useRadii` is the cylinder distance of the two Setups'
radius and height (scaled) and otherwise the origin distance. Out of range, the handler's first virtual
(`OnObjectRangeExit(objectID)`) runs and the record is queued for deletion: it fires once. In range with a timeout that
has passed, the second virtual runs instead (no window uses a timeout). Queued records are removed on the next walk.

## Who registers, and what leaving does

| Window | Registered by | Object | Range | useRadii | ignoreZ | Interval | Leaving range |
|---|---|---|---|---|---|---|---|
| Vendor (`gmVendorUI`) | `OpenVendor` `0x4C5790`, each vendor info | the vendor | its `_useRadius` (PublicWeenieDesc `+0x44`) | yes | no | 1.0 s (`0x7B60C0`) | `OnObjectRangeExit` `0x4C0F70`: the window hides (`SetVisible(false)`), whose teardown is `CloseVendor`; nothing is sent |
| Container (`gmExternalContainerUI`) | `SetGroundObject` `0x4CC7C0` | the container | its `_useRadius` | yes | no | 1.0 s | `0x4CC900`: the window hides; hiding runs `CloseCurrentContainer` `0x4CC8A0`, which uses the container again (`ItemHolder::UseObject(id, 0, 0)`, the server's cue to stop the viewing) and forgets it. Native sends NoLongerViewingContents (`0x0195`) instead: on ACE a second Use cancels the walk to whatever the player used on leaving (#9569) |
| Secure trade (`gmSecureTradeUI`) | `RecvNotice_RegisterTrade` `0x4CB1B0` | the partner | 5.0 m | yes | no | 1.0 s | `0x4CB0B0`: when the object is the trade's partner, `ClientTradeSystem::CloseTradeNegotiations` (the CloseTrade action) and the window's reset; the server's CloseTrade follows |
| Housing marker (`gmSlumlordUI`) | `RecvNotice_UpdateHouseProfile` | the marker | 9.0 m (`0x7B7820`) | yes | no | 1.0 s | `0x4C88A0`: the window hides |
| Book (`gmBookUI`) | `OpenBook` `0x4BC930` and `RecvNotice_OpenBook` `0x4BCB30`, only for a book the player does not own (`IsOwnedByPlayer` `0x58DF90`) | the book | its `_useRadius` | yes | no | 1.0 s | the placed library book hides on leaving range; hiding (`OnVisibilityChanged` `0x4BC8F0`) unregisters every range check and closes the book |
| Selection (`CPlayerSystem`) | `RecvNotice_SetSelectedItem` | the selected object | 75 m outdoors, 25 m inside | yes | yes | 1.0 s | `0x5615E0`: re-registered while the object is in view, else the selection clears |

Oddities:

- The vendor's and container's ranges are the object's own use radius, read once at registration; an object that
  sends none has 0, so only touching cylinders are in range.
- Closing the vendor this way is the same client-only close as the player's: the server is never told (ACE ends its
  side on its own).
- The container's close is a second Use of the container, sent from wherever the player now stands.
- A trade checks the partner, not where the trade began.
- A book registers only when the player opens it without owning it. Its range is the book's use radius at opening.
  Closing a book is local; there is no book-close action opcode (see [book actions](book-actions.md)).

Stock book controls in Cragstone:

- The placed copy of The Underground City at Cragstone Library opened from 0.9 m away and closed on a walk to
  8.9 m away in the same interior cell. Its public description has a 1 m use radius and the cannot-pick-up flag.
- A spawned writable Book and a spawned read-only Welcome Letter each opened just beside the player and stayed
  open after a walk of about 10 m across a land cell boundary. The stock book state and rendered writable book
  agreed. These loose-item cases differ from the placed library book.

Measured on the stock client against ACE (Holtburg, Sedor Wystan the Blacksmith, a hidden client): the vendor stayed
open with the player 3.0 m and 5.0 m from the vendor's centre, and was closed (close reason range) within 2 s of the
player standing 8.6 m away; reopened and moved away again, it closed the same way.

## A vendor or a container, never both

`ClientUISystem::SetGroundObject` (`0x5652B0`) keeps one ground object. Using a container outside the pack sets it at
the use, before its contents arrive, and closes the vendor (client only). Each vendor info (`0x566AB0`) sets it to 0:
the container's window closes and NoLongerViewingContents (`0x0195`) goes to the server. A pack of the player's own is
no ground object and leaves the vendor open. The native client does the same (#9637).

The ground object ends the same way, with `0x0195`, in three more cases, native's too (#9712):

- another container outside the pack is used: the open one closes at the use, not when the next one's contents arrive.
  The Use goes first (`0x589B90`), then the `0x0195` (`UsingItem`, called at `0x589BAE`);
- the server moves the container itself (`RecvNotice_ServerSaysMoveItem`, `0x564000`);
- the server answers anything with "Unable to move to object!" (`0x23`, `0x37` to `0x39`; `0x5728E8`).

A container that does not open (no openable bit, not a creature) sends its Use, prints `The %s is locked` and sets no
ground object, so a container already open stays open (`ItemHolder::AttemptSetGroundObject`, `0x588200`, from `UsingItem` `0x563D10`).

## Opening one does not open the Inventory

None of these windows' openings touches another panel: the vendor and container pages show in the environment panel
(`ui-env-panel.md`), the trade page likewise, and the Inventory (the backpack and paper doll) changes only by the
player's own toolbar button or key (`gmPanelUI::RecvNotice_SetPanelVisibility` `0x4BD380`, sent from the toolbar and
the panel buttons). So in Original View the Inventory stays as the player left it, open or closed, through any of these
windows opening and closing. Remastered keeps its deliberate convenience: a contextual window (vendor, container,
trade, salvage, housing) docks beside the Inventory and opens it for the time it is open (ADR 0046 P3-17a).

## Mattekar

- Native (`FAcNativeApproachRange`, `AcClientNative`): the vendor, the open container, a trade, and an unowned book
  with the cannot-pick-up flag each keep this check on their object (trade at 5 m, the others at their use radius).
  They first check one second after opening and then once a second through `FPlayerMovement::IsWithinObjectRange`
  (cylinders, scaled). The vendor closes with reason RANGE and
  nothing sent; the container closes with reason RANGE and sends `0x0195`; the trade sends CloseTrade. The book asks
  the viewer to close its current opening through its ordinary save-and-close path, so the viewer can send any
  editable draft before the opening is cleared. Outstanding replies still belong to the opening that asked for them.
  This preserves the measured library, loose item, and carried book outcomes. Housing keeps its existing 9 m check
  (`FAcNativeHousing::Tick`, each frame).
- UE: while Original View is presented, docking neither opens nor closes the Inventory, a new trade does not open it,
  and a targeted use's questions do not (retail asks nothing about a Protected or Favorite target; the client's own
  question is retail's dialog).
