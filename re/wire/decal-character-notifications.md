# Decal CharacterFilter notifications

The source-only observer compared the installed Decal Adapter on rendered stock
with native in Arwic, using generated characters. The installed Filters type
library supplies the COM identifiers and argument types below. The native host
updates its shadow state before notifying a plugin; the callback can read the
new getters. No event predicts a server result from a hook's return value.

| Adapter event | Filters dispatch and arguments |
| --- | --- |
| ActionComplete | 5, no arguments |
| StatusMessage | 6, signed 32-bit status code, BSTR argument |
| ChangePortalMode | 8, EnterPortal=0 or ExitPortal=1 |
| ChangeEnchantments | 9, Add=0 or Remove=1, IEnchantment |
| ChangePlayer | 10, Skill=0 or Statistic=3, integer stat identifier |
| ChangeVital | 11, Health=2 / Stamina=4 / Mana=6, signed change |
| ChangeExperience | 12 (ChangeXPS), Total=0 / Unassigned=1, signed change |
| SpellCast | 15 (CastSpell), Targeted=1, spell identifier, target identifier |

## Vital, skill and integer changes

Stock reported current-vital decreases and increases as deltas, including
Health -19, Stamina -39 and Mana -99 after harming a 20/40/100 character.
Regeneration and healing report positive changes. Current-vital changes are
separate from a maximum-vital or attribute change; changing a maximum alone
does not imply a current-vital delta.

Normal casts reported ChangePlayer(Skill, 31/33/34) with accepted skill data.
Age (125), combat mode (40), burden (5) and level (25) used Statistic and the
integer quality identifier. Native emits the observed notifications when the
corresponding reduced value changes. A stale rejected update cannot produce a
change; initial description loading is covered by Login, not live notifications.
Other ChangePlayer classifications are not established by this comparison.

The hooks CombatMode getter reads the current player integer quality 40 when
present, including during LoginComplete. Stock reports Peace (1) immediately
after entry; no stance request is needed to initialize the getter. The existing
cache is only a fallback before that authoritative quality is available.
An absent or zero mode after a character description uses retail's Peace (1)
default; zero remains the pre-login value. The generated native login omitted
an explicit Peace quality, so this default is needed as well as live updates.

## Experience

Total and unassigned experience are the existing 64-bit qualities 1 and 2.
The callback's Amount is an ABI-sized signed 32-bit delta, not the new total.
Stock grant 1000 reported +1000 for each, and normal casting reported -25 for
unassigned experience. A grant of 2147483649 reported -2147483647 for each:
the callback retains the low 32 bits, interpreted as signed. The underlying
64-bit getters retain the full new value. Delta arithmetic must not overflow
signed C++ arithmetic.

## Enchantments

Strength Self I reported Add with spell 2, layer 1, family 1, modifier key 1,
mask 0x02009001, adjustment 10 and duration 1800. Refreshing the same effect
reported Add again, including when the fields were otherwise identical. Add
notifications therefore follow accepted update records rather than only changes
in list membership. A batch update reports its effects in wire order.

Dispel reported Delete while the event's removed IEnchantment remained readable.
The host retains that old record for the callback after updating registry
membership. See [the getter projection](decal-character-enchantments.md).

## Completion and casting

### Server status messages

Stock raises `StatusMessage` before the inbound filter callbacks for
`F7B0/028A` (WeenieError) and `F7B0/028B` (WeenieErrorWithString).
The code comes from the payload. The bare form carries an empty BSTR and
the parameterized form carries the supplied narrow-text argument widened
as Windows-1252. Observed examples are the Academy refusal (1373, empty),
and the channel-join notice (1307, room name). The existing chat projection
and the packet's `MessageProcessed` follow their own callback paths.

### Portal lifecycle

On stock, an inbound PlayerTeleport (`0xF751`, with a 16-bit teleport stamp)
raises EnterPortal before EchoFilter.ServerDispatch for that packet. Two
generated-character teleports observed stamps 1 and 2, each with one callback.
EnterPortal preceded the later rendering tick that set the client's
teleport-in-progress flag. It is not driven by a timer or a guessed visual state.

ExitPortal follows EchoFilter.ClientDispatch of the outgoing LoginComplete
action (`0xF7B1/0x00A1`). The stock portal state machine sent the acknowledgment,
cleared teleport-in-progress, and then the public callback arrived. Initial
entry also raises ExitPortal after LoginComplete, even when there was no initial
EnterPortal callback. Later teleports raise EnterPortal and ExitPortal without
repeating LoginComplete.

The native movement owner already queues the same acknowledgment when its
TeleportHold completes. The host projects the accepted inbound and outgoing
records at these boundaries: EnterPortal before the inbound Echo, initial
LoginComplete before the outgoing Echo, and ExitPortal after that Echo. It does
not issue an acknowledgment, release a hold, or predict completion itself.
Unrelated messages cannot complete a portal. Completion records retain their
32-bit action sequence: repeated or older sequences cannot complete a newer
transition. Sequence comparisons allow unsigned wraparound. Repeated or older
teleport stamps cannot reopen a completed transition. A character reset clears
both histories and this event state.

The paired public callbacks, packet records, installed COM metadata and read-only
transition probe are retained privately under
`Y:\AC\Reports\6765\20261203-stock-portal\`. No client or plugin implementation
source was used for this projection.

### Action completion

The server's UseDone (0x1C7) raises ActionComplete once, for success and failure.
The rendered stock failure control was Heal Self I after harmself: outgoing
targeted spell 6 to the player, followed by UseDone error 0x401 and ActionComplete.
A synchronous hook return alone is not a completion.

An accepted outgoing targeted cast (0x4A) raises SpellCast before ClientDispatch,
using the actual encoded spell and target. For example stock resolved Heal Self I
to the player even when the hook's requested target was an item. The notification
reports the outgoing request; a later failure does not remove it. Unknown or
unusable casts that emitted no outgoing action raised no SpellCast. Untargeted
casting remains outside this observed slice.

These observations use installed ABI metadata and traffic/callbacks only, without
server implementation material.
