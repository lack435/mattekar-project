# Character sheet and advancement

ADR 0018 source (`bridge/src/character_capture.cpp`, `character_operation.cpp`).
2015 retail client; addresses are module-relative RVAs unless described as
structure offsets.

## Authoritative character source

```text
CPlayerSystem*                 module + 0x47119C
player IID                     CPlayerSystem + 0x1E8
CObjectMaint*                  module + 0x442ADC
weenie object table            CObjectMaint + 180
ACCWeenieObject::qualities     weenie + 0x14C
CBaseQualities                 qualities + 0x38
AttributeCache*                qualities + 0x60
```

| Getter | RVA |
|---|---:|
| `CBaseQualities::InqInt` | `0x190C20` |
| `CBaseQualities::InqInt64` | `0x190C70` |
| `CACQualities::InqAttribute` | `0x192700` |
| `CACQualities::InqAttribute2nd` | `0x192D20` |
| `CACQualities::InqSkill` | `0x193380` |
| `CACQualities::InqSkillAdvancementClass` | `0x192B70` |
| `CACQualities::InqSkillBaseLevel` | `0x192E60` |

The six primary `Attribute*` entries are at AttributeCache offsets `0x04` through
`0x18` in retail-id order; the health, stamina, and mana `SecondaryAttribute*`
entries are at `0x1C`, `0x20`, and `0x24` ([player-vitals.md](player-vitals.md)).
Both record kinds begin with:

```text
+0x04 level_from_cp
+0x08 initial_level
+0x0C experience_spent
```

`SecondaryAttribute` adds the current value at `+0x10`. Effective values come from
the quality getters, not local formulas; keep base and effective separate (buffs
change effective only).

The native `Skill` output object written by `CACQualities::InqSkill` (the record form,
`0x192AF0`) is 32 bytes: advancement class at `+0x04`, invested XP at `+0x08`,
`init_level` at `+0x0C`, level-from-XP at `+0x10`, and the final timestamp double at
`+0x18`. **Callers must provide the complete 32-byte object** even when they consume only
the advancement fields.

### The skill value (`InqSkill` `0x193380`; Ghidra, `re/tools/ghidra/DecompCharacter.java`)

`(id, out, raw)` sums, in order:

1. `InqSkillBaseLevel(id, raw)` (`0x192E60`): 0 below the skill's minimum class, else the
   skill table's attribute formula over `InqAttribute(raw)`, so `raw = 0` uses the
   enchanted attributes.
2. `level_from_xp + init_level` from the skill record.
3. Int 365, when positive.
4. +10 when the category's augmentation int is positive: 302 for skills 31-34 and 43
   (magic), 300 for 41, 44-46 and 49 (melee), 301 for 47 (missile).
5. Int 390 (Enlightenment), when positive and the skill is not Untrained.
6. Only when `raw = 0`: the skill enchantments (`CACQualities` `0x18FEE0`, vitae first),
   then +5 when int 326 is positive and `2 x` int 344 for a Specialized skill.

Every `CACQualities::Enchant*` wrapper returns the value unchanged when `_enchantment_reg`
(`+0x70`) is NULL, the state of a player who has never had an enchantment.

