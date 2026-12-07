# World animation playback phase

## Object creation and visibility

The normal server CreateObject path constructs the part array before applying
PhysicsDesc (VAs 0x5594B0, 0x514470, and 0x515A40). A Setup default
animation, when present, initially installs a cyclic clip covering all
frames at +30 frames per second (CPartArray::InitDefaults, VA 0x5194B0).
Motion table initialization can replace it with the table's default
cycle. When no table clips are playable, the core keeps the Setup
animation as a cycle with zero transition links. The first node starts
at its low frame for a nonnegative rate or
at high + 1 minus the float 0.0002 for a negative rate (VAs 0x526110
and 0x526880). The placement animation frame ID carried when there is no
MovementData refers to a separate Setup placement transform. Setting
that transform leaves the sequence cursor alone (VA 0x5255B0).

PhysicsDesc applies interpreted movement before entering the world.
Interpreted motion requested while the object has no cell drops links
after selection (VAs 0x528F70 and 0x529210).
A successful explicit enter-world (VA 0x516C70) drops outstanding links
again. Link removal (VA 0x5258A0) moves a cursor on a removed link to the
start of the surviving cycle, and leaves a cursor already on the cycle
untouched. Reentering visibility through the lost-cell path (VA 0x516D50)
resets the object's update clock via prepare-to-enter (VA 0x512A70) and
preserves the sequence. A same-instance CreateObject refresh updates the
existing object (VA 0x454D20) and applies newer motion through the normal
movement timestamp gate. It does not rebuild the sequence.

## Motion updates

Interpreted movement expands compact words with the retail command table
at VA 0x7C8AF0 before passing them to the animation selector. The table
has indices 0x000 through 0x19B. The low 24 bits equal the index, and
the high byte chooses the command category and attributes. The cycle
lookup masks that byte, while an incoming transition link's target is
keyed by the complete word. Open and Closed expand to 0x4000000B and
0x4000000C. Ready expands to 0x41000003. An absent sidestep or turn
remains zero. Server action stamps advance modulo 0x8000
(VA 0x5295D0), independently of the motion envelope's 16-bit stamps.
The shadow may begin observing an existing object midstream, so it
accepts its first observed action stamp and applies the wrap rule from
that point.

At an accepted update, a matching cyclic command with the same rate
sign keeps the cursor and scales the cycle rate in place. A replacement
keeps any currently playing link, discards the prior cycle, and appends
the selected links and cycle. With no surviving link the first appended
node starts at its bound. Boundary overrun is carried in seconds as
described in [animation-sequence.md](animation-sequence.md#cursor-and-hooks).

In the tavern capture, the door's motion table links Closed to Open with
animation 0x03000C20 at +30 frames per second and an authored range from
zero through the final frame. Open's steady cycle uses the same animation
and holds its last frame at rate zero. The first observed opening frame
(481714) is on the link at frame zero. Comparing only the animation ID
cannot distinguish it from the settled open cycle at frame 29.

## Clock and capture boundary

CPhysics::UseTime (VA 0x50A420) runs the world update once at least 1/30
second has elapsed on Timer::cur_time, and restamps without advancing
on clock reversal. Dynamic objects use their own update stamp
(VA 0x516810). Leaving the active distance pauses the cursor.
Reactivation restamps to current time (VA 0x510710), and therefore
does not catch up on the inactive interval. An elapsed time below the
minimum epsilon or above two seconds is restamped without advancing.
Long ordinary steps are split at 0.2 seconds, holding a final remainder
of at most 1/30 second for the next tick. CPartArray::Update (VA 0x5188E0)
widens the float substep to double before sequence advance, and the
sequence keeps a double cursor. The static animation pass (VA 0x5148F0)
waits for its own 1/30-second minimum, and advances the sequence without
a root transform for a static object marked as animating.

The existing stage 3 capture records render observations and their raw
message watermarks. It does not record the times of intervening physics
ticks or object activation. The outdoor recording starts at frame
473419, with the NPC already on its 33-frame idle cycle at cursor
16.573788. Its CreateObject is in the raw backlog from before the recorded
frame window; there is no phase in that wire record. The first sample is
a continuation of an earlier sequence, not evidence of a randomized or
offset starting cursor. Exact replay at that boundary needs the missing
advance history or an explicit initial snapshot for a continuation test.
