# Motion interpretation

The native motion interpreter operates on full command words. See
[motion-messages.md](motion-messages.md) for the raw and interpreted wire forms.
The interpreted wire form already carries the chosen movement and uses compact
indices. Its rates bypass raw command adjustment.

## Raw movement and the Run key

`CMotionInterp::apply_raw_movement` (VA 0x5293F0) copies the style unchanged
and independently adjusts the forward, sidestep, and turn command/rate pairs
in that order, using each lane's hold key. An inactive command is zero. The
copy preserves its rate; consumers use the command as the activity gate.
This refresh copies no action nodes. Actions and contact affect playback at
the interpreter's dispatch boundary, after the raw lane conversion.

`CMotionInterp::adjust_motion` (VA 0x528C20) returns the original pair when
the attached weenie disallows movement, or the input command is RunForward.
Otherwise it normalizes directions using the following rules.

| Raw command | Adjusted command | Rate adjustment |
|---|---|---|
| WalkBackwards (0x45000006) | WalkForward (0x45000005) | multiply by -0.65 |
| TurnLeft (0x6500000E) | TurnRight (0x6500000D) | negate |
| SidestepRight (0x6500000F) | SidestepRight | multiply by (3.12 / 1.25) * 0.5 |
| SidestepLeft (0x65000010) | SidestepRight | negate, then use the right multiplier |
| Other | unchanged | unchanged |

The constants in the table are floats. At 0x528C92 the x87 divides and
multiplies the sidestep factor without storing a rounded intermediate.
The normalized rate is stored as a float before run adjustment.

A lane's hold key Invalid (0) inherits the current hold key. None (1)
explicitly walks. Only Run (2) applies the run adjustment below, after direction
normalization. This order means positive WalkBackwards input stays a negative
WalkForward when Run is held, and negative WalkBackwards input becomes positive
RunForward. Style and unknown command words pass through.

`CMotionInterp::apply_run_to_command` (VA 0x5287F0) chooses the run rate once
from the weenie's successful query, the interpreter's cached rate on query
failure, or 1 for an absent weenie. The fallback initializes to 1. The
interpreted refresh (VA 0x529210) remembers the forward speed of RunForward
before applying movement. MoveTo input can also set the fallback.

| Adjusted command, Run held | Result |
|---|---|
| WalkForward | Promote to RunForward if the unscaled rate is strictly positive, then multiply the rate by the run rate |
| TurnRight | Multiply the rate by 1.5 |
| SidestepRight | Multiply the rate by the run rate, then clamp to [-3, 3] |
| Other | Keep the pair |

The promotion test at 0x5288A6 excludes both zero signs and unordered
comparisons. The clamp at 0x52884E leaves unordered products unchanged.

`CMotionInterp::set_hold_run` (VA 0x529780) compares the requested boolean
with whether the current hold key equals Run. On a change it writes None or
Run and reapplies current movement. Retail's `apply_current_movement` (VA
0x529480) only dispatches once initialized with physics. It selects the raw
path when physics movement is autonomous and the weenie is absent or locally
controlled. The core exposes raw reapplication for a caller that has selected
that path. The raw command words, per-lane hold keys and rates are preserved
so toggling run does not accumulate multipliers.

## Run skill and burden

`MovementSystem::GetRunRate` (VA 0x6B1820) accepts a burden ratio, a signed
effective skill value, and a float divisor. The retail player query (VA
0x593570, call at 0x59371E) passes divisor 1; the core's skill helper models
that call. The query reads skill 24 (Run) and includes qualities and
enchantments in the input it supplies. Callers supply the resolved effective
skill and burden ratio, or omit the rate when their weenie query fails.

`EncumbranceSystem::LoadMod` (VA 0x4FD810) supplies the load modifier. It is
1 below burden 1, `2 - burden` from 1 up to 2, and 0 at or above 2.
When the effective Run skill equals exactly 800, the result is 4.5 regardless
of burden or divisor. Otherwise the rate is
`(((skill / (skill + 200)) * 11 * loadModifier + 4) / divisor) / 4`.
The core computes the unspilled terms with double intermediates, and the
observable rate is float.
