# Native world publication

The native session consumes the complete inbound transport messages while a
selected character is entering or in the world. The same state reducer is
used by the retail shadow. The wire layouts, timestamp rules and retail
handlers are recorded in [CreateObject](create-object.md),
[position updates](physics-messages.md) and [shadow state](shadow-state.md).
The adapter projects those existing message layouts into the world frame.

| Frame field | Decoded source |
|---|---|
| Object and player identity | CreateObject key, with the confirmed session character also required to match the model's player |
| Cell, origin and quaternion | Latest accepted PhysicsDesc position or PositionPack in landblock space |
| Setup, scale, placement and class | PhysicsDesc and PublicWeenieDesc, with placement updated by PositionPack |
| World eligibility | A nonzero cell, a setup and a finite pose at positive scale. Accepted pickup and parent events remove the old world placement. Inventory and parented placements need separate attachment data |
| Creature, door, portal, lifestone and vendor | Public item type bits 0x10 (creature) and 0x10000 (portal), description bits 0x1000 (door), 0x4000 (lifestone) and 0x200 (vendor) |
| Hidden and missile | PhysicsState bits 0x20 (no draw), 0x4000 (hidden) and 0x40 (missile) |
| Texture and mesh overrides | ObjDesc compressed texture and part IDs. The in-process appearance companion keeps each texture change by part and source texture. The legacy frame carries only texture replacements that agree across the object |
| Palette shifts | Composed DAT colors and references only for parts with a matching original palette; see [native-object-palettes.md](native-object-palettes.md) |
| World discontinuity | The player's accepted PhysicsDesc or PositionPack teleport stamp. An epoch change cuts the presentation history |

The native reader first publishes the player, then the available world objects,
with the existing frame capacities and truncation flags. It stays out of world
until both entry and the player's pose are available. It delivers an empty
frame when entry has not completed or the session is closing or absent.

Object transforms use the shared native movement predictors. Physical held
objects carry the paired attachment frame described in
[native-held-objects.md](native-held-objects.md). Feature-specific specs describe
the other native channels and their remaining boundaries.
The UE follow camera and world-origin rebase use the native player pose.

The native rig and paper doll resolve each texture replacement by the owning
part and source texture from the same published frame. Textured rig parts
can replace slots independently while sharing their default material.
A palette shift uses the replacement's index map on that part. A later
ObjDesc can change or remove a part's replacement without replacing the
actor. The native Barber preview keeps the same part keys in its provisional
ObjDesc. Legacy readers still consume the object-wide overrides.

The reducer can defer physics events until their target objects and instances
exist. Its first-frame diagnostics distinguish this from a missing admission.

## Startup diagnostics

`LogAcNativeStartup` labels the roster and first player-frame summaries with
one process-local attempt number. Times are milliseconds from login start.
An unset milestone is shown as -1. A sequence-zero provisional ACK does not
count as confirmation. Receive groups 0, 1 and 2 are the configured login port,
that port plus one, and other ports. A failed login includes rejection counts
and up to eight header samples.

Player-frame tracking starts when Enter is accepted by the local session.
`queue10` counts admissions before the SmartBox dispatch gate. A missing
frame after five seconds in world produces a warning with up to twelve
selected-player message samples, followed by one recovery or close summary.
A sample uses the admission ordinal, so its queue and reduction can be
correlated independently of Decal. Decode values 0, 1 and 2 mean unknown,
malformed and decoded. Disposition values 0 through 3 mean no dispatch,
dispatched, deferred and obsolete. Compare the wire position stamps with
the post-reduction shadow stamps when a dispatched update left placement
unchanged. The placement bits indicate object, position, cell and setup.