The published skill base (#1999) is this value without the skill's own enchantments and
vitae, with the attributes still enchanted (the buff split's neutral value): `InqSkill(raw =
0)` on a copy of the qualities with a NULL registry, plus `InqSkillBaseLevel(raw = 0) -
InqSkillBaseLevel(raw = 1)` on the real one. Nothing is re-derived in the bridge.

## Experience and credit properties

| Property | Id | Retained for the player |
|---|---:|---|
| Total experience | Int64 1 | yes |
| Available experience | Int64 2 | yes |
| Available skill credits | Int 24 | yes |
| Level | Int 25 | yes |
| Total skill credits | Int 23 | **no** |

The client declares the total-skill-credit id but does not retain it. It cannot be
reconstructed from current skill classes (external credit grants and free
augmentation-driven specialization break that identity), so only authoritative
available skill credits are displayed.

## Target-build skills and ordering

The target enum has ids 1 through 54; the loaded skill table has 38 active
definitions. Retired or unsupported ids stay explicit unavailable records so a
bounded snapshot never silently changes enum meaning.

The skill-table record provides trained cost, total specialized cost, category,
minimum advancement class, and the governing-attribute formula. There is no
authored display order: `gmSkillUI::AddSortedSkill` compares localized names with
`wcscmp`, so Mattekar sorts by case-insensitive localized name, then retail id.

## Ordinary advancement (+1 / +10)

| Operation | Cost path | Dispatch path |
|---|---|---|
| Attribute +1/+10 | `ExperienceToAttributeLevel` | `CM_Train::Event_TrainAttribute` RVA `0x2A8E90` |
| Vital +1/+10 | `ExperienceToAttribute2ndLevel` | `CM_Train::Event_TrainAttribute2nd` RVA `0x2A8FA0` |
| Skill +1/+10 | `ExperienceToSkillLevel` | `CM_Train::Event_TrainSkill` RVA `0x2A90B0` |

- The cost is the target cumulative XP minus the record's current invested XP.
  `+10` targets `min(current + 10, native cap)` and is one native event. Zero cost at
  cap is unavailable, not a free request.
- Re-query the current record, cap, cost, available XP, player identity, and
  snapshot generation immediately before dispatch.
- The client-owned receivers take `(retail_id, exact_cost)` and build the normal
  client message. Mattekar never constructs those messages or writes qualities.
- **A wrong cost is not rejected visibly:** the receiver returns send success (skill
  order opcode `0x46`), the server changes nothing, and no correlatable rejection
  notice arrives. A dispatched request with no authoritative change by the bounded
  timeout is therefore `Indeterminate` (UE quarantine), never "rejected". A bridge
  reload after dispatch publishes a bridge-reset indeterminate terminal and never
  replays the receiver; UE clears the quarantine only after observing a new writer
  PID (a same-process bridge reload preserves it).
- One operation in flight; rapid repeats are rejected locally; capped and
  unaffordable rows are rejected before mailbox publication.

## Train (Untrained -> Trained) and the Specialize NO-GO

`gmSkillUI::RaiseSelection` sends trained/specialized skills to the ordinary XP
path. Below Trained, it opens the retail confirmation, whose sole callback calls
`CM_Train::Event_TrainSkillAdvancementClass` at RVA `0x2A91C0` with the skill id and
exact trained cost (credits). Mattekar shows its own confirmation; cancel or expiry
sends nothing, and a server-authored class change invalidates an open proposal. A
wrong credit cost behaves like a wrong XP cost (send success, no change): treat it as
`Indeterminate`.

That callback is the event's only character-sheet callsite. No client-owned Trained
-> Specialized dispatch path exists: specialization comes from character creation
or external quest/device workflows and arrives as an authoritative class change
(observed state, like untraining). **Do not add a Specialize button**, and never
bypass this with a raw message, direct qualities mutation, or an invented cost
transition.

## Buff split (v107, #1926)

The character sheet's split of a stat into helpful and harmful enchantments is computed by the
client's own getters, not re-derived: `bridge/src/character_buff_split.cpp` runs
`CACQualities::InqAttribute` (`0x592700`), `InqAttribute2nd` (`0x592D20`) and `InqSkill`
(`0x593380`), all with raw = 0, on a scratch copy of the player's `CACQualities` whose
enchantment-registry pointer is swapped for a scratch registry.

- Layouts (from the 2013 PDB types, live-consistent): `CACQualities` 0x90 bytes, `_enchantment_reg` at
  +0x70. `CEnchantmentRegistry` 0x1C: `_mult_list` +4, `_add_list` +8, `_cooldown_list` +0xC,
  `_vitae` (an `Enchantment*`) +0x10. `PackableList<Enchantment>` 16 bytes: vtable, head +4,
  tail +8, count +0xC. Node 0x58: the 0x50-byte `Enchantment` (id +4, category +0xC, power +0x10,
  caster +0x28, `StatMod` type +0x44 / key +0x48 / val +0x4C), next +0x50, prev +0x54. A player
  with no enchantment ever has a NULL registry.
- `CEnchantmentRegistry::EnchantAttribute` (`0x5953E0`) culls the mult then the add list into a
  local list (mask 1), applies each winner, floors at 1 (base < 10) or 10, rounds half up; it
  does NOT apply vitae. `EnchantAttribute2nd` (`0x5954E0`) applies `_vitae` first, mask 2, floor
  1 or 5. `EnchantSkill` (`0x595620`) applies `_vitae` first, mask 0x10, no floor. The cull only
  reads the source lists; winners are copied into client-heap nodes that the local list frees.
- Helpful = `CSpellBase::_bitfield & 0x04` (the Magic window's rule, `magic.md`); the four live
  samples also carried StatMod type bit `0x02000000` exactly when helpful. Vitae is harmful.
- Probe (`re/tools/frida/buff_split_probe.js`, `ac_buff_split_probe.py`): the scratch copy sits at
  the end of a read-only page before a no-access page and the scratch registry, lists and nodes
  are read-only, so a getter that wrote to `this`, read past 0x90 or wrote the registry would
  fault. Identity pass (an unfiltered scratch registry): 21 stats (6 primaries, 3 vitals, 12
  trained skills) equal the real values, 200 repeats, no fault, the real registry bytes and list
  counts unchanged -- with no registry, with 4 nodes, and with 4 nodes plus vitae. 25 sweeps of
  21 calls took about 1 ms in Frida; the bridge's full split (3 passes x 9 stats + 3 passes x
  54 skills) measured 45-47 us natively.
- Live scenario (+Dw, admin test character, 29 September 2026): `@castspell` 1337 Strength
  Other VI (+35, helpful), 423 Heavy Weapon Mastery Self VI (+35, helpful), 1348 Weakness Self
  VI (-35, harmful), 428 Heavy Weapon Ineptitude Other V (-30, harmful), then one death
  (`@smite +Dw`, `@sticky on` first; vitae 0.95). Published: Strength neutral 100, +35, -35;
  Heavy Weapons neutral 85, +35, -34 (vitae then -30); Health 31, 0, -2; every record EXACT.
- A skill's split neutral equals its published `base_value` (#1999; "The skill value"
  above).

## Vitae (v148, #3311)

- Retail's vitae indicator (`gmUIElement_VitaeIndicator::Update`, `0x4E6C70`) lights while
  `CEnchantmentRegistry::InqVitae` finds the vitae `Enchantment` and its `_smod.val` (+0x4C) is
  below 1.0. The registry's `_vitae` (+0x10) points straight at that `Enchantment` (live: id +4 is
  0x29A, spell 666 Vitae; duration -1).
- Retail's Vitae panel (`gmVitaeUI::Update`, `0x4A7780`, disassembly checked live 2026-10-20):
  `InqInt(0x81)` is the vitae XP pool, then `InqInt(0x8B)` with `InqInt(0x19)` (level) as the
  fallback, then `VitaeSystem::VitaeCPPoolThreshold(vitae, level)` (`0x5C9FB0`, cdecl,
  `(2.5 * level^2.5 + 20) * vitae^5 + 0.5` truncated); the XP still needed is the threshold less
  the pool, and the share lost is `100 - (int)(vitae * 100 + 0.5)`.
- Live (+Rethree, level 275, 0x8B also 275, 2026-10-20): one death gave vitae 0.95 and the pool 0;
  the bridge published 5% lost and the threshold 2,426,010 (the formula's value); `@grantxp 1000000`
  raised the pool to 1,000,000, leaving 1,426,010; `@remove-vitae` cleared the flag. The bridge
  calls the client's function rather than a copy of the formula.
- Test setup: `@castspell 666` on yourself (appraised) adds the vitae enchantment at 1.0 (no penalty);
  a real penalty needs a death (`@sticky on`, `@smite <name>` as in the buff split's scenario above;
  plain `@smite` on yourself does nothing). `@remove-vitae` clears it.

## Change observation

Character publication is content-driven but forced invalid on logout, player
replacement, unreadable core state, or bridge replacement. The native skill-class
notice fans out to the retail UI after a class update; integer, Int64, attribute,
vital, and skill quality changes provide the remaining dirty inputs. Periodic
authoritative reconciliation covers a dropped notice.
