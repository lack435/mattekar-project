# Item examine panel: what the retail client shows, and the enchantment bitfields

The retail examine panel (`ItemExamineUI`) is the reference for Mattekar's item tooltip
(ADR 0046 P3-14c). Addresses are the 2015 `acclient.exe` (VA = `0x400000` + RVA); names
come from the 2013 PDB (`gmExaminationUI.obj`). The call targets below are the real
callees of `ItemExamineUI::SetAppraiseInfo` with matching string references -- **static
evidence only** except where a live sample is named. The bridge capture point and the
record are in [item-detail-appraisal.md](item-detail-appraisal.md) and
`docs/item-detail-channel.md`.

## Supplemental capture (v117, #2002)

The 2015 process was probed on its EndScene thread before adding these calls to
`bridge/src/item_examine_capture.h`. Older reference addresses are not substitutes
for the live addresses below.

- Description is string 16, separate from inscription string 7. Last tinkerer and
  imbuer are strings 39 and 40.
- `ShowSpecialProperties` tests int 166 for slayer (31 is Bael'Zharon's Hate),
  int 292 for cleave (>1), int 47 mask `0x79E0` for Multi-Strike, float presence
  159/136/147/155 for Magic Absorbing/Crushing Blow/Biting Strike/Armor Cleaving,
  float 157 plus int 263 for Resistance Cleaving, and DataID 55 for Cast on Strike.
  Bool 130 == 1 adds the left-side tether note. Nonzero imbued flags add the
  cannot-be-further-imbued note. Int 279 is the carry count; float 167 is the
  static cooldown duration and int 280 its shared timer group.
