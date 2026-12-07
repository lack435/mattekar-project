# Housing presentation from inbound events

[Housing events](housing-events.md) covers the wire layouts. The injected
client's housing snapshots establish the presentation cadence and carry the
generation required by the existing retail action mailboxes.

- `0x0225` provides owned-house position, times, type, free maintenance and
  payments. `0x0226` supplies explicit no-house state. A transaction or the
  absence of an event cannot establish ownership. Hook visibility is local
  client state and stays in the retail envelope.
- `0x021D` provides the profile payload. The same marker can publish another
  generation when used again. Leaving its range clears ACTIVE locally without
  requiring a profile event. Retain that lifecycle and the action generation.
- `0x0257` version `0x10000002` provides access flags, monarch, guests and
  roommates. The reader carries the roommate count. Guest rows follow the
  retail snapshot's order, paired by IID with their wire rows. The bridge
  replaces bytes outside printable ASCII with '?' in displayed guest names.
- `0x0227` and `0x0228` update core ownership state. The bridge captures
  HouseData notices, so a rent delta can temporarily put the wire and bridge
  views at different values. Pair the projection with the matching bridge
  generation before presenting it. Use the bridge payload while it has no
  corresponding complete wire observation.

Keep player and bridge epochs, the observation frame and publication generation
from the paired retail envelope. A bridge reconnect or an invalid message ring
invalidates cached projections. A fresh seqlock publication is required to
replace the view if the writer is in the middle of an update.
Switching sources on the same publication retains that model update cadence.
Select `ac.DomainSource.Housing bridge` or launch with
`-MattekarHousingSource=bridge` to read the retail snapshots directly.

## Native marker session

The native viewer opens when an accepted `0x021D` matches the current marker
Use. A later profile for the same marker advances the generation. Closing or
leaving range keeps it dismissed until Use opens it again. A delayed payment
refresh can settle its payment after close or after the player uses a different
marker. The refresh leaves the current viewer selection alone in those cases.

The Slumlord handler (`0x4C9C30`) registers the object check with a 9.0 meter
threshold. `CPlayerSystem::CalculateObjectRangeChecks` (`0x5600D0`) calls
`ObjectsInRange` (`0x58CFD0`) with the cylinder flag set. The physics object
uses setup radius and height multiplied by object scale (`0x510270`,
`0x518BD0`, `0x518BE0`). The cylinder calculation (`0x5AA8A0`) subtracts
both radii from the 3D origin distance and uses the separation above the
lower cylinder's height as the vertical gap. When both gaps are positive it
combines them in quadrature. A missing object or a distance above 9.0 ends
the native interaction. Offsets span landblock boundaries.

Buy succeeds when a later profile for that property names the player as
owner. Maintenance succeeds when the same owner's matching profile advances
a paid row. House Data and rent updates drive the owned-property model
independently. A refusal notice (`0x0259`, via `0x5867E0`) refreshes the
still-open marker with Query Lord (`0x0258`), as retail does at `0x4C8BB0`.
ACE also returned `0x028B` with error 1160 and the required level as its text
on a below-level purchase. The native route settles that refusal the same
way. After 15 seconds without a matching confirmation or known refusal the
outcome is indeterminate, and the viewer requires a new profile generation.
