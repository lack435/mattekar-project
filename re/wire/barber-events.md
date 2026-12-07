# Barber session messages

StartBarber is inbound `0xF7B0 / 0x0075` on the UI queue. FinishBarber is
outbound `0xF7B1 / 0x0311` and uses the normal game-action sequence. Their
payloads have the same sixteen little-endian 32-bit words, with no padding
between words. Offsets begin after the respective 16-byte and 12-byte
[envelopes](physics-messages.md#0xf7b0-gameevent-envelope).

| Offset | Field |
| --- | --- |
| 0 | Base palette DID |
| 4 | Head object DID |
| 8 | Hair texture DID |
| 12 | Default hair texture DID |
| 16 | Eyes texture DID |
| 20 | Default eyes texture DID |
| 24 | Nose texture DID |
| 28 | Default nose texture DID |
| 32 | Mouth texture DID |
| 36 | Default mouth texture DID |
| 40 | Skin palette DID |
| 44 | Hair palette DID |
| 48 | Eyes palette DID |
| 52 | Body setup DID |
| 56 | Empyrean bound option (1 means no levitation) |
| 60 | Extra word (retail sends 0) |

The StartBarber dispatcher at `0x6A2BF0` tests the event type and reads all
sixteen words before calling `0x565050`. The appearance words are resource
IDs, with zero permitted for absent resources. They are not indexes into
the CharGen lists. Retail's page makes those selections by looking up the
IDs against the player's heritage and gender. Its body checkbox may
instead correspond to a setup variant. See [the page notes](../offsets/barber.md).

On Apply, the page generates the selected appearance and calls
`0x6A2CE0` from `0x4E0BC0`. The sender writes action `0x0311` followed
by each argument in order. The page passes zero as the final argument.
The server validates the result and publishes the changed object's
appearance. There is no separate FinishBarber acknowledgment.

Cancel only hides the page. It sends no game action, and on the tested
ACE shard the barber session remains marked active server-side until a
valid FinishBarber or a new login. A new StartBarber replaces the open
client session. The preceding offer reply is its own
[confirmation action](ui-dialogs.md), not part of either barber payload.

## Appearance choices

The character's private integer qualities 188 and 113 select the CharGen
heritage and gender rows. StartBarber does not carry these keys.

The retail palette lookup at `0x5AD620` selects index
`floor(shade * (count - 0.000001))` for shades in `[0, 1]`. The inverse skin
and hair lookups at `0x5C4290` and `0x5C4380` return `(index + 1) / count`
for a matching palette. Hair searches its palette sets in colour order.
	The retail preview composition at `0x5C38B0` applies the skin palette to
colours `0..191`, hair to `192..255`, and eyes to `256..319`.
It uses the selected hair row's first part swap for the head, except for
heritage 6. The Apply branch at `0x4E088D` uses the first texture change of
the same hair row for the hair pair and omits the pair for heritages 6, 12
and 13. At `0x4E1419`, the initial page tests the new hair texture against
`0x050010B7` for the bald flag. The lookup at `0x5C3DB0` matches both that
flag and the head ID. A bald style uses the bald eye description. Two
Undead alternate setups (`0x02001A9C` and `0x02001AA0`), including their
no-flame variants, prefer the second texture choice on face rows when it exists.