- Cooldown lines (static, `ShowSpecialProperties` `0x4B09F4`-`0x4B0BD3`, #3802): with float 167
  present the panel writes `Cooldown When Used: ` and the duration; then, with int 280 present
  and `CEnchantmentRegistry::OnCooldown(280 + 0x8000)` true, `Cooldown Remaining: ` and the time
  left. Both durations go through `0x566BB0`, `cdecl(double seconds)`: truncated to whole
  seconds, then `%dmo ` (30 days), `%dd `, `%dh `, `%dm ` each only when nonzero and `%ds`
  always, the trailing space dropped ("30s", "1m 30s", "1h 0s").
- Creature naming: RVA `0x1B6A90`, `int __cdecl(int, PString*)`. Live calls returned
  Olthoi for 1 and Human for 31. Kinds 9/10 of wield requirements use the panel's
  name switch: int 287/288/289 name standing with the Celestial Hand/Eldrytch
  Web/Radiant Blood; unknown IDs say "unknown quality". Kind 11 names the
  creature in **difficulty**, not the skill/property ID.
- Player elemental conversion: RVA `0x1CA000`, `double __cdecl(double)`. Live
  1.16 -> 1.08; the panel applies this to float 152.
- XP threshold: RVA `0x1C90E0`, `uint64 __cdecl(int level, uint64 base, int max,
  int style)`. Live `(2,1000,5,1)` -> 2000 and style 2 -> 3000. Retail reads
  earned XP from int64 4 (absent defaults to zero), base from int64 5, max/style
  from ints 319/320, and asks for min(level + 1, max). Base/max/style must be
  positive before the supplemental XP fields are marked present.

Live retail comparison: an appraised Training Battle Axe with cleave 3, slayer 1,
string 39 TinkerOne, string 40 ImbuerTwo, float 136 = 0.2, float 159 = 0,
DataID 55 = 1486 and bool 130 true displayed both names, cleave, Olthoi slayer,
Magic Absorbing, Crushing Blow, Cast on Strike and the tether sentence. In
particular, present-zero float 159 still displays Magic Absorbing.

## Use lines (v157, #3832)

Static disassembly of the functions `ItemExamineUI::SetAppraiseInfo` calls at `0x4B8024`-`0x4B808C`
(`[this+8]` is the item's ACCWeenieObject). `AddItemInfo` `0x4AE020` is
`thiscall(const char* text, int style, int sameParagraph)`, `ret 0xC`: `sameParagraph` 0 starts the
line after a blank line, nonzero joins it under the previous one; every call here passes style 0.
The bridge applies each gate (`bridge/src/item_use_capture.h`) and publishes one `AcItemUseRecord`
per item-detail slot; a hook's healer and lockpick flags come from its hook profile ("Hooked items" below).

| function (VA) | reads | line(s) |
|---|---|---|
| `ShowUsage` `0x4AFFD0` | string 14 | the use text, verbatim |
| `ShowLevelLimitInfo` `0x4B2FC0` | ints 86 / 87 (> 0) | `Restricted to characters of Level %d.` (min == max), `... Levels %d to %d.`, `... Level %d or greater.`, `... Level %d or below.` |
| same | string 38 (present) | `Destination: ` + the string |
| `ShowUsageLimitInfo` `0x4B3110` | int 369 (> 0) | `Use requires level %d.` |
| same | ints 366, 367 (nonzero) | `Use requires %s of at least %d.`; the name from `SkillSystem::InqSkillName` `0x5C96C0`, else `Unknown Skill` |
| same | int 368 (nonzero; a skill id) | `Use requires specialized %s.` |
| `0x4B2B20` | ints 90, 89; not a healer (`_bitfield & 0x10000`) | 89 = 2: `Restores` / `Depletes %d Health when used.`; 4: `... Stamina when consumed.`; 6: `... Mana when used.` (negative depletes, printing the magnitude); another value prints an uninitialised buffer in retail and nothing in Mattekar |
| `0x4B2C40` | a healer: int 90, float 100 | `Bonus to Healing Skill: %d`, `Restoration Bonus: %d%%` (`_ftol(x * 100)`) |
| `0x4B2D20` | the weenie's `+0xC8` / `+0xCC` capacities; ints 174, 175 | `Can hold up to %d items and %d containers.` / `... %d items.` / `... %d containers.`; `%d of %d pages full.` (174, 175) |
| `0x4B2E30` | bool 3; int 38; int 173 | `Locked` / `Unlocked`; when locked: without int 38 `You can't tell how hard the lock is to pick.`, with 38 and 173 `The lock looks %s to pick (Resistance %d).` (`LockpickSuccessPercentToString` `0x5B56B0`: 0 impossible, 1-4 ridiculously difficult, 5-14 extremely difficult, 15-34 quite difficult, 35-49 difficult, 50-69 challenging, 70-84 mildly challenging, 85-94 easy, 95+ trivial); without bool 3, int 38 nonzero: `Bonus to Lockpick Skill: %d` / `+%d` |
| `0x4B3FA0` | no spell book (`[profile+0x30] == 0`): int 107, floats 87, 137 | `Stored Mana: %d`, `Efficiency: %d%%`, `Chance of Destruction: %d%%` |
| `0x4B40C0` | int 193; bool 63; int 92 | `Contains %d key.` / `keys.`; `Number of uses remaining:  Unlimited` (bool 63) else `Number of uses remaining: %d` (int 92) else, on a failed appraisal of a healer or lockpick (`_bitfield & 0x30000`), `Number of uses remaining:  Unknown` |
| `ShowCraftsman` `0x4B1440` | string 25, unless bool 85 or 94 is set | `Created by %s.` |
| `0x4B75B0` (top, v163) | ints 267, 98 and 268 all present | int 268 < 0: `This item is in the act of disintegrating.`; else `This item expires in ` + `%d years, ` (> 31,536,000 s), `%d days, ` (> 86,400), `%d hours, ` (> 3,600), `%d minutes, ` (> 60), each only past its unit, then `%d seconds.` |
| `0x4B75B0` (`0x4B7BC9`, v163) | int 111 (present) | each set bit, in this order: `0x2` `Player Killers may not use this portal.`, `0x4` `Lite Player Killers may not use this portal.`, `0x8` `Non-Player Killers may not use this portal.`, `0x20` `This portal cannot be recalled nor linked to.`, `0x10` `This portal cannot be summoned.` (ACE `PortalBitmask`; its Olthoi, vitae and new-account bits print nothing in retail, Mattekar words the vitae and Olthoi-only bits). Retail tests no item type; the bridge publishes the mask only for a `TYPE_PORTAL` weenie, since Mattekar words a zero mask as a closed portal |

Live (2026-11-03), retail's panel beside Mattekar's Details: Facility Hub Portal Gem (use text,
`Use requires level 10.`, uses Unlimited), Health Draught (`Restores 10 Health when used.`), Gifted
Healing Kit (100, 100%, 30 uses), Mana Stone (Efficiency 60%, Chance of Destruction 10%), Sturdy
Iron Keyring (50 uses, no key count while empty), Good Lockpick (35 uses, no bonus line), Book
(`0 of 50 pages full.`), Pack (`Can hold up to 24 items.`).

## Inscription (v161, #4010)

Retail's examine panel shows, signs and sends an item's inscription in three `ItemExamineUI` functions
(static disassembly of the client). The bridge publishes
the same facts per item-detail slot (`AcItemInscriptionRecord`, `bridge/src/inscription_capture.cpp`) and
sends UE's words through the same CM_Writing call.

| function (VA) | what it does |
|---|---|
| `SetInscription` `0x4AE670` | inscribable = PublicWeenieDesc `_bitfield & 0x2` (a hook asks `AppraisalProfile::IsHookedItemInscribable` `0x5B4040` instead, as the bridge does); not inscribable hides the field; with no scribe (string 8 empty) it shows `<Inscribe here>`; with one and string 7, the text and the signature `--` + scribe (+ ` <` string 23 `>` for a PSR) |
| `SetInscriptionEditableState` `0x4ACAA0` | editable when inscribable and (the scribe is empty or `_stricmp`-equal to the player's name) and `ACCWeenieObject::IsOwnedByPlayer` `0x58DF90`; or the player is a PSR (`PlayerDesc::PlayerIsPSR` `0x593E30`) |
| `HandleInscriptionLosingFocus` `0x4AE9A0` | sends the field's text when it differs from the old inscription, unless both it and the scribe are empty: `CM_Writing::Event_SetInscription` `0x6AA810`, `cdecl(uint32 iid, AC1Legacy::PStringBase<char>*) -> bool`, opcode `0xBF` |

`Event_SetInscription`'s prologue is `83 EC 0C 53 56 57 E8`. Its string is built with the legacy
constructor `0x48C3E0` and released with `0x5ABB30` (`bridge/src/legacy_pstring.h`). The server
(ACE `HandleActionSetInscription`) takes it for an item the player carries when nobody inscribed it or
the player did (name and account), sets the inscription, scribe name, account and iid, clears all four
for empty text, and answers nothing; the next appraisal shows the result. The bridge leaves out the PSR
case (ACE lets an admin inscribe anything; the bridge's own check would refuse it first).

Live (2026-11-09, ACE, v161 bridge): a Buckler (wcid 44) appraised `INSCRIBABLE | EDITABLE`; an
inscription sent through `Event_SetInscription` came back on the next appraisal signed with the
player's name, empty text erased both, and the Inventory's Inscribe prompt sent an edit the same way.
ACE reads the client's string as UTF-8 (`BinaryReader.ReadChars`), so it drops a Windows-1252 byte
past ASCII (`Caf` + 0xE9 came back `Caf`); the client sends it correctly, as retail's panel would.

## The v164 lines (#4641)

Static disassembly of the rest of `ItemExamineUI`'s lines. The bridge applies each gate
(`bridge/src/item_lines_capture.h`) and publishes one `AcItemLinesRecord` per item-detail slot; a
hook's locations and ammunition type come from its hook profile ("Hooked items" below). AppraisalProfile getters are `thiscall(id, out*)`, `ret 8`:
`InqInt` `0x5B48E0`, `InqBool` `0x5B4940`, `InqString` `0x5B4A00`. The profile's success flag is at
`+0x4`, its weapon profile at `+0x10` (`+0x30` max velocity, double; `+0x40` estimated, int). The
weenie's `_valid_locations` is `+0xC0`, `_ammoType` `+0xE8` (EquipMask `0x200000` shield, `0x400000`
missile weapon, `0x800000` ammunition; ammo type 1 arrows, 2 quarrels, 4 atlatl darts).

| function (VA) | reads | line(s) |
|---|---|---|
| `ShowWeaponAndArmorData` `0x4B1780` | a shield location; int 28; the player's Shield skill (48) | `Base Shield Level: %d`, `Effective Shield Level : %d (with Shield skill)` (half the skill unless specialized, at most the base), else `Shield Level: Unknown` |
| same, `0x4B1972`-`0x4B1B64` | location `0x400000` and an ammo type | a launcher's damage is labelled `Damage Bonus: ` in place of `Damage: `, with no damage type, and printed at 0 too (any damage above -1) |
| same, `0x4B1CE2` | int 204 (> 0) | `Elemental Damage Bonus: %d, %s.`, right after `Damage:` and before `Damage Modifier:` |
| same, `0x4B1EE3` | the weapon profile; locations `& 0x2500000` and `& 0x400000` | `Range: %d yds.`, `(based on STRENGTH 100)` when estimated: `min(v * v / 9.8 * 1.094, 85)` yards, under 10 rounded up, else truncated and down to a multiple of 5 |
| same, `0x4B20A2` | location `0x400000` or `0x800000`; the ammo type | `Uses arrows / quarrels / atlatl darts as ammunition.`; `Used as ammunition by bows / crossbows / atlatls.` |
| `ShowCasterData` `0x4B21B0` | float 152 | ` vs. Monsters: %s.` before ` vs. Players` |
| `ShowTinkeringInfo` `0x4B164D` | ints 105 and 170 present | `Workmanship: %s (%0.2f)` from 105 / 170, then `Salvaged from %d items.` |
| `ShowWieldRequirements` `0x4B0051` | bool 85 == 1; string 25 | the allowed wielder, or the original owner when 25 is empty |
| `ShowItemLevelInfo` `0x4B4494` | int 352 == 2 | `This cloak has a chance to reduce an incoming attack by %d damage.` (retail passes 200) |
| `ShowActivationRequirements` `0x4B3910` | profile success; int 110 (>= 1); int 188 (nonzero, named by `0x5B57C0`); ints 258 > 0 / 257 (named by `0x5C97E0`); ints 260 > 0 / 259 (named by `0x5C9880`) | `Allegiance Rank: %d`, the heritage, `%s: %d` attribute and vital, in that order around the lore and skill pieces |
| same | profile success; bool 94 == 1; string 25 | `This item can only be activated by %s.` (the original owner when 25 is empty) |
| `ShowMagicInfo` `0x4B34B0` | a positive mana cost | `(Can be reduced by the Mana Conversion skill)` after it |
| `ShowRareInfo` `0x4B4200` | bool 108 | `This rare item has a timer restriction of %d minutes...` (retail passes 3) |

The name helpers are `cdecl(int id, PStringBase<char>*)`: heritage returns int, attribute and vital
return bool. A piece the client cannot name is dropped, as retail drops it.

Live (2026-11-22, ACE, v164 bridge), retail's panel beside Mattekar's Details: an atlatl
(`Elemental Damage Bonus: 4, Acid.`, `Range: 65 yds.`, atlatl darts), the Aegis shield (base and
effective 50), an arrow (bows), Staff of Aerfalle (Arcane Lore 120, Allegiance Rank 1, War Magic 230),
King's Helm (Aluvian), Aquamarine Salvaged (Priceless, from 10 items) and Pearl of Acid Baning (the
timer). With `@setproperty` on King's Helm (int 352 = 2, bools 85 and 94, string 25 `Rethae`) the Details
showed the cloak line, `Wield: Rethae` and `Only Rethae can activate it.`; retail's panel had them below its
fold. Retail's `Use requires Throne of Destiny.` on the Pearl is left out on purpose: every player has
the expansion (#4649).

## Hooked items

An item on a house hook is appraised through the hook, and the appraisal carries a hook profile
(`AppraisalProfile` `+0xC`; ACE `HookProfile`): flags `+0x4` (`0x1` inscribable, `0x2` healer, `0x8`
lockpick), valid locations `+0x8`, ammunition type `+0xC`. Wherever the panel reads the item's own weenie,
retail first asks `ACCWeenieObject::IsHook` (vtable `+0x74`; `_hook_type` and `_hook_item_types` nonzero,
[housing.md](housing.md)) and, for a hook, reads the hook profile instead. The getters answer 0 without a
hook profile.

| reader (VA) | caller | in place of |
|---|---|---|
| `IsHookedItemInscribable` `0x5B4040` | `SetInscription` `0x4AE6F1` | `_bitfield & 0x2` |
| `IsHookedItemHealer` `0x5B4050` | `0x4B2B4C`, `0x4B2C6C`, `0x4B41A8` | `_bitfield & 0x10000` (or'd with it) |
| `IsHookedItemLockpick` `0x5B4060` | `0x4B41B3` | `_bitfield & 0x20000` (or'd with it) |
| hook valid locations `0x5B4070` | `SetAppraiseInfo` `0x4B7F8F`, passed to `ShowWeaponAndArmorData` | `_valid_locations` |
| hook ammunition type `0x5B4080` | `ShowWeaponAndArmorData` `0x4B17BD` | `_ammoType` |

The capacity lines (`0x4B2D20`) are skipped for a hook whose appraisal has a hook profile (`0x4B2D3F`;
`0x526870` is `profile+0xC != 0`): an occupied hook shows its item, not its own room. The bridge follows
the same rules (`bridge/src/hook_profile.h`).

Live (2026-11-22, ACE): a Heavy Crossbow on a wall hook appraised through the hook showed retail's
`Damage Bonus: 0`, `Range: 80 yds.` and `Uses quarrels as ammunition.` and no capacity; a Handy Healing
Kit on a floor hook showed `Bonus to Healing Skill: 50` and `Restoration Bonus: 100%`, matching retail's
panel line for line.

## 1. Body order

`ItemExamineUI::SetAppraiseInfo` VA `0x4B7ED0` (calls `0x4B7F45`-`0x4B80D7`). Header:
`SetValueText` `0x4AE0E0`, `SetBurdenText` `0x4AE390`, `SetInscription` `0x4AE670`.

| # | function (VA) | lines |
|---|---|---|
| 1 | `ShowValueInfo` `0x4AE220`, `ShowBurdenInfo` `0x4AE500` | `Value: ` (thousands commas), `Burden: ` |
| 2 | `ShowTinkeringInfo` `0x4B1510` | `Workmanship: %s (%d)`, `This item has been tinkered %d time%s.`, `Last tinkered by %s.`, `Imbued by %s.` |
| 3 | `ShowSet` `0x4AEC00`, `ShowRatings` `0x4AF400` | `Set: `, `Ratings: Dam %d, Crit %d...`, blank line |
| 4 | `ShowWeaponAndArmorData` `0x4B1780` | `Skill: `, `Damage: ` (`%s%.3g - %d%s`, damage type; a launcher's `Damage Bonus: `), elemental damage bonus, `Damage Modifier: %s.`, `Speed: %s (%d)`, range, `Bonus to Attack Skill: %s%d%%.`, ammunition |
| 5 | `ShowDefenseModData` `0x4B2490` | `Bonus to Melee/Missile/Magic Defense: %s.` |
| 6 | `ShowArmorMods` `0x4B2600` | `Armor Level: `, then one line per damage type |
| 7 | `ShowShortMagicInfo` `0x4B3330` | `Spells: A, B, C` (names from `ClientMagicSystem::GetSpellName` `0x567EF0`; entries with `0x80000000` skipped) or `Spells: unknown.` |
| 8 | `ShowSpecialProperties` `0x4B07E0` | `Properties: ` (imbues, rendings, Retained, Unenchantable, Dyeable, ...) |
| 9 | `ShowUsage` `0x4AFFD0` -> `ShowLevelLimitInfo` `0x4B2FC0` -> `ShowWieldRequirements` `0x4B0040` -> `ShowUsageLimitInfo` `0x4B3110` -> `ShowItemLevelInfo` `0x4B4300` -> `ShowActivationRequirements` `0x4B3910` | `Wield requires %s %d` (trained/specialized, race, type), `Use requires...`, `Item Level: %d / %d`, `Activation requires ` + `Arcane Lore: %d`, `Allegiance Rank: %d`, `%s: %d` (skill) |
| 10 | `ShowCasterData` `0x4B21B0`, consumables, capacity, lock, mana stone, remaining uses (`0x4B2B20`...`0x4B40C0`), `ShowCraftsman` `0x4B1440`, `ShowRareInfo` `0x4B4200` | `This item cannot be sold.` (bool 69), ... |
| 11 | `ShowMagicInfo` `0x4B34B0` | `Spellcraft: %d.` (int 106), `Mana: %d / %d.` (107/108), `Mana Cost: 1 point per %d seconds.` (float 5) or `Mana Cost: %d.` (int 117), then `Spell Descriptions:` and `Enchantments:` as `~ Name: Description` blocks. No durations. |
| 12 | `ShowDescription` `0x4B75B0` | the long description |

**Spell list semantics (live, 28 September 2026):** an entry with the top bit set is an
enchantment on the item. `@castspell 1486` (Impenetrability VI) on a helm added
`0x800005CE` to its appraisal list; the panel listed Brittlemail VI (`0x800005D4`) under
`Enchantments:` on another helm. Entries without the bit are the item's own spells
(`Spells:` line, `Spell Descriptions:`).

## 2. Formats

- The skill row appends a subtype from appraisal integer 353 for weapon types 1 through 10:
  Unarmed Weapon, Sword, Axe, Mace, Spear, Dagger, Staff, Bow, Crossbow, Thrown. A generated
  Training Stick (`12743`) showed `Skill: Heavy Weapons (Staff)` and `Damage: 5 - 10, Bludgeoning`.
  A generated Heavy Crossbow (`311`) showed `Skill: Missile Weapons (Crossbow)`, `Damage Bonus: 0`,
  `Damage Modifier: +80%.`, `Speed: Very Slow (120)` and `Range: 80 yds.`.
- Protections (`AppraisalSystem::DamageResistanceToString` `0x5B6540`): `Slashing: <adj>  (%.0f)`,
  number = armor level x modifier, listed slashing, piercing, bludgeoning, **fire, cold**, acid,
    electric, nether (live: fire before cold). Words by `|mod|`: `<= 0.0002` No; `< 0.4` Poor;
  `< 0.8f` Below Average; `< 1.2` Average; `< 1.6` Above Average; `< 2.0` Excellent; `>= 2.0`
    Unparalleled (clamped at 2.0). A negative modifier replaces the label and adjective with a
    damage-specific sentence. On generated Sollerets (`107`, armor 150), retail printed
    `Your armor is flammable.  (-75)` at fire -0.5, `Acid: Unparalleled  (300)` at acid 2.5, and
    `Electric: No  (0)` at electric zero. The inventory tooltip uses `Harmful` with a number.
  At the 0.8 boundary, stock's formatter received `0x3F4CCCCD` (`0.8f`) and displayed
  Average for both Leather Cuirass piercing (armor 90, protection 72) and Chainmail Basinet
  bludgeoning with Impenetrability VI (armor 340, protection 272). On the same disposable
  basinet, changing only the bludgeoning modifier to `0x3F4CCCCC` (one float lower) made the
  row Below Average (272). The basinet's electric `0.4f` still displayed Below Average (136).
  The prior nominal-0.8 capture did not record the raw modifier and is superseded by these observations.
- Speed (`WeaponTimeToString` `0x5B5A20`): `< 11` Very Fast, `< 31` Fast, `<= 49` Average,
  `< 80` Slow, else Very Slow.
- Workmanship (`InqWorkmanshipAdjective` `0x5B5990`, table `0x82260C`): Poorly/Well-/Finely/
  Exquisitely crafted, Magnificent, Nearly flawless, Flawless, Utterly flawless,
  Incomparable, Priceless.
- Percentages: `ModifierToString` `0x4AB550` `+12%` (attack bonus, damage modifier);
  `SmallModifierToString` `0x4AB5C0` `+15.0%` (the three defense bonuses).

## 3. Enchantment bitfields

`AppraisalProfile` (2013 PDB layout, `PackObj` base first):

```
AppraisalProfile
  +0x30  PSmartArray_unsigned_long*  _spellBook
  +0x34  uint  armor_ench_bitfield      <- message flag 0x200
  +0x38  uint  weapon_ench_bitfield     <- message flag 0x800
  +0x3C  uint  resist_ench_bitfield     <- message flag 0x400
```

`AppraisalProfile::UnPack` (`0x5B4A30`) calls `Clear` (`0x5B3BB0`, zeroes all three) and
then fills each one the message carries, so zero is the client's own "nothing enchanted".
`InqIntEnchantmentMod` (`0x5B3CC0`) and the panel read them: bits 0-15 say "an enchantment
changes this stat", the same bit `<< 16` says the change is beneficial (the panel's green
line; set without it, red). ACE writes each as `u16 highlight, u16 color`
(`AppraiseInfo.cs`), the same thing.

| bitfield | bits |
|---|---|
| armor | armor level `0x1`, slashing `0x2`, piercing `0x4`, bludgeoning `0x8`, cold `0x10`, fire `0x20`, acid `0x40`, electric `0x80`, nether `0x100` (ACE never sets nether) |
| weapon | attack `0x1`, melee defense `0x2`, speed `0x4`, damage `0x8`, variance `0x10`, damage modifier `0x20` |
| resist | resistances `0x1`-`0x800`, mana conversion `0x1000`, elemental damage `0x2000`, nether `0x4000` |

**Live samples** (bridge capture of `+0x34`, `item_detail_live_probe.py`, with
`capture_client_frame` of the panel):

| item | enchantments | armor bits | panel |
|---|---|---|---|
| helm A, before | none | `0x00000000` | (not captured) |
| helm A | Impenetrability VI (1486) | `0x00010001` | green `Armor Level: 340` |
| helm A | + Brittlemail VI (1492) | `0x00000000` | white 140: the two cancel, so no stat is changed |
| helm B | Brittlemail VI alone | `0x00000001` | armor lines hidden (level 0), `Enchantments: ~ Brittlemail VI` |

The weapon and resist words are read the same way; no live weapon sample yet.

## 4. Activation skill (STypeInt 176)

`ShowActivationRequirements` prints `Activation requires Arcane Lore: N` (int 109) and then
`<skill>: N` with N = int 115 (`ItemSkillLevelLimit`) and the skill from int 176
(`AppraisalItemSkill` in ACE). Live samples: 6 (bracers, limit 292), 44 (a mace, limit 336;
panel `Activation requires Arcane Lore: 167, Heavy ...` -- the line runs past the panel's
first page), 46 (a Finesse weapon, limit 390). Published as `values[16]`.

## 5. The v107 lines (#1915)

Static evidence from the callees of `SetAppraiseInfo` (VA below), read by the bridge into the
item-detail record's v107 fields (`docs/item-detail-channel.md`). Getters: `InqInt` `0x5B48E0`,
`InqInt64` `0x5B4910` (8-byte out), `InqBool` `0x5B4940` (4-byte out), `InqFloat` `0x5B4970`
(double out); all `thiscall`, `ret 8`.

| line | source | notes |
|---|---|---|
| `Set: <name>` | `ShowSet` `0x4AEC00`, int 265 | a `switch` on the id (jump table `0x4AF204`, ids 4-130) pushes an English literal per set: 4 Carraida's Benediction ... 13 Soldier's, 14 Adept's, 15 Archer's, 16 Defender's, 17 Tinker's, 18 Crafter's, 19 Hearty ... 35-39 Sigil of Defense/Destruction/Fury/Growth/Vigor, 49-90 Weave of <skill>, 91-129 Shrouded Soul / Darkened Mind / Clouded Spirit variants, 130 Shimmering Shadows. An id outside the table prints no line. The full table is a static dump of the literals (`disasm_func.py` over the jump table). |
| `Ratings: Dam 3, Crit 2.` | `ShowRatings` `0x4AF400`, ints 370-379, 383, 384, 388, 389 | printed order: Dam (370), Dam Resist (371), Crit (372), Crit Dam (374), Crit Resist (373), Crit Dam Resist (375), Overpower% (388), Overpower Reduction% (389), PK Dam (383), PK Dam Resist (384), Heal Boost (376), Nether Resist (377), Life Resist (378); 379 is its own line `This item adds %d Vitality.` |
| `Wield requires ...` 2-4 | `ShowWieldRequirements` `0x4B0040`, ints 270-278 | triples {requirement, skill type, difficulty}; 279 / 280 are Unique / SharedCooldown, not requirements |
| `Bonus to Missile / Magic Defense: +5.0%.` | `ShowDefenseModData` `0x4B2490`, floats 149 / 150 | multipliers; `SmallModifierToString` |
| `Bonus to Mana Conversion: +6%.`, elemental damage | `ShowCasterData` `0x4B21B0` floats 144 / 152, int 45 (damage type) | live: an Ivory Frost Baton read 0.06 / 1.16 / 8 (cold); the panel printed `Bonus to Mana Conversion: +6%.` |
| `Mana Cost: 1 point per %d seconds.` / `Mana Cost: %d.` | `ShowMagicInfo` `0x4B34B0`, float 5 else int 117 | N = `_ftol(abs(1.0 [0x7938C0] / rate) + 0.5 [0x799088])`; the compare against 0.0 [`0x795610`] picks the sign |
| Properties words | `ShowSpecialProperties` `0x4B07E0` | imbue words from int 179 OR 303-306: `0x1` Critical Strike, `0x2` Crippling Blow, `0x4` Armor Rending, `0x8` Slash, `0x10` Pierce, `0x20` Bludgeon, `0x40` Acid, `0x80` Cold, `0x100` Lightning, `0x200` Fire Rending, `0x400` / `0x800` / `0x1000` +1 Melee / Missile / Magic Defense, `0x4000` Nether Rending, `0x80000000` Phantasmal; `Unenchantable` when int 36 >= 9999; int 114 1-2 `Attuned`; int 33 1 `Bonded`, -1 `Dropped on Death`, -2 `Destroyed on Death` (`0x5B5900` / `0x5B5930`); bool 91 `Retained`; bool 99 `Ivoryable`; bool 100 `Dyeable` |
| `This item cannot be sold.` | `SetAppraiseInfo`, bool 69 | printed when the bool is present and false |
| `Item Level: %d / %d` | `ShowItemLevelInfo` `0x4B4300` | shown when int64 5 (base cost), int 319 (max level) and int 320 (xp style) are positive; level = `ExperienceSystem::ItemTotalXPToLevel` `0x5C9190`, a pure `cdecl` (u64 total xp = int64 4, u64 base, int max, int style; the caller cleans 0x18). Live: a Coalesced Aetheria read 1 / 1. |
| Rare | `ShowRareInfo` `0x4B4200`, int 17, bool 108 | |

Deferred to a follow-up (static sources known, not carried): the long description (string 16),
slayer, cleave, crushing blow / biting strike / armor and resistance cleaving, cast on strike,
`Imbued by` / `Last tinkered by`, item XP.
