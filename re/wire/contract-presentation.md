# Contract journal presentation from inbound events

The tracker formats and update rules are in
[Contract tracker events](contract-tracker-events.md).

Pair the core tracker IDs, stages and the two wire times against a complete,
non-overflowing retail journal publication for the current player. The
retail journal supplies display order, catalog metadata, receipt time,
the client clock, and the action epochs and generation. The existing
retail action path reconciles against those generations.

A full table replaces the previous trackers. A single update can project
once its known rows match the complete retail journal. An unobserved empty
journal still uses the bridge, including when the server omits the empty
login table. A mismatch or unavailable publication also uses the bridge.
Changing sources at the same publication keeps the model update cadence.

The paired projection is the default. Select `ac.DomainSource.Contracts
bridge` to read the retail journal directly.
