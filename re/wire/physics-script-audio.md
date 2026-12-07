# PhysicsScript sound hooks

In Shoushi, stock delivered the following cues after
`SmartBox::HandlePlayScriptType` (0x4520B0, 0xF755). A passive trace of the
physics object's typed script call, the script manager enqueue, and the sound
hook execute matched each row to one played wave on the same caster.

| Outcome | Script type | Intensity observed | Resolved script | Hook | Played wave |
| --- | --- | --- | --- | --- | --- |
| Flame Bolt VI fizzles | 0x51 | 0.5 | 0x33000103 | SoundTable, type 94 | 0x0A000259 |
| Lifestone Recall has no link | 0x0E | 0.4 | 0x3300002B | SoundTable, type 82 | 0x0A00024E |
| Heal Self I restores health | 0x1F | 0.05 | 0x33000096 | SoundTable, type 86 | 0x0A000266 |
| Level advances | 0x8A | 1.0 | 0x330006F7 | SoundTweaked, probability 1, volume 1 | 0x0A000271 |

Intensity selects the script from the object's DAT script table. The cast
wind-up sounds come from animation hooks. A successful Flame Bolt VI in the
same trace did not enqueue the fizzle script. The recall cue also occurred
with no teleport. An XP grant that cleared vitae without advancing the level
produced no level-up wave. A grant that advanced several levels produced one.

The sound hooks run when the resolved PhysicsScript reaches each authored
time. SoundTable resolves the target object's SoundTable and uses that
entry's probability and volume. Sound plays a wave by ID. SoundTweaked also
supplies its own probability and volume. These are the same hooks used in
[animation sequences](animation-sequence.md). The traced playback did not
enter through the separate [0xF750 SoundEvent](physics-messages.md) handler.
Combat notices and level updates need no sound inference.

Native reads the timed hooks from the installed portal DAT after resolving a
script. A second script on the same object starts after the first script's
duration, including silent hooks. The next movement update plays due hooks
through the existing positional sound ring. Pending hooks belong to the
object instance and are discarded when it disappears or the character exits.

## Placed objects

These sounds start from the placed object's installed Setup default script.
The startup script can play a sound itself or call another script. In
Shoushi, the stock client repeated both of these programs from CallPES
without a fresh server dispatch:

| Placed object | Setup | Default script | Repeating script | SoundTweaked wave | Volume |
| --- | --- | --- | --- | --- | --- |
| Fountain | 0x0200027F | 0x3300078E | 0x3300078D | 0x0A0003D9 | 0.5 |
| Mannikin Foundry Portal | 0x020001B3 | 0x3300067A | 0x330006DA | 0x0A00038E | 0.05 |

Both repeating scripts play their wave at time zero with probability 1 and
call themselves at 2.7 seconds with pause zero. The fountain root calls its
first child at time zero. The portal root plays its first wave before
queuing the child. Stock timed calls execute on the same physics object
and use the listener's distance when the next sound starts.

Native starts the installed default sound program once per resident placed
object instance. The first movement update can start objects received
during login, after the DATs are ready. It uses the same queue for each
owner's default and server-requested scripts. A zero-pause CallPES appends
its child immediately. With a nonzero pause, a randomized wait can enqueue
the child after the current update's hooks. Despawn or removal from world
placement retires that owner's loop. Positional attenuation applies at each
repeat while it remains resident.

### Client-local placements

Stock also runs the Setup default script for an authored static placement
that has no network object id. In Shoushi, row 87 (zero based) in landblock
info `0xDA55FFFE` places Setup `0x020005EC` at
`[89.598, 112.787, 20.005]`. Stock executes the timed hook with physics
object id zero. Its default `0x33000711` plays wave `0x0A000341` at time zero
with probability 1 and volume 0.1, then calls itself at three seconds.
The nearby networked Fountain has a separate Setup and wave.

Native uses the resident DAT placements for local scripts. When the player
is in an interior cell, an interior source must be in that cell or in its
authored potentially visible set (the low cell ids in the same landblock).
Collision residency includes more rooms than this set. Reevaluate admission
on an indoor cell change even within the same landblock. A placement that
remains admitted keeps its script clock. Leaving the admitted set retires the
queue, and reentry starts the default script again.

At `0x00070156 [79.68, -70, 0.005]`, stock reported no dispatches and its
process output was silent in certified emitting mode. The original Native
path played four overlapping local loops. DAT records `0x000701E7`,
`0x000701E8`, `0x000701F1`, and `0x000701F2`, each row 4 at Z 12, give the
two `0x0A000341` and two `0x0A00034A` sources. None is in `0x00070156`'s
visibility list. Stock's direct upstairs visit ended in a client crash, so
that visit did not qualify as a positive control. The outdoor Shoushi row
above supplies the stock control for `0x0A000341`.

The record id and row index identify each local placement, including multiple
copies of the same Setup. Its DAT pose supplies positional gain and pan. The
sound ring carries object id zero for these placements.

## Positional listener

In gameplay, SmartBox's viewer update (0x452C80) sends the same settled
viewer Position to SoundManager (0x550FD0) and to the scene camera. The
SoundManager keeps a copy of the viewer's cell, origin and frame rotation.
The positional play wrapper (0x550D80) reads that copy when a sound starts.
Distance uses the source and viewer origins in three dimensions. Pan uses
the viewer's ground-plane heading (its local +Y axis) and the source bearing.
Below five metres the positional play uses the authored level and no pan.
At five metres inverse-square attenuation is still unity and pan can apply.
Centered interface cues bypass the positional wrapper.

At the Mannikin Foundry Portal in Shoushi, the stock player at
`0xDA5501E7 [96.147, 134.950, 14.805]` faced north. The settled viewer was
`[96.147, 132.197, 17.130]`. For wave `0x0A00038E` at authored level 0.05,
the live attenuation call measured 7.223 m and returned -32 dB. Measuring
from the player's physics origin gives 4.064 m and -26 dB.

Native Original View supplies the pose of its own rendered camera to the
positional mixer before it admits sounds to the ring. Camera positions are
expressed relative to the player's landblock so the same offset calculation
works across landblock boundaries and for dungeon coordinates outside a
landblock's outdoor square. Native drops that listener on a teleport or a
character change and falls back to the player until the viewer is available.
