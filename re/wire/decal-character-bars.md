# Decal character bars, shortcuts and next-level XP

## Measured stock reads

An observer-only, hidden sim-only stock take used a new generated character,
Konubuni (0x500000A4), on the same .85 server as its native comparison. Public
typed COM calls retained raw HRESULTs; all evidence stays private under
`AC/Reports/6818/20261204-positive-stock/` on the LAN NAS.

The normal-level XP controls returned S_OK:

| Level | TotalXP_64 | XPToNextLevel |
| --- | --- | --- |
| 1 | 0 | 1000 |
| 1 | 137 | 863 |
| 2 | 1137 | 1640 |

The next threshold comes from the installed portal DAT's existing character XP
curve at level plus one (1000 and 2777 here). The legacy unsigned result is the
low-word subtraction of total XP from that threshold. The earlier level-999
capture returned 2047218072 for total XP 191226310247: outside the level curve,
the legacy threshold is UINT32_MAX. Native keeps this behavior separate from
64-bit XP getters. Without loaded DAT tables native returns E_FAIL with zero;
before a description it returns zero. These unavailable-state choices were not
measured on stock.

SpellBarCount, SpellBar and SpellBarArray preserve order. Public SpellTabAdd and
SpellTabDelete changed bar 0 from [1, 6] to [6, 1], while bar 1 held [6]. All
eight valid bar numbers were readable. Arrays are one-dimensional, zero-based
VT_I4 SAFEARRAYs; a populated bar has the same values as indexed calls, and an
empty bar has bounds 0:-1. Native rejects invalid bars/indices with E_INVALIDARG;
invalid stock reads were not probed. Stock's public SpellTabAdd rejected bar 7
with E_INVALIDARG even though its read APIs accepted bar 7; that mutator is not
implemented by this getter change.

Quickslots exposes only slots 0 through 8, despite the client having 18 physical
slots. Before the lazily allocated shortcut manager existed, reads returned
E_FAIL with output -1. After assigning generated inventory items, populated
slots 0 and 8 returned S_OK and the signed object IID, and empty slots 1-7
returned S_OK and zero. Physical slots 9, 10 and 17 were positively populated
through the client's ordinary toolbar function and still returned E_FAIL/-1.
Native uses the accepted module's shortcut-presence bit (0x001) for the manager,
then projects the same first-nine-slot view; it does not hide slot zero or expose
the second page through this legacy API.

Legacy IACHooks.get_Skill selectors 34/84/54/104 returned S_OK and 5/0/5/0 on
this fixture. Keep the current-skill IDs unchanged and do not reinterpret the
base-enum numbers as aliases. This is a read contract, not another skill formula.

## Accepted state and lifetime

The login description owns initial spell favorites and shortcut entries. The
client's favorite/shortcut edits have no server acknowledgment, so the Decal
host observes already-sent, structurally decoded player-state actions before
outbound callbacks. Add/remove favorites, add/remove shortcuts and full module
saves update only the filter's read projection. No action is sent by these
getters or their observer, and gameplay remains owned by the session.

Character leave clears bars, shortcut presence and XP. Generated host fixtures
cover nonempty and empty arrays, first and last public shortcut slots, positive
second-page rejection, replacements, removals, the level transition and private
XP changes. Null outputs fail with E_POINTER.

The same generated character's native PIE login matched all 45 final stock
getter rows, including HRESULTs, array type/bounds/order, slot values and
XP-to-next. The native evidence is under
`AC/Reports/6818/20261204-positive-native/`. Its guarded Slate-only login and
checkbox presses left the OS cursor, capture, clipping and foreground unchanged.
