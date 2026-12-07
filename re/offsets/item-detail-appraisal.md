# Item detail: spell list, property ordinals, and the armor-mod order

ADR 0017 item detail, read from the appraisal profile in
`CM_Examine::SendNotice_SetAppraiseInfo` (RVA `0x2B05B0`;
[ui-semantic-events.md](ui-semantic-events.md)) by `bridge/src/ui_events_hook_appraisal.cpp`.
The channel contract is `docs/item-detail-channel.md`.

Probe: `re/tools/frida/item_detail_probe.js` + `re/tools/frida/ac_item_detail.py`
(run with the bridge not injected: it inline-hooks `SetAppraiseInfo`). Cross-check:
the client's own examine panel and `@propertydump`, captured with
`capture_client_frame`.

**The rule: two samples whose values differ.** A single sample cannot detect a
transposed pair or a coincidental ordinal match. Claims below that fall short of it
say so.

## 1. Item spell list

`AppraisalProfile+0x30` is a `PSmartArray_unsigned_long*`:

```
AppraisalProfile
  +0x30  PSmartArray_unsigned_long*  _spellBook
           +0x04  uint*  m_data     <- contiguous array
           +0x0C  uint   m_num      <- element count
```

- **These are spell IDs, not DataIDs** (small values like `0x57a`, `0x841`; no `0x06`
  type prefix).
- **"No spells" is a NULL pointer, not a zero count.** Distinguish null (no spell list)
  from unreadable (unknown), or a failed read reports "no spells".
- There is no `InqSpells` accessor; read the field directly.
- **Mask the top bit.** ACE tags an enchantment on the item with `0x80000000`; live, a
  spell cast on a helm with `@castspell` appeared as `0x800005CE` and the client panel
  listed it under "Enchantments" ([item-examine-panel.md](item-examine-panel.md)). A
  consumer splits the flag off before using the SpellID.
- `+0x34`/`+0x38`/`+0x3C` are the armor/weapon/resist enchantment bitfields, published as
  `AcItemDetailRecord.armor_enchant_bits` and its siblings (bit map and live samples in
  [item-examine-panel.md](item-examine-panel.md)).

## 2. Armor-mod order: in-memory proven, wire order open

**In the client's `ArmorProfile` in memory when `SetAppraiseInfo` runs, `+0x1C` is the
value the client labels Electric and `+0x20` is Nether**: the array is already in the
semantic order `[slash, pierce, bludgeon, cold, fire, acid, electric, nether]`
(`AC_UI_ARMOR_MOD_ELECTRIC = 6`, `AC_UI_ARMOR_MOD_NETHER = 7`). The bridge copies the
eight floats straight through; it mirrors what the client shows the player, which is
correct under either wire order.

Evidence: the panel renders each resistance as `Armor Level x mod`. On two items whose
two tail values differ, dividing back out reconciles every channel to three
significant figures:

- Greaves, AL 272, raw `[1.0, 0.8, 1.0, 0.5, 0.5, 0.3, 1.32, 1.0]`: Electric 359 / 272 =
  1.320 = `raw[6]`; Nether 272 / 272 = 1.000 = `raw[7]`.
- Boots, AL 282, raw `[1.2000, 1.1000, 1.0000, 0.9669, 0.7000, 0.6257, 0.8415, 1.0000]`:
  Electric 237 / 282 = 0.840 = `raw[6]`; Nether 282 / 282 = 1.000 = `raw[7]`; the other
  six also match (and settle `raw[3]` cold, `raw[4]` fire).

