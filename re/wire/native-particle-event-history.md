# Native particle event history

`ac.ParticleNativeStats events [N]` reports the newest N retained events as
JSON in sequence order. The default is 64. The history holds 256 events.
When full, recording replaces the oldest entry. Queries are read-only and
report how much history is retained and how many older entries were overwritten.

Record operations executed by Native session and placed-object particle
programs: `create`, `create_blocking`, `stop`, `destroy`, and `owner_retire`.
A blocked or rejected create produces no event. Stop and destroy apply to
existing emitters. A program retirement has one owner event. A particle that
ages out in an emitter is part of its simulation, outside this event history.

Each record carries the sequence, operation, owner object ID, setup ID,
source script ID, emitter ID, emitter-info ID and event-time owner pose.
Emitter rows also carry the emitter component pose; owner retirement uses
zero for the emitter fields. Positions use the owner cell's landblock-local
AC metres, with the Unreal world-origin rebase included. Rotations use AC
WXYZ, as in the existing particle census. Query formatting allocates JSON;
recording only stores fixed-size event data.

History belongs to the Native world entry. Replacing the bridge or entering
another world clears it, as does logoff. Retired owners from an earlier
entry cannot write into the next entry's history.

`ac.ParticleNativeStats` keeps its existing census values and reports the
placed-program owner count separately as `placed_owners`. The exact owner
query and the existing stock particle ring remain available.
