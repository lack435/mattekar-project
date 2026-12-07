# Character advancement

The stock action trace used queue 3 and the standard little-endian GameAction
envelope, `0xF7B1, sequence, action`. Each action adds two u32 words.

| Action | Opcode | Following words |
| --- | --- | --- |
| Raise maximum vital | 0x0044 | Vital ID, exact XP |
| Raise primary attribute | 0x0045 | Attribute ID, exact XP |
| Raise skill | 0x0046 | Skill ID, exact XP |
| Train skill | 0x0047 | Skill ID, exact skill credits |

The raise-one and raise-ten controls use the same packet. Their quote is the
cumulative threshold at the requested rank, capped to the table maximum,
minus the XP already invested in that quality. The installed portal DAT XP
table `0x0E000018` stores the attribute, vital, trained-skill, and
specialized-skill curves in that order. The five maximum-rank words also
include the character-level curve. The training-credit cost is the signed
trained-cost field in the installed skill table `0x0E000004`.

In a stock session, Strength rank 0 to 1 cost 110 XP, Health rank 0 to 10
cost 2,472 XP, and Missile Weapons with 526 invested XP cost 178 more to
reach the next rank and 704 invested XP. Training Missile Defense cost
6 skill credits.

The observed server replies on queue 9 were private quality updates. The
XP balance (long integer key 2, `0x02CF`) arrived before the full attribute
(`0x02E3`), vital (`0x02E7`), or skill (`0x02DD`) update for each raise.
Training sent the skill update first and then the credit balance (integer
key 24, `0x02CD`). The client must accept either order. The durable values
and currency remain server-owned. Receipt of only one update leaves the
operation unresolved.

## Decal exact XP requests

`IACHooks.AddAttributeExp`, `AddSkillExp`, and `AddVitalExp` take a selector
and a signed 32-bit XP amount. They use the same 20-byte GameAction envelope
as the corresponding raise actions above. The stock SDK sends the selector
and the exact 32-bit amount supplied by the caller. A request can spend XP
without gaining a rank. `S_OK` reports submission, and the server determines
whether the request changes XP or the quality.

| SDK call | Action | Stock selector behavior |
| --- | --- | --- |
| `AddAttributeExp` | `0x0045` | Sends the selector verbatim. Observed with Strength `1`, its base getter alias `7`, and selectors `0` and `100`. |
| `AddSkillExp` | `0x0046` | Sends the selector verbatim. Observed with trained Run `24`, its base getter alias `74`, untrained Fletching `37`, and selectors `0` and `100`. |
| `AddVitalExp` | `0x0044` | Sends selectors `1` through `9` verbatim. Selectors outside that range return `E_INVALIDARG` without sending an action (observed at `0` and `10`). |

A generated stock character sent Strength `1` with 17 XP, Run `24` with
29 XP, and maximum Health `1` with 19 XP. Each received a balance update
and the corresponding quality update. The installed SDK then read invested
XP of 17, 555 (previously 526), and 19 respectively. Maximum Stamina `3`
and maximum Mana `5` also received balance and quality updates. The same
server accepted zero on each canonical selector and refreshed the balance
and quality without changing the invested totals.

All three stock calls also returned `S_OK` and sent `-1` as `0xFFFFFFFF`
and an over-budget 200,000 XP request verbatim. Neither amount produced a
balance or quality update in this run. The observed base aliases, current
vital selectors, and untrained skill likewise sent requests without a
balance or quality update. Native dispatch preserves the selector and
amount bits and relies on the server's ordinary advancement validation.
The rank-based UI quote and completion contract above still applies to
the rank controls. The Decal calls are fire-and-forget and have no local
spend, prediction, or wait for a quality update.
