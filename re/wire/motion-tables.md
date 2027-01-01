# Motion tables and sequence selection

The engine-free motion selector consumes full command words and signed
rates. See [motion-messages.md](motion-messages.md) for the wire forms. Each
object has independent style, substate, substate rate, modifier list, action
order, and animation cursor. A DAT motion table can be shared by many objects.

## DAT record 0x09

The virtual motion-table unpacker (VA 0x524460) starts after the DID in the
little-endian record below. Each count is a u32. Pairs and motions are inline
in file order.

| Field | Type |
|---|---|
| MotionTable DID | u32 (type 0x09) |
| Default style | u32 full command |
| Style defaults | count, then pairs of u32 style and u32 default substate |
| Cycles | count, then MotionData records |
| Modifiers | count, then MotionData records |
| Links | count, then u32 source key and a counted MotionData list for each source |

MotionData (VA 0x527170) begins with a u32 key, u8 animation count, u8
behavior bits, u8 presence bits, and one byte of alignment padding. Then
come the listed animations. Each is an AnimData (VA 0x526A50) containing
u32 Animation DID, i32 low frame, i32 inclusive high frame, and f32 signed
frame rate. Presence bits 0x01 and 0x02 append f32 xyz velocity and omega
vectors respectively, in that order. Absent vectors are zero. Keep the
entire behavior and presence bytes. Retail overwrites padding with zero;
the bounded reader skips it. Later duplicate keys win because retail
prepends the entries to the lookup chains. The reader rejects incomplete
records and a wrong record type, and leaves the result empty on failure.

## Keys and link lookup

Cycle and style-specific modifier keys are `(style << 16) | (motion &
0xFFFFFF)` in u32 arithmetic. Modifiers fall back to `motion & 0xFFFFFF`.
For a link the outer key uses the same formula and the inner key retains
the full target command word.

The link finder at VA 0x5232B0 selects the forward orientation when neither
endpoint rate is negative. It tries the style/source bucket with full
target, then the style-only bucket with full target. If either endpoint
rate is negative, it probes the style/target bucket with full source, then
the style/source bucket with the style's full default substate. The finder
returns the matching record; the caller assigns its rate.

## Sequence selection

Default initialization (VA 0x523C40) looks up the table default style's
default substate and cycle, sets a unit substate rate, and loads that cycle
as a new sequence. The returned transition count is the authored cycle
count minus one. A table without that style default or cycle cannot
initialize the selector.

`CMotionTable::GetObjectSequence` (VA 0x523400) starts with a zero
transition count and rejects a state with zero style or substate. Its
request categories, in order, are style (bit 0x80000000), cycle (bit
0x40000000), action (bit 0x10000000) and modifier (bit 0x20000000). Turn
and sidestep can be both cycles and modifiers. A rejected cycle or action
can fall through into the modifier path when that bit is also set.
An ordinary style-default request is a no-op when the current substate
is itself a modifier. The cycle stop path bypasses that early return.

When adding a MotionData record (VA 0x523000), retail replaces the
sequence's velocity and omega with that record's vectors times its rate
and appends available animations in listed order after scaling their
rates. A missing animation implies no node. Animation admission (VA
0x526960) uses the last frame for a negative or out-of-range bound, then
raises high to low if reversed. The core also skips zero-frame animations.
Each successful append sets the last appended node as cyclic and starts a
new cursor only if there is no current node. Its starting cursor is low
for nonnegative playback, or high + 1 - 0.0002f for reverse playback.

A sequence replacement (VAs 0x525950, 0x525A40) clears the physics vectors
and removes the cyclic node. If it was current, the previous link becomes
current at its ending cursor (high + 1 - 0.0002f for forward, low for
reverse). Existing queued links stay queued. The replacement attaches the
new links and loop in order. If no new node is added, the surviving tail
is cyclic. Link counts are based on authored entries even when a requested
animation is unavailable.

### Style

A request for the current style succeeds with no sequence change. A new
style needs a style-default entry and a cycle for that default in that
style. Before replacing the loop, queue these records, skipping missing
links, at the requested rate:

1. Current substate to its style default, if different.
2. Current default to the requested style.
3. If that direct style link is missing, use current default to table
   default style, then the table default substate to requested style
   instead. These lookups use positive unit rates.
4. New style's default cycle.

On this path the style change's transition count is the sum of the added
records' authored animation counts minus one. The default cycle's
behavior bit 0x01 clears active modifiers. Surviving modifiers are
reapplied in the new style.

### Cycle and rate changes

Look up the requested cycle in the current style, then in the table
default style. Behavior bit 0x02 requires that the previous substate is
either the requested cycle or the current style's default (VA 0x523260).

If the cycle command is unchanged, both rates have the same sign and the
sequence contains animations, keep the cursor and change the cyclic rate
in place. When the old rate magnitude exceeds 0.0002f, multiply the
existing cyclic frame rate by new/old. If the old rate is at most the
threshold and the new magnitude is strictly below it, scale by zero;
otherwise leave the cyclic rate unchanged. Subtract the old scaled cycle
velocity and omega, then add the new scaled vectors. Return zero links.

For a replacement, bit 0x01 of the new cycle clears active modifiers.
Look up a direct link from previous substate to requested cycle. When
missing or reversing sign, try the route through the current style's
default substate. If that route's outgoing link exists, its preceding
link (if any) uses the old rate and its outgoing link uses the new rate.
When only one link is found, use the new rate, except negate a positive
new rate when the old rate was negative. After the links, add the new
cycle with the requested rate and update the remembered command and rate.
When leaving a modifier substate for a different non-default cycle,
retain the previous modifier for reapplication. As with styles, the
transition count is authored animation count minus one (u32 arithmetic).

### Actions and modifiers

An action needs the current style's current substate cycle. If the link
from that substate to the action exists, queue it at the action rate and
restore the same cycle at its existing rate. If no direct link exists,
both the link to the style default and the link from that default into
the action are required. Queue the first at unit rate, the action link at
the action rate, and an optional link from the default back into the
substate at unit rate. Then restore the substate cycle. The returned
transition count omits the restored cycle and the action enters the
motion-state FIFO. Sequence timing and completion consume that FIFO.

A modifier needs a current cycle whose behavior bit 0x01 is clear and a
matching modifier record. Its animation list is ignored on this path.
Its velocity and omega add to the sequence at the requested rate. For a
new rate on an existing modifier, subtract its previous contribution
before adding the new one. Removing a modifier subtracts its last rate.
Retail uses a head-inserted list. During replacement, VA 0x522E30 copies
it to count iterations, but pulls the live list's head on every iteration.
An accepted modifier re-enters at the head, so with two modifiers the same
head can contribute twice while the other stays registered. A modifier
with no matching record is dropped.

A reapplied modifier that is also a cycle takes the cycle again when its behavior bit 0x02 is clear, and puts the
substate it replaces back on the list. With two such cycles each takes it from the other, and retail (VA 0x523400,
0x522E30) recurses without end. Four tables of the end-of-retail DATs allow it: 0x090001FE (Frozen Gearknight, Ordas Myr:
both turns), 0x090001A9, 0x0900020F and 0x09000230 (turn and sidestep). The core leaves the last one chosen in the
cycle and adds the other's motion only, as the tables with bit 0x02 do.

The ordinary modifier path emits no
links and keeps the animation cursor.
