# Weapon-hit chat text

Retail builds weapon-hit chat from the attacker (`0x01B1`) and defender
(`0x01B2`) notifications in [magic-combat-events.md](magic-combat-events.md).
Melee and missile hits use the same notification and wording. The fraction
is the share of the defender's maximum health removed by this hit. Use the
wire double to choose the verb. The integer points, critical flag, and
attack conditions do not select the severity band.

## Severity and grammar

For a finite, non-negative fraction, the bands are `<= 0.10`, `<= 0.25`,
`<= 0.50`, and `> 0.50`. These are inclusive upper bounds. Each pair
gives the verb when the player attacks and when the player is hit.

| Damage value | First band | Second band | Third band | Fourth band |
|---|---|---|---|---|
| `0x001` slash | scratch / scratches | cut / cuts | slash / slashes | mangle / mangles |
| `0x002` pierce | nick / nicks | stab / stabs | impale / impales | gore / gores |
| `0x004` bludgeon | graze / grazes | bash / bashes | smash / smashes | crush / crushes |
| `0x008` cold | numb / numbs | chill / chills | frost / frosts | freeze / freezes |
| `0x010` fire | singe / singes | scorch / scorches | burn / burns | incinerate / incinerates |
| `0x020` acid | blister / blisters | sear / sears | corrode / corrodes | dissolve / dissolves |
| `0x040` electrical | spark / sparks | shock / shocks | jolt / jolts | blast / blasts |
| `0x080` health | drain / drains | exhaust / exhausts | siphon / siphons | deplete / depletes |
| `0x400` nether | scar / scars | twist / twists | wither / withers | eradicate / eradicates |

Other values, including zero, stamina, mana, prismatic, and mixed masks, use
`hit` / `hits`. The damage label is independent. Collect the recognized
bits in order: slashing (`0x001`), piercing (`0x002`), bludgeoning
(`0x004`), cold (`0x008`), fire (`0x010`), acid (`0x020`), electrical
(`0x040`), nether (`0x400`), prismatic (`0x10000000`). Join multiple
labels with `/`. The caller's buffer holds 64 bytes including the
terminator. Omit the label and trailing space when there are no named bits
or the description will not fit. Health has a verb and no label.

The outgoing form is `You <verb> <target> for <amount> point(s) of <label> damage!`.
The incoming form is `<attacker> <verb> your <part> for <amount> point(s) of <label> damage!`.
An empty incoming part label selects `you` in place of `your <part>`.
Use singular for one point and plural otherwise.

| ID | Label | ID | Label |
|---:|---|---:|---|
| -1 | undefined | 14 | unknown |
| 0 | head | 15 | rear foot |
| 1 | chest | 16 | torso |
| 2 | abdomen | 17 | tail |
| 3 | upper arm | 18 | arm |
| 4 | lower arm | 19 | leg |
| 5 | hand | 20 | claw |
| 6 | upper leg | 21 | wings |
| 7 | lower leg | 22 | breath |
| 8 | foot | 23 | tentacle |
| 9 | horn | 24 | upper tentacle |
| 10 | front leg | 25 | lower tentacle |
| 11 | unknown | 26 | cloak |
| 12 | front foot | 27 | num |
| 13 | rear leg | other | unknown |

Use the [attack-condition order](../offsets/chat.md) of critical, overpower,
sneak attack, and recklessness. The outgoing critical prefix has two trailing
spaces. The incoming one has one. The critical-protection suffix follows
the hit sentence when its condition bit is set. The incoming recklessness
prefix is `Reckless!` and the outgoing prefix is `Recklessness!`.

## Evidence and scope

On stock in Shoushi a zero-point bludgeoning hit used `grazes`, a one-point
hit against five maximum health used `bashes`, and a two-point hit used
`smashes`. Two-point and one-point piercing hits used `impales` and
`stabs`. Observed locations included head, chest, upper arm, lower arm,
hand, abdomen, and foot. The outgoing and incoming handlers and critical
prefix also have live witnesses in [the chat notes](../offsets/chat.md).

The remaining rows and threshold equality were verified in the installed
retail client. The attacker handler (VA `0x56C160`) and defender handler
(`0x56D670`) both query combat adjectives (`0x5CA020`) and damage display
names (`0x5B52B0`). The defender maps and normalizes body labels through
`0x5D1EA0` and `0x5AA310`. The adjective helper compares the wire fraction
with three identical double values for each severity-dependent family.

Native keeps the safe generic fallback for an invalid fraction. Deaths,
evasion, missile environment hits, and spell resistance retain their
existing notification paths. Keep the semantic fields on each hit for
combat consumers.
