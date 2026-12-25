# Magic, enchantment and combat events

The layouts are little-endian. The addresses are virtual addresses in the 2015
retail client. `UIQueueManager::HandleOrderingForBlob` (VA `0x55DEE0`) passes
the inner type and body of a [GameEvent](physics-messages.md#0xf7b0-gameevent-envelope)
to `ProcessNetBlobData` (VA `0x55BCD0`). It also dispatches unwrapped events.
The payload starts at byte 16 with the envelope and at byte 4 without it.
The core accepts both forms and retains the envelope when present.

## Spellbook and enchantment events

The payload column starts just after the event type. Addresses name the
`CM_Magic` dispatch routines.

| Type | Event | Payload in wire order | Retail dispatch VA |
|---|---|---|---|
| 0x02C1 | UpdateSpell (spellbook add) | u32 spell ID | `0x6A3E30` |
| 0x01A8 | RemoveSpell | u32 spell ID | `0x6A3E00` |
| 0x02C2 | UpdateEnchantment | one Enchantment record | `0x6A4110` |
| 0x02C3 | RemoveEnchantment | u32 enchantment ID | `0x6A3DD0` |
| 0x02C4 | UpdateMultipleEnchantments | i32 count, Enchantment records in wire order | `0x6A47B0` |
| 0x02C5 | RemoveMultipleEnchantments | i32 count, u32 enchantment IDs in wire order | `0x6A4720` |
| 0x02C6 | PurgeEnchantments | empty | `0x6A3DA0` |
| 0x02C7 | DispelEnchantment | u32 enchantment ID | `0x6A3D40` |
| 0x02C8 | DispelMultipleEnchantments | i32 count, u32 enchantment IDs in wire order | `0x6A4690` |
| 0x0312 | PurgeBadEnchantments | empty | `0x6A3D70` |

UpdateSpell adds the spell and sends the local SpellAdded notice (`0x568590`).
Adding and refreshing enchantments use the same update types. Each
[Enchantment record](player-description.md#spellbook-and-enchantments) is the
same 60- or 64-byte record read by PlayerDescription (`0x5CBF70`). Version 0
omits the spell set ID. Start time and last-degraded time are wire offsets,
which retail adds to its clock. The core leaves them as offsets.

A natural expiry reached the single RemoveEnchantment dispatch in the retail
client while a timed Strength Self II was active. The client removed that
full enchantment ID and wrote `Strength Self II has expired.` to magic chat
(type `0x07`). The spell name comes from the low 16 bits of the ID. A control
that dispelled Fire Vulnerability Other I before expiry reached
DispelMultipleEnchantments and produced no expiry line. Stowing the source
of an item-sustained effect also produced no expiry line.

The single RemoveEnchantment notification does not require a positive
duration. When a worn Ring of the Watchman exhausted its mana, the server
sent the low/out-of-Mana text and two single removals for its sustained
Person Attunement Other IV and Deception Mastery Other IV effects. Retail
printed each spell's `has expired.` line in magic chat. The dispatch
`0x6A3DD0` enables notification; `NotifyOfEnchantmentRemoval` (`0x569460`)
resolves the low-16-bit spell ID without consulting the former duration.
Native emits the line when the local player's existing effect is removed
by that event, including a sustained effect. A repeated removal of an
already absent effect and the silent dispel path do not emit another line.

Both list unpackers (`0x4B8910` and `0x48BCE0`) use a signed loop bound.
Counts at or below zero consume just the count word and yield an empty
list. No entries or IDs have padding. Retail's enchantment list reuses a
single record, so an older record can inherit the preceding spell set ID.
The core leaves that field absent on each version-0 record. Retail supplies
the original byte budget to nested reads and ignores the unpack result at
dispatch. The core bounds each read by the remaining bytes.

## Combat events

Names and messages are narrow [packed text](login-messages.md#packed-text):
u16 length (0xFFFF selects a u32 length), followed by counted bytes and
padding to the next four-byte boundary. The core discards one counted
terminal NUL, preserves other bytes and requires all padding bytes.

| Type | Event | Payload in wire order | Retail dispatch or case VA |
|---|---|---|---|
| 0x01A7 | AttackDone | u32 error/status word | `0x55C4FA` -> `0x56D250` |
| 0x01B8 | CommenceAttack | empty | `0x55C51E` -> `0x56BA60` |
| 0x01B1 | AttackerNotification | packed defender name, u32 damage type, f64 damage fraction, i32 damage amount, i32 critical word, u32 attack conditions | `0x55C535` -> `0x56C160` |
| 0x01B2 | DefenderNotification | packed attacker name, u32 damage type, f64 damage fraction, i32 damage amount, i32 hit part, i32 critical word, u32 attack conditions | `0x55C5E2` -> `0x56D670` |
| 0x01B3 | EvasionAttackerNotification | packed defender name | `0x55C6EB` -> `0x56D4F0` |
| 0x01B4 | EvasionDefenderNotification | packed attacker name | `0x55C6A4` -> `0x56D370` |
| 0x019E | PlayerDeath | packed message, u32 victim ID, u32 killer ID | `0x55C78F` -> `0x56D070` |
| 0x01AC | VictimNotification | packed message | `0x55C7A8` -> `0x56D160` |
| 0x01AD | KillerNotification | packed message | `0x55C7C1` -> `0x56D160` |
| 0x01C0 | QueryHealthResponse | u32 target ID, f32 health fraction | `0x6AA900` -> `0x56B2A0` |

The hit fraction occupies two consecutive dwords with four-byte alignment.
The conditions field is one on-wire dword. Retail sign-extends it with
`cdq` (at `0x55C59F` and `0x55C65C`) for the handler's 64-bit argument.
The core retains the 32 wire bits, the full critical word, and the unclamped
fraction. Only the defender event has a hit-part word. The two hit events
and the evasion events carry a name in the body, with no other-object ID.
The two evasion handlers compose their final text from that name locally.
The two hit handlers use the [weapon-hit wording rules](weapon-hit-text.md).
Victim and killer notifications call the same handler through separate
cases, and the core retains the event type. Retail uses a nonzero AttackDone
word to cancel automatic attack when active. The core keeps the whole word.

Retail reads some fixed fields without a size check and the hit and evasion
branches ignore the packed string's unpack result. The core requires the
whole selected layout, clears the output on wrong type or truncation and
ignores trailing bytes.

### Lines from these events

- PlayerDeath (`0x56D070`) prints its message as chat type 0 unless the player is the victim or the killer, who
  get their own notifications.
- RemoveEnchantment (`0x569460`) prints `<spell> has expired.` as chat type 7. Vitae (spell 666) reads
  `Vitae penalty has expired.`

### Combat feedback in the UI

AttackerNotification is outgoing and DefenderNotification is incoming. The
retail-backed bridge takes the original amount, damage type and critical
word from the notification handler. The UI uses the fraction clamped to
`[0,1]`, the known low four condition bits and hit part `-1` when absent.
The other combatant's name is display text. Neither hit contains that
combatant's object ID. Evasion uses the same direction, with no amount,
damage type, fraction or hit part. AttackDone and CommenceAttack are action
state signals. QueryHealthResponse is a selection update.

VictimNotification and KillerNotification carry the original sentence as
combat prose. Only KillerNotification is outgoing. The separate
PlayerDeath handler (`0x56D070`) can print a bystander message in general
chat. It is not a structured hit or an evasion. ACE sends it without an
envelope to everyone near, the victim included, so only the victim ID says
whose death it is; retail prints nothing when the player is either ID.

On ACE, damaging spells can arrive as Magic text (`TextboxString` `0xF7E0`,
chat type `0x07`) without a hit notification. The retail-backed path
recognizes the server's damage, drain and resist sentences and feeds the
same combat presentation once per recognized line. Amount, direction,
damage type, conditions and a drain's vital come from that sentence.
Resist retains the sentence as incoming evasion prose. Neither a damage
fraction nor a hit part is present in these messages. Unrecognized Magic
lines remain ordinary chat; the retail bridge can separately correlate a
spell projectile to a named hit for its target ID.

## Outbound actions

All use the [GameAction envelope](physics-messages.md#0xf7b1-gameaction-envelope).
The caller supplies the sequence. The payload starts at byte 12. Fields
are four-byte aligned and there is no extra padding.

| Type | Action | Payload in wire order | Retail writer VA |
|---|---|---|---|
| 0x0048 | CastUntargetedSpell | u32 spell ID | `0x6A3F70` |
| 0x004A | CastTargetedSpell | u32 target ID, u32 spell ID | `0x6A3E60` |
| 0x01A8 | RemoveSpell | u32 spell ID | `0x6A4040` |
| 0x0008 | TargetedMeleeAttack | u32 target ID, u32 attack height, f32 power | `0x6AAB70` |
| 0x000A | TargetedMissileAttack | u32 target ID, u32 attack height, f32 power | `0x6AACC0` |
| 0x01B7 | CancelAttack | empty | `0x6AA940` |
| 0x0053 | ChangeCombatMode | u32 combat mode | `0x6AA9D0` |
| 0x01BF | QueryHealth | u32 target ID | `0x6AAAA0` |

RemoveSpell has the same inner type and payload in each direction. The two
targeted attacks use the same layout. The retail writers copy the height,
power and mode as supplied. The codec preserves those values and does no
clamping or enum validation. The retail writers issue an order stamp and
retire it on a failed send. The encoders just write bytes.

The codec covers the wire events and actions. Applying spells, changing
the enchantment registry, combat state transitions, cast and attack
eligibility, and combat text presentation are deferred to their state
and UI consumers. Local shortcut and spell selection notices have no
wire payload.

## Decal typed spellbook events

The native Decal host's `IMessage` decodes the spellbook game events UpdateSpell
(`0x02C1`) and RemoveSpell (`0x01A8`) as the installed Decal 2.9.8.3
`messages.xml` declares them. After the game-event `character`, `sequence`,
and `event` DWORDs, the wire's u32 spell ID splits into WORD `spell` at offset
16 (the low word) and WORD `unknown` at offset 18 (the high word). Both return
`VT_I2` (signed), with `RawValue` their own two bytes.

An offline x86 replay through the installed Adapter returned spell 27 for
both events, spell 6340 with an `unknown` of -32766 for the word
0x800218C4, and `Count` 5, and ignored a byte after `unknown`. It rejected a
packet ending inside `unknown`; native keeps it raw-only.

Decal's SpellFilter follows these events to keep `SpellKnown` current when a
spell is learned or forgotten in session (#7026).