Corroboration: the PDB `ArmorProfile` (36 bytes) has `mod_vs_electric` at `+0x1C` and
`mod_vs_nether` at `+0x20`, and `AppraisalProfile::InqArmor` (VA `0x5B4420`) copies
the eight members in that order (recovered names, so not fully independent of ACE's).

Nether is neutral (1.0) on ordinary loot, so a single sample is almost always
consistent with either order; that is how a transposed capture once went unnoticed.

**Open: the wire order.** ACE reportedly serializes Nether before Lightning; if so,
either `ArmorProfile::UnPack` reorders the tail on read, or ACE's names do not match
the client's labels. Static analysis cannot tell: `AppraisalProfile::UnPack` (VA
`0x5B4A30`) reaches the armor block through a virtual dispatch (`vftable + 0x10`)
whose slot is unbound in the type table, and the constructor's default of `1.0` for
all eight is order-blind. Do not retry `@setproperty float ArmorModVsNether/Electric`:
ACE builds the appraisal `ArmorProfile` from base armor data, so those properties do
not change it. To close it, hook `AppraisalProfile::UnPack` on entry and compare the
packed armor bytes with the resulting floats on an item whose tail values differ. No
note should assert a wire order until then.

**Group integrity:** the armor and weapon groups are all-or-nothing. Each group has
one presence flag, so the bridge sets `AC_APPRAISAL_HAS_ARMOR` (and the weapon flag)
only if every value in the group is finite; a non-finite value makes the group
unknown rather than publishing `0.00`.

**Regression check** (no struct size or offset guards this) whenever the capture path
changes, with the bridge injected:

```
appraise(<armor iid>)                      # an item whose electric and nether differ
read_channels(ui_events=1)                 # published armor_mods
capture_client_frame(...)                  # the client's own labelled panel
```

`armor_mods[6]` must equal `Electric / ArmorLevel` and `armor_mods[7]` `Nether /
ArmorLevel`.

## 3. Property ordinals

Requirement scalars live in the generic property tables and are read with the
client's typed accessors:

| accessor | RVA | signature |
|---|---|---|
| `InqInt` | `0x1B48E0` | `__thiscall(profile, stype, int* out) -> nonzero when present` |
| `InqInt64` | `0x1B4910` | same shape |
| `InqBool` | `0x1B4940` | same shape |
| `InqFloat` | `0x1B4970` | out is a **double** |
| `InqDataID` | `0x1B49A0` | same shape |
| `InqString` | `0x1B4A00` | see section 4 |

The probe sweeps ordinals 0..511 through each accessor. `@propertydump` prints
`PropertyInt.<Name> (<ordinal>) = <value>` from the server, so the ordinal-to-name
mapping is the server's; what varies is the client-side confirmation. **Being
observed does not make the ACE name authoritative for retail semantics.** A wrong
ordinal returns a believable integer from a different property that nothing
downstream can detect (ADR 0017 invariant 6).

- **A1** -- matched on two or more differing samples AND independent client-semantic
  evidence (an examine-panel line, or a controlled same-IID mutation with exactly one
  semantic effect). Safe under a semantic name.
- **A2** -- two or more differing samples, but the name is the server's alone.
- **B** -- one sample only.
- **C** -- value-identical to a sibling ordinal on every sample.

A1:

| ordinal | name | client evidence |
|---|---|---|
| 5 | `EncumbranceVal` | panel "Burden" |
| 19 | `Value` | panel "Value" |
| 28 | `ArmorLevel` | panel "Armor Level" |
| 105 | `ItemWorkmanship` | panel "Workmanship: Flawless (7)" |
| 109 | `ItemDifficulty` | panel "Activation requires Arcane Lore: 121" -- it is the **arcane lore** requirement, which the ACE name does not suggest |
| 159 | `WieldSkillType` | panel "requires base Light Weapons" (45 = Light Weapons) |
| 160 | `WieldDifficulty` | panel "... Light Weapons 400" |
| 171 | `NumTimesTinkered` | controlled mutation: absent on an untinkered item, `1` on the same IID after one successful tinker (another item read `7`) |

A2 (ordinal/value real; name unconfirmed):

| ordinal | ACE name | sample values |
|---|---|---|
| 53 | `PlacementPosition` | 0, 1, 13 |
| 98 | `CreationTimestamp` | Unix-seconds-like |
| 106 | `ItemSpellcraft` | 301, 313, 246 |
| 115 | `ItemSkillLevelLimit` | 233, 266 |
| 131 | `MaterialType` | 53, 54, 58 |
| 158 | `WieldRequirements` | 7, 2 |
| 169 | `TsysMutationData` | 252379406, 101188610 |
| 177 | `GemCount` | 0, 2, 1 |
| 178 | `GemType` | 22, 34, 38 |
| 353 | `WeaponType` | 1, 6 |

