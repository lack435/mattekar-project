# Native combat mode and attack requests

See [magic and combat messages](magic-combat-events.md) for the action and
event payloads. This note records the retail checks and power timing that
precede TargetedMeleeAttack, TargetedMissileAttack and ChangeCombatMode.

## Retail checks

The combat toggle uses the held equipment in GetDefaultCombatMode
(`0x56C050`). It first looks at the melee, missile and two-handed weapon
locations (`0x02500000`). A weapon with combat use 2 selects missile.
Other weapons select melee. When only the held slot (`0x01000000`) is
occupied, a caster (`ItemType & 0x8000`) selects magic. An empty hand
selects melee. Other held items cannot select a default combat mode.

CompatibleCombatMode (`0x56B2C0`) separately checks the equipped
locations. Melee requires the melee or two-handed slot, or none of the
combat weapon and held slots. Missile requires the missile slot. Magic
requires the held slot. SetCombatMode (`0x56CB80`) ignores an unchanged
mode, tests equipment, refuses in portal space and defers the request
until motion is ready. The server can change the mode with the player's
integer quality `0x28`.

PlayerInReadyPosition (`0x56C570`) checks the **current** combat mode.
Peace and magic require zero pending physics motions. Melee queries Combat
Style (integer `0x2F`, default `0x19`) and loads the combat maneuver table
(DID quality 4). The table must load. Outside attack preparation, melee
also requires zero pending motions. Missile requires the Ready forward
command `0x41000003` and a ready style. The byte table at `0x56C750`
(indexed by style - `0x8000003F`) accepts six: bow `0x8000003F`,
crossbow `0x80000041`, sling `0x80000043`, thrown weapon `0x80000047`,
atlatl `0x8000013B` and thrown weapon with a shield `0x8000013C`.
Missile mode changes also check pending motions.

GetAttackTarget (`0x56B630`) resolves the selected object, rejects an
owned object and substitutes its physics parent when present.
ObjectIsAttackable (`0x56B340`) tests the creature item type. The free-PK
flag on either participant permits the attack. Otherwise a creature
must advertise the attackable flag and have no pet owner. A player
requires matching PK or PK-lite flags (bits 5 and 25 respectively).
Standard combat requires a selected attackable target before building.

## Power timing and results

StartAttackRequest (`0x56CD90`) starts the manual request.
AttemptStartBuildingAttack (`0x56C850`) starts the charge clock when
the current mode is ready. GetPowerBarLevel (`0x56BB20`) clamps the
elapsed fraction to [0,1]. A dual-wield style (`0x80000046`) uses
0.8 seconds. The other styles use one second.

