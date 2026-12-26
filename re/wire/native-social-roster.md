# Native social roster display data

The server owns allegiance nodes and the Fellowship roster. The following
values are local presentation data derived from the player's installed
client files. The native session publishes them with the accepted social
state and does not change any wire fields.

## Allegiance rank titles

Retail's member accessor at VA `0x5B7620` passes rank, heritage and gender
to the dispatcher at `0x5B9F10`. Gender 1 uses the eleven-entry heritage
jump table at `0x5BA0F8`. Gender 2 uses the table at `0x5BA0CC`. Each
heritage case calls a selector whose ten-entry rank jump table is keyed
by rank minus one. A rank case passes a pointer to a zero-terminated
string literal in `.rdata`. Rank 0, unknown genders and heritages, and
ranks above 10 produce no title.

Native opens the installed `acclient.exe` read-only. It uses the existing
`AC_EXE` override, otherwise looks alongside the configured DATs, with the
legacy launcher path as an editor fallback. The image must be PE32 x86
with preferred base `0x00400000`, COFF timestamp `0x557A956C` and the
verified dispatcher jump signatures at `0x5B9F30` and `0x5BA003`. Section
file ranges are bounds checked. The parser follows only the expected
call, selector and title-literal instruction patterns, reads the bounded
strings from `.rdata`, and keeps the result in memory. Missing files,
unsupported images and unresolved rows leave the numeric rank fallback.

## Weighted Fellowship shares

Retail's level-weight accessor at VA `0x5BACC0` calls the range-delta
routine at `0x5C9610` for the member's level and the next level. Its lookup
at `0x5CAC10` clamps both indices to the last entry in the character-level
XP table. The total character XP values come from the 64-bit character
level array in `client_portal.dat` record `0x0E000018`. The low 32 bits of
the difference form the member's weight. The retail roster sums these
weights as an unsigned 32-bit word at `0x5BA270`. A member at the cap
has weight zero.

Native publishes the member weight and the same total weight. If the
level table, a member's level or a nonzero denominator is unavailable,
the weighted share is unknown. The view chooses the conversion:

- Mattekar's Social window rounds to the nearest integer, ties upward,
  and caps the display at 100. The existing retail bridge snapshot
  already supplies this integer display value.
- Stock retail Fellowship text divides the weight by the total, stores
  the result as binary32, multiplies by 100 at `0x48EFA9` and truncates
  toward zero via `0x5DF4C4`. The hosted retail Fellowship window should
  use that rule when it is added to Original View.

The native even-share table and the no-sharing display use their existing
values. No display rounding is applied to the weighted share in the
native snapshot or UI model.

The native session requests incremental member updates with action
`0x00A6`, value 1, once per Fellowship membership, as the retail bridge
does. Retail sends 1 when its Fellowship panel opens and 0 when it closes
(`0x48E740`); ours stays on because the HUD shows the fellows all the time.
A full roster carries the server's split flag. Incremental member
updates drive the [retail split recalculation](social-events.md#even-xp-split)
and can change the presentation to weighted percentages.