B (one sample): 18 `UiEffects` (1), 51 `CombatUse` (1), 65 `Placement` (101), 93
`PhysicsState` (1044), 124 `Version` (3), 150 `HookPlacement` (103), 151 `HookType`
(2). A second differing sample promotes to A2; a panel line or controlled mutation to
A1.

C: 107 `ItemCurMana` and 108 `ItemMaxMana` held identical values on every (freshly
generated, full) item; only the dump separates them (108 max, 107 current). A partly
drained item captured with its `current/maximum` panel line would put both in A1.

**What the bridge publishes** (`AcItemDetailRecord.values[]`, presence via
`value_present_mask`; an absent property stays unknown, never zero): slot 0 = 158,
1 = 159, 2 = 160, 3 = 107, 4 = 108, 5 = 106, 6 = 109, 7 = 115, 8 = 131, 9 = 177,
10 = 178, 14 = 171, 16 = 176. Slots 0, 5, 7, 8, 9, 10, 16 rest on A2 evidence and slots 3/4 on
class C; their semantic names are the server's. Slots 11-13 and 15 (item level,
heritage, allegiance rank, imbued effect) are reserved: no sampled item carried them.

The appraisal tables are a subset of server state: `WeaponTime (49)` appears in
`@propertydump` but not in the appraisal (weapon speed travels in `WeaponProfile`).
Absent from the tables does not mean absent on the server.

`int 176` (`AppraisalItemSkill`, samples 6, 44, 46, earlier 7 and 45) is the skill the
panel's "Activation requires <skill>: N" line names, N being int 115; the one panel
capture (`Heavy ...`, value 44) runs past the panel's first page, so the name stays A2.

Answered by the sweep but unnamed: `int 45` (4, 8, 3), `int 47` (1, 160), `int 172`
(3, 7, 7), `bool 100`, `float 5`, `float 29` (1.08, 1.0),
`float 149` (1.0099).

## 4. Long text (inscription)

`AppraisalProfile::InqString` (VA `0x5B4A00`, RVA `0x1B4A00`) is the sibling of
`InqInt`/`InqFloat`:

```
int __thiscall InqString(AppraisalProfile* self, uint stype, PStringBase<char>* out)
```

It looks `stype` up in `self->_strStatsTable` (`+0x28`); on a hit it assigns `*out` and
returns 1. `gmExaminationUI::SetInscription` reads:

| stype | meaning |
|---|---|
| **`7`** | **inscription body** (`m_itemInscriptionText`) -- what the bridge captures |
| `8` | scribe name (signature line `--<name>`) |
| `0x17` | scribe account (signature line) |

`PStringBase<char>` / `PSRefBuffer<char>` (PDB-verified):

```
PStringBase<char>            = { PSRefBuffer<char>* m_buffer }   // 4 bytes
PSRefBuffer<char>            +0x00 vtable
                             +0x04 m_cRef   (refcount)
                             +0x08 m_len    (length INCLUDING the NUL; payload = m_len-1)
                             +0x14 m_data   (inline chars)
```

**The out-param must be a constructed PStringBase, not a zeroed one.** `InqString`
assigns through `PStringBase::operator=` at VA `0x48A0A0` (the char and wide operators
are COMDAT-folded; the symbol table labels it the `unsigned short` variant), which
unconditionally does `InterlockedDecrement(&out->m_buffer->m_cRef)` before replacing
the buffer. A null `m_buffer` faults, and under SEH the text silently stays UNKNOWN.
The bridge seeds the out with a throwaway buffer whose refcount never reaches zero,
reads `m_data`, and releases the ref.

## Reproducing

```
launch_client(bridge=false)            # the bridge inline-hooks SetAppraiseInfo
py re/tools/frida/ac_item_detail.py <iid> <iid> <iid>
```

For the name cross-check, re-inject the bridge, then `appraise(<iid>)`,
`send_command('@propertydump')`, and `capture_client_frame`. Test items come from
`@ciloot 6 6` on a disposable character; rolls are random, so reproduce the method,
not the values.
