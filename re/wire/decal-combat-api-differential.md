# Decal combat abort lookup

The installed VTank requests two private Hooks values before its combat loop.
Public SDK metadata and stock call-boundary observations establish this small
process-local contract. Plugin and server implementation bodies are not inputs.

## Lookup and receiver

Use the slot-3 interface described in
[the skill receiver contract](native-decal-skill-receiver.md). Both keys return
S_OK and one process-local 32-bit word:

| Key | Meaning | Observed stock word |
| --- | --- | --- |
| `0e287bb4b483917ff6a8183b989002fe` | AbortAutomaticAttack callback | `0x0056BBD0` |
| `0dce56812beda3840a566ebca2c1c568` | Address of a one-pointer receiver slot | `0x0087166C` |

The consumer reads the slot at offset zero and passes its contents in ECX to
the callback. There are no stack arguments. The stack advances by the return
address only; the return type is void. Incidental EAX/AL values are not a
success flag. The independently observed cancellation behavior is specified in
[native combat actions](native-combat-actions.md).

A guarded stock slot and receiver alias observed the slot read, callback entry
and return, with no consumer receiver-field access. The original callback ran
once on the original receiver. This supports an opaque receiver for this path;
it does not establish any general client combat-object layout. Do not add
receiver fields, child pointers or vtables without another measured consumer.

### Requested attack power

A second consumer is measured: installed VTank also writes the UI-requested
attack power through the same receiver, as a 32-bit float at receiver offset
`0x4C`. The stock receiver held `0.5` there before VTank's first write (stock
Begin and a stock attack comparison, #7018). That is the only receiver field
this contract adds; everything else in the receiver stays opaque.

### Melee attack request

VTank's melee loop resolves two more keys and calls them on the same receiver
(#7033):

| Key | Meaning | Observed stock word |
| --- | --- | --- |
| `2e07193fd6eb536115a4be44860eb829` | Set the requested attack height | `0x0056D640` |
| `fe0a10f2f1fae4c7d48f1d508eb673ae` | End the attack request | `0x0056CE30` |

Both are thiscall: the receiver in ECX, stack arguments popped by the callee,
void return. Set takes one 32-bit height (1 high, 2 medium, 3 low). End takes
the height and a 32-bit float release power. Pressing a combat-bar height
button does the same in stock: Set on press, End with `-1.0` on release
([the combat bar](../offsets/combat-bar.md)). A release power of `-1.0` is the
ordinary release; in the ordinary interface the attack goes once charged to
the requested power at `0x4C`.

The installed VTank's sequence, read from its own metadata, is: write the
requested power at `0x4C`, call Set with the height, then call End at once
with the same height and `-1.0`. It never passes an explicit release power.

A sim-only stock run (private, `Y:\AC\Reports\7033`) qualified the ordinary
interface with a generated short sword and drudge: Set(2) then End(2, -1.0) in
the same game tick returned at once and sent exactly one targeted melee attack
(`0x0008`) at the fresh target, height 2, power 0.5 (the requested power). With
the target gone and nothing selected, the same calls sent nothing. The advanced
interface (player option 12) is not yet measured.

## Native melee request

The two keys return authored thiscall-compatible entries, validated against
the owned receiver like the abort callback; a foreign receiver or a call
without a described player does nothing. Set submits AttackRequestBegin
(action 42) with the height and the receiver's requested power at the call;
End submits AttackRequestEnd (action 43) with the height and the release power.
These are appended in action-channel version 22; request and ring layouts are
unchanged.

The native worker validates player and session, a height of 1 to 3 and the
reserved words. Begin's power must be finite in [0, 1]; it becomes the
session's requested power first, whatever happens to the press, as the
plugin's write to the receiver does in stock. Begin then applies the ordinary
combat Press with that height, which reports Refused when the press is
refused (out of combat, no target, an attack still in progress) and posts no
notice. End supports only `-1.0` and applies the ordinary Release, as a
combat-bar release does. In the ordinary interface the attack goes once
charged to the requested power, at the height pressed, whether or not a combat
step ran between the two requests. Begin and End are separate requests, so in
the advanced interface the attack goes at whatever charge built between them
(at most a session tick, near zero); stock's advanced result is unmeasured, so
this is a documented gap, not a parity claim. An explicit release power is rejected as
InvalidArgument: no measured consumer passes one. Every outgoing message is
the native session's ordinary melee attack; the plugin host authors none, and
ordering against an abort follows the order the plugin calls them in, since
all three apply in arrival order on the session worker.

## Native projection

The callback key returns an authored x86 thiscall-compatible function. The data
key returns a stable host-owned one-pointer slot containing the address of a
host-owned receiver: zeroed bytes through `0x4B` and the requested-power float
at `0x4C`, initialized to `0.5`. A plugin's write to that float reaches
gameplay only through the melee request below, which carries it at Set. Keep the slot and receiver stable for the Hooks lifetime,
including character changes. Validate receiver identity without dereferencing
an untrusted pointer. Foreign/null receivers and calls without a described
player do nothing.

The callback submits the typed AbortAutomaticAttack request to the active
native session. All argument words are zero. This is appended action 18 in
local action-channel version 11, the version that introduced it. Request/reply
layouts and the message ring layout are unchanged; the x86 host and native
session must use the same current version (22). The session's independent
command endpoint carries that version as well.

The native worker validates player/session identity and every reserved argument,
then applies its existing combat Cancel input. Idle cancellation sends nothing.
Waiting, building, reply-pending and active-swing states follow the ordinary
CancelAttack rules; no attack message is authored by the plugin host. The void
callback logs a transport or refusal failure rather than inventing a result.
No retail executable bytes or client object graph are projected.

## Observation and acceptance boundary

The source-only diagnostic recorder forwards each intercepted public method
once with unchanged arguments/results and preserves the same exception object.
Its sole hosted-desktop exception rejects Hooks.SetCursorPosition with
E_ACCESSDENIED and records the refusal. Such a refusal invalidates a matched
control. Stock controls remain hidden and sim-only, with no rendering,
navigation, desktop input, cursor or foreground actions. Raw captures stay on
the private LAN report share; issue comments link their directory.

Attribution uses managed assembly identity, excluding the observer's own calls.
COM, managed cache, generic lookup and direct-pointer coverage must be stated
separately. Inlined calls can bypass a managed entry tap, and first-access page
monitoring is not a complete field inventory. Different target IDs, process
addresses or scheduling alone are not return-value defects. Restore the
observer, registry flags and settings after each control.

The lookup and callback parity are useful independently of automatic combat.
Matched controls resolve both native keys and preserve the host through the
macro, but VTank's automatic attack-spell selection still differs. Successful
lookup does not close that failure; record the next actual input/return
divergence before extending this boundary.