EndAttackRequest (`0x56CE30`) uses the level at the release in advanced
combat. In standard combat it takes the larger of that level and the
slider. A key held until the charge passes the slider (melee power or
missile accuracy) sends at once at the charge reached, up to 1.0 at a
full build; nothing goes while the key stays down. A quick release short
of the slider keeps building and sends at the slider power when the
clock reaches it (UseTime, `0x56CF40`). After a charged send, stock
sends a second order with the same target and height at the slider at
once. ACE queues the latest power for the repeat. On GDLE the immediate
pair can stall the swing, including when retail sends both orders in one
datagram (#7591). Native sends the melee charge first. For Repeat Attacks it
queues the slider on CommenceAttack or on ACE's first melee swing motion,
which sets a forward command and sticks to its target. GDLE sends a
one-shot motion action and leaves the forward command Ready. Native
restores the slider on successful AttackDone in that case. When a charged
release is sent during a server repeat, the already active swing completes
before native uses the next swing's reply to restore the slider.
The requested height is a concrete high, medium or low value. ExecuteAttack
(`0x56C8C0`) checks the stance again and uses the melee or missile
GameAction. AbortAutomaticAttack (`0x56BBD0`) sends CancelAttack when
a request, build, response or attack is active. With Repeat Attacks on, the
server errors `0x23`, `0x36`, `0x3E`, `0x43` and `0x3F7` call it too
(`0x572760`), whatever else they print.

Every movement key takes control back from the server (TakeControlFromServer,
`0x58BF90`), which aborts the automatic attack; a jump press also cancels
it with Repeat Attacks on (CommenceJump, `0x56BCD0`). Native aborts on a
press of any movement key, bows included (#9712). It does not on a release:
retail's attack has already stopped the held keys, and native's keep going.

The combat key asks for the opposite of `combatMode` (ToggleCombatMode,
`0x56D610`), which SetCombatMode (`0x56CB80`) changes as it sends, so the
key again turns the change back at once. While the player is not in the
ready position the change is parked (`pendingCombatMode`) and the key again
parks the same one. Native does the same.

A refused stance prints a type `0x1A` line. The combat key with a held item
that is no caster says `You can't enter combat mode while wielding the %s`
(GetDefaultCombatMode, `0x56C050`). SetCombatMode checks the item before portal
space, which says `You can't enter combat mode while in portal space`; a named
mode that does not fit says `You can't enter %hs mode while wielding the %s`.
Native uses the first two. A plugin's refused stance prints nothing.

The native route implements the standard selected-target manual attack,
including the slider and charge meter. It revalidates the target and
stance before sending and waits for the server's mode and attack events.
HandleAttackDone (`0x56D250`) clears the pending response and releases the
attack bar. It also stops an active repeat on a nonzero status. The repeat
can survive an ordinary successful completion while the server continues
the attack. An unsuccessful completion during that repeat sends the
header-only CancelAttack (`0x01B7`) even after the request and swing flags
clear. The abort consumes the repeat, so a subsequent completion or
selection change does not cancel it again.

With Repeat Attacks enabled in standard combat, stock rebuilds the red
meter after each successful AttackDone. The fill starts at zero, builds
while the next swing is being prepared, and holds its level when that
swing commences. The server queues unchanged swings. When the slider has
moved, stock resends the same target and height with the current power
after the successful completion, without requesting a fresh reply wait.
The melee control sent 0.218 and 0.807. The missile control sent 0.218,
0.562, and 0.807 because a swing completed during the slider drag. Both
continued through further swings without resending the settled power.

A press during a repeat is kept (StartAttackRequest, `0x56CD90`): it marks
a request in progress and builds once the player is in the ready position
and no order of the client's is waiting for its AttackDone; the server's
own repeat swings leave that clear, so the build starts at once and keeps
climbing across them. While a request is held, a completion neither
resends the slider nor restarts the automatic meter. The release goes at
once at the charge reached (EndAttackRequest sends during a repeat even
short of the slider), then the slider follow-up. A build that leaves the
ready position (UseTime) restarts from zero, and with Repeat Attacks on it
sends CancelAttack and ends the repeat. For missile the next shot leaves
the ready position, so a held key stops the repeats until the release;
melee stays ready through a swing, so the server keeps swinging at its
queued power until the charged order arrives. The charged order, its
slider follow-up and the repeats after them go at the height of the key
pressed, so a low press during a medium repeat turns the repeat low (the
owner confirmed this on retail). Native follows this (#7147),
except that a release short of the slider still waits for the meter to
reach it, and waits for the cancelled swing's AttackDone before rebuilding, since
an order the server queues before it is dropped with the cancel.

In Shoushi, a lethal unarmed attack with Repeat Attacks enabled received
AttackDone status `0x36`. The callback called AbortAutomaticAttack and sent
one CancelAttack while the defeated target was still selected. Selection
cleared and Auto Target picked a replacement about 0.97 seconds later.
An ordinary zero-status completion did not send CancelAttack. With Repeat
Attacks off, the same lethal attack produced status `0x36` and the same
selection changes without a cancellation. The retail completion handler
tests for a nonzero status and an active repeat, with no check of the
selected object or of the specific error value.

Native keeps the repeat state separate from the visible swing and reply
state. It queues the cancellation on a failed repeat completion and does
not wait for target deletion or Auto Target. Combat results and selection
continue to come from the server's world and text events and the existing
selection rules.

In dungeon `0x019E`, a stock melee attack on a Drudge Slinker across rooms
received a nonautonomous player MoveToObject for the requested target. The
approach stalled against the route. At 60 seconds the attack still showed
server-pending, with no CommenceAttack, AttackDone or local timeout. In a
second run, changing selection at 17 seconds sent CancelAttack and the
server returned AttackDone `0x36`, clearing the pending flag.

Native applies its missing-reply deadline until it receives a newly accepted
player MoveToObject for the sent target or CommenceAttack. Once the server
has acknowledged the request, the pending or swing state follows the combat
events. A stale, autonomous or unrelated movement update leaves the
deadline armed. A started attack
that gets no AttackDone within 10 s (from CommenceAttack, or from a later
walk to its target) is cancelled and ended here, because item uses are refused
until an attack ends (#9623). Retail has no such bound.

With Auto Repeat Attack enabled, changing selection after an attack has
been sent or during the swing sends CancelAttack (0x01B7). Retail's selection callback
(`0x56CAD0`) requests cancellation with the new selection already set.
In the Rithwic retarget take, the current swing kept its original
sticky target until MotionDone. The native combat pump sends the same
cancellation on selection change and lets the current swing complete.
It also cancels a retargeted repeat between swings, after successful
completion has cleared the swing and reply flags.
An active-swing Shoushi removal also took this path. Stock sent from its
selection callback before AttackDone arrived. With immediate Auto Target,
stock called the selection callback for both the clear and the replacement
while its reply was pending. Native observes the resulting selection once
in its combat pump, cancelling the old repeat once for that handoff.

Advanced targeting and repeat controls are separate paths. See
[Auto Target](native-combat-auto-target.md) for when combat changes the selection.
