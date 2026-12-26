# UI semantic events (combat / selection / appraisal)

The typed game-event handlers the bridge hooks (ADR 0013,
`bridge/src/ui_events_hook.cpp`, `object_walk_selection.cpp`) so it publishes structured
`AcUiEvents` records and the `AcSelection` snapshot instead of parsing rendered
combat-log or panel text. Candidate RVAs came from `re/chorizite/magic-combat.md`
and were confirmed live with `re/tools/frida/ac_ui_events.py` (probe
`ui_events_probe.js`). VAs = RVA + 0x400000.

## Combat notifications

All handlers are `thiscall` on the `ClientCombatSystem` singleton. Names arrive as
`PStringBase<char>*` (layout below). Return addresses equal Chorizite callsite + 5.

| Function | RVA | Signature | Notes |
|---|---|---|---|
| `HandleAttackerNotificationEvent` | `0x16C160` | `(PStringBase<char>* target_name, DAMAGE_TYPE dtype, double php, int hp, int critical, __int64 conditions)` | You hit them. `php` = **fraction of the target's MAX health this hit removed** (not remaining health): a health push of 1.0 -> hit php 0.2143 -> push 0.7857. `conditions` (live 2026-09-30, high dword 0) = ACE `AttackConditions`: 1 critical protection, 2 recklessness, 4 sneak attack, 8 overpower; the bridge (v110) copies the low 4 bits to `AcUiCombat.attack_conditions` (words: chat.md). Caller `0x15c5ca`. |
| `HandleDefenderNotificationEvent` | `0x16D670` | `(PStringBase<char>* attacker_name, DAMAGE_TYPE dtype, double php, int hp, int part, int critical, __int64 conditions)` | They hit you; `part` = hit body-part index; `conditions` as the attacker's (v110 `attack_conditions`). Caller `0x15c68c`. |
| `HandleEvasionAttackerNotificationEvent` | `0x16D4F0` | `(PStringBase<char>* defender_name)` | Your target evaded you. Caller `0x15c71a`. |
| `HandleEvasionDefenderNotificationEvent` | `0x16D370` | `(PStringBase<char>* attacker_name)` | You evaded their attack. Caller `0x15c6d3`. |
| `HandleVictimNotificationEvent` | `0x16D160` | `(void* buff, uint size)` -- raw prose | Death / flavor sentence. Tagged text, never parsed. Two callers (live 2026-09-30): the killer notification returns to `0x15c7cb` (`"Drudge Skulker's last strength withers before you!"`), the victim notification to `0x15c7b2` (`"The force of Drudge Skulker's assault flattens you!"`, `"You died!"` from `@smite`). The bridge (v109) marks only the killer's line outgoing. |
| `HandlePlayerDeathEvent` | `0x16D070` | `(void* buff, uint size)` | Not hooked. Live 2026-09-30: called from `0x15c799` after the victim notification when the player dies; it printed no line of its own on a creature kill ("Ack! You killed yourself!" after `@smite` came from `0x172b2a`, outside it). |
| `Handle_Combat__QueryHealthResponse` | `0x16B2A0` | `(uint target, float health)` | Selected-target health push (below). |

### PStringBase<char>* layout

The name arg is a smart pointer to a refcounted block. `*arg` ->

```
+0x00  vtable ptr
+0x04  refcount
+0x08  length including the terminator (m_len)
+0x0C  (not relied on)
+0x10  0xFFFFFFFF sentinel
+0x14  char buffer INLINE, NUL-terminated   <-- the string
```

Read the name at **`(*arg) + 0x14`, to NUL**. The dword at `arg+0` is the data
pointer; reading it as text yields control-char garbage.

## Selection and health

| Function | RVA | Conv / signature | Notes |
|---|---|---|---|
| `Handle_Combat__QueryHealthResponse` | `0x16B2A0` | `thiscall(this; uint target, float health)` | The selected-target health source: selecting an object triggers an immediate query, the server sends it again ~every 5 s while the object stays selected (the client asks once: `gmToolbarUI::HandleSelectionChanged`), and it fires right after a hit. Hook this receive push; do not poll a weenie field. |
| `ClientUISystem::Handle_Item_QueryItemManaResponse` | `0x164D80` | `thiscall uint(this; uint iid, float mana_fraction, int success)`, `ret 0x0C` | The selected item's mana source (v186, #5403). Game event `0x0264`, dispatched by `CM_Item::DispatchUI_QueryItemManaResponse` (VA `0x6A9430`); it only calls `CM_Item::SendNotice_UpdateItemMana(iid, fraction, success != 0)` and returns 0. The query is the client toolbar's own (`gmToolbarUI::HandleSelectionChanged` sends `CM_Item::Event_QueryItemMana(iid)` for a selected item the player owns, [re/wire/ui-toolbar.md](../wire/ui-toolbar.md)). The bridge keeps the last answer and publishes `AcSelectionMana` VALID only for a successful one about the selected iid. Prologue `8B 54 24 0C 8B 4C 24 08` (the two stack loads; `ecx` is not read), read from the 2015 `acclient.exe` on disk; the hook refuses another. Not yet seen live through the bridge. |
| `ClientCombatSystem::RecvNotice_SelectionChanged` | `0x16CAD0` | `thiscall()` | Fires on a server-driven selection change (target death -> auto-retarget). |
| `gmSpellcastingUI::RecvNotice_SelectionChanged` | `0x0C7E60` | `thiscall()` | The Chorizite duplicate; fires on the same change. |
| `ACCWeenieObject::GetObjectName` | `0x18F510` | `thiscall char*(NameType, int)` | `(0, 0)` = display name (the bridge's call); `int=1` an alternate (`'Backpack'`); `NameType=1` the plural, `2` the stack-appropriate name ("World-object names" below). Copy the returned `char*` under SEH. |
| `CM_Examine::SendNotice_SetAppraiseInfo` | `0x2B05B0` | `cdecl int(uint32 iid, AppraisalProfile* info)` | Appraisal response after examine (below). |
| `ClientUISystem::ExamineObject` | `0x1657B0` | `thiscall(this=GetUISystem singleton; uint iid)` | The examine request ([object-selection-use.md](object-selection-use.md)). |
| `ClientUISystem::GetUISystem` | `0x164D30` | `cdecl -> ClientUISystem*` | |

`AcSelection` tracks the selected-iid global `0x471E54` plus the health push and the
display name; `AcSelectionMana` (v186) rides under its seqlock with the item-mana answer. A local `SetSelectedObject(iid,0)` does not drive either
`RecvNotice_SelectionChanged`; which of the two is the "real" combat-target signal is
not established (value differences between them are call-ordering artifacts), and
neither is needed.

## World-object names (`GetObjectName` NameType; WT-2, #2199)

Live-verified 2026-10-01 (Holtburg, +Rethree) with
[`re/tools/frida/world_name_probe.js`](../tools/frida/world_name_probe.js), on the main
thread (a one-shot `Client::UseTime` entry listener), weenies looked up through the
`CObjectMaint` weenie table (the bridge's `WeenieLookup`):

- **Instance `0x18F510` prologue** (the bridge's v115 world-name query compares these 16
  bytes once before its first call): `83 ec 0c 8b 44 24 14 85 c0 53 55 56 8b f1 57 89`
  (`sub esp,0xC; mov eax,[esp+0x14]; test eax,eax; push ebx; push ebp; push esi; mov esi,ecx`).
- **Static `0x18F840`** (retail's tooltip calls it; never called by us) is `cdecl char*(uint32
  iid, NameType, int)`: when the third argument is nonzero and the iid is the player's it
  returns a cached player-name string; otherwise it looks the weenie up (`0x1583F0`, cdecl
  `(iid)`) and returns `instance->GetObjectName(NameType, 0)`, or null for no weenie. So
  calling the instance with `(2, 0)` on our own lookup is what retail's tooltip shows.
- **The returned `char*` is one shared static buffer** that every call overwrites (a
  shorter name leaves the old tail past its NUL). Copy at once, to the NUL.

| Object | iid | wcid | itemType | (0,0) | (1,0) | (2,0) NAME_APPROPRIATE |
|---|---|---|---|---|---|---|
| corpse | `0x800001E6` | 21 | `0x200` | Corpse of Brown Rat | Corpse of Brown Rats | Corpse of Brown Rat |
| ground item | `0x800008F4` | 12759 | `0x8000` | Academy Wand | Academy Wands | Academy Wand |
| ground stack (25) | `0x800002D1` | 273 | `0x40` | Pyreal | Pyreals | Pyreals |
| chest | `0x7A9B4013` | 143 | `0x200` | Chest | Chests | Chest |
| door (ShowNever) | `0x7A9B401F` | 412 | `0x80` | Door | Doors | Door |
| the player | `0x50000016` | 1 | `0x10` | +Rethree | +Rethrees | +Rethree |
| NPC | `0x7A9B4041` | 14930 | `0x10` | Wedding Planner | Wedding Planners | Wedding Planner |
| bogus | `0x8FFFFFF0` | -- | -- | no weenie (not called) | | |

NameType 0 is the singular, 1 the plural, 2 the plural for a stack of more than one and the
singular otherwise. No call faulted. The bridge's world-name query uses `(2, 0)`.

**Retail's selection name (#2299).** `gmToolbarUI::HandleSelectionChanged` (RVA `0xC0010`) sets the
toolbar's selected-object name (`m_pSelObjectName`) from `GetObjectName(2, 0)`. For a stack of more than
one (`_stackSize`, `+0xF8`) it formats `"%d %hs"` (format at RVA `0x3B58A8`): "25 Pyreals". A coin stack
the player owns reads `"%d %hs (of %d)"` (RVA `0x3B58B8`), the third number the player's coin total
(quality `0x14`). A single object reads the name alone. Read from the live code's immediates (Frida,
read-only, 2026-10-02). Mattekar's target frame titles a stack the same way. The coin branch tests
`ACCWeenieObject_IsCoinstack` (the weenie's class is the coin-stack class, the Pyreal, WCID 273) and
`IsOwnedByPlayer`, and formats whatever the count ("1 Pyreal (of 5120)"); Mattekar takes the total as
the Pyreals the inventory snapshot holds (#2301). Retail asks no "how many" question for a split: the
same handler shows a stack-size entry box and slider on the toolbar, with no words.

## Appraisal (`SetAppraiseInfo`)

- **`__cdecl`, exactly 2 args**: the entry ends in a bare `ret` and the caller cleans
  `add esp, 8` at `0x15C867`. `ecx` is scratch (not an implicit `this`); returns bool.
  A pass-through hook with the wrong arity corrupts the stack.
- `info` is a **stack-owned** `AppraisalProfile` built by the caller (`0x15C82C`) at
  `esp+0x54`, unpacked by RVA `0x1B4A30`, and destroyed right after the call. Copy it
  synchronously; retaining the pointer is a use-after-free.

```
AppraisalProfile +0x04 success_flag
                 +0x08 CreatureAppraisalProfile*
                 +0x10 WeaponProfile*
                 +0x14 ArmorProfile*
                 +0x18/+1C/+20/+24/+28/+2C int/int64/bool/float/string/DID tables

Creature +0x04/+08/+0C/+10/+14/+18 Strength/Endurance/Quickness/Coordination/Focus/Self
         +0x1C/+20/+24 current health/stamina/mana
         +0x28/+2C/+30 maximum health/stamina/mana
Armor    +0x04..+0x20 slash, pierce, bludgeon, cold, fire, acid, electric,
         nether float protection modifiers (in-memory order)
Weapon   +0x04 damage type, +0x08 skill, +0x0C time, +0x10 damage
         +0x18 variance(double), +0x20 damage_mod(double), +0x38 offense(double)
```

- The weapon doubles begin at `+0x18` (8-byte alignment); reading them at `+0x14`
  produces plausible-looking garbage.
- **The in-memory armor order is already the semantic order** (`raw[6]` electric,
  `raw[7]` nether), proven against the client's own examine panel. Copy the eight
  floats straight through; do not transpose. A single sample cannot check this
  because nether is neutral (1.0) on ordinary loot; a swapped pair needs two samples
  whose values differ. The wire order is a separate, open question
  ([item-detail-appraisal.md](item-detail-appraisal.md)).
- Typed property helpers: `InqInt` RVA `0x1B48E0`, `InqFloat` RVA `0x1B4970`.
- Presence bits distinguish an absent property from a legitimate zero. Never parse
  the rendered examine-panel text.

Creature attributes were verified live with a passive probe of
`CreatureAppraisalProfile::UnPack` (RVA `0x1B7240`, entry `8B 51 34`) and disassembly
of `InqAttribute` (`0x1B6E30`, jump table `0x1B6EAC`). Attribute ids 1..6 read the
six words at +4..+24; each query returns false for zero, so zero attributes are
unavailable: retail's `AttributeInfoRegion::Update` (VA `0x4F29F0`) then prints the
wide string at RVA `0x3B2014`, read live as `"???"`, and Mattekar's Details shows that
row as `???` too (#2283). Quickness (id 3) precedes Coordination (id 4) in memory.
An Agent of the Arcanum appraisal returned 212/170/120/195/220/230 in that native
order, with H/S/M 85/180/230. The bridge copies synchronously under SEH, sets
`HAS_CREATURE_ATTRIBUTES` after all six reads, and leaves it clear on failed
appraisal. The v121 tail uses display order: Strength, Endurance, Coordination,
Quickness, Focus, Self. Existing appraisal offsets and the UI-event stride stay fixed.

Why a failed appraisal has none (live 2026-10-02, +Rethree,
`re/tools/frida/creature_attributes_probe.js`): `UnPack` reads the wire as ACE's
`CreatureProfile` writes it -- flags, health, max health, then ONLY under `flags & 8`
(ACE `ShowAttributes`, which ACE sets only on a successful appraisal) strength,
endurance, quickness, coordination, focus, self, stamina, mana, max stamina, max mana,
and under `flags & 1` the highlight word. Without bit 8 it zeroes the six attributes and
stamina/mana with their maxima; it keeps no copy of the flags. `operator=` (RVA
`0x1B6DD0`) and the constructor (`0x1B70D0`) copy or zero exactly the 13 words
+0x04..+0x34 (static analysis; Chorizite's entry points agree), the last being the
enchantment bitfield at +0x34. A Drudge Skulker (success 1) sent flags `0x8` and
70/60/110/90/15/15 in id order with 42/42, 80/80, 15/15, and retail's own examine panel
showed Strength 70, Endurance 60, Coordination 90, Quickness 110, Focus 15, Self 15 above
Health/Stamina/Mana; an Olthoi Queen (success 0) sent flags `0x0` and health 308/308 only.

### Player and creature examine text (v156, #3804)

`gmExaminationUI::RecvNotice_SetAppraiseInfo` picks the player panel (`CharExamineUI`) when
string 5 or int `0x105` is present, else the creature panel for a creature, and calls the panel's
`SetAppraiseInfo` (vtable slot 1) synchronously inside `CM_Examine::SendNotice_SetAppraiseInfo`
(live backtrace: return `0x6B05F7`), on the client thread. VAs (2015 build):

| VA | function | notes |
|---|---|---|
| `0x4B4EF0` | `CharExamineUI::SetAppraiseInfo` (vtable `0x7B0574`) | thiscall, `ret 8`; ends by calling `0x4B4610` |
| `0x4B4690` | `CreatureExamineUI::SetAppraiseInfo` (vtable `0x7B0568`) | thiscall, `ret 8`; ends by calling `0x4B4610` |
| `0x4B4610` | `BasicCreatureExamineUI::SetAppraiseInfo` | sets the level text (int 25) |
| `0x4ABF30` | `BasicCreatureExamineUI::AddLineToMiscInfo` | thiscall(label, value: `PStringBase<ushort>*`, int flag), `ret 0xC` |
| `0x466830` | `UIElement_Text::GetText` | thiscall(out `PStringBase<ushort>*`) -> out, `ret 4` |
| `0x467AE0` | the text reset `UIElement_Text::SetText` (`0x46A740`) runs first | thiscall(this) |

`CharExamineUI` text fields: heritage `+0x90` (int 113 gender, int 188 heritage -> `0x5B6B90`:
"Male Sho"), profession `+0x94` (int `0x105` CharacterTitleId -> `0x5C7EB0`, "Life Caster"; else
string 5, an NPC's "Herald"), PK status `+0x98` (the weenie's vtable `+0x20`/`+0x24`: "Player
Killer", "Player Killer Lite", "Non-Player Killer"), allegiance name `+0x9C` (string 47 when int 30
rank >= 1; reset first), misc list `+0x8C`. The fill also sets the owner's title text
`[[this+0x70]+0x610]` to the rank title and name (int 30 via `0x5B7A40`; "+Kaito Ren" at rank 0).
`CreatureExamineUI` sets its creature type at `+0x90` (int 2 -> `0x5B6A90`, "Drudge"). Heritage is
always set; profession, PK status and creature type only when the fill has one, so the bridge resets
them before the fill and reads them after.

Misc rows, in order (`AddLineToMiscInfo` label / value; static strings from the fill): `Society:`
(value "Celestial Hand ~ Adept" etc., ints 281 and 287-289; flag 1 when the examined character is in
your society, 2 when in a rival one -- the only nonzero flag), `Monarch/Patron:` or `Monarch:` +
`Patron:` (strings 21, 35), `%d Follower(s)` / `Alleg. Monarch:`, `Head/Chest/Groin`,
`Bicep/Wrist/Hand`, `Thigh/Shin/Foot` (`AL: %s/%s/%s`, `*` marks an unenchantable value), the rating
rows (`Dmg/CritDmg` `Rating:` / `Resist:`, `Overpower %`, `PK Dmg/Res`, `DoT/Life:`; ints 307, 308,
313-316, 323, 350, 351, 381, 382, 386, 387), `Fellowship:` (string 10), `Arrived in Dereth:` (string 43), `Time in Dereth:`
(int 125), `Chess Rank:` (181), `Fishing Skill:` (192), `Has never died` / `Deaths:` (43),
`Titles Earned:` (262), `Enlightenment:` (390), and `* = Unenchantable`; empty label and value rows
are spacers. The creature panel adds only the rating rows, when nonzero.

Live (2026-11-02, `re/tools/frida/char_examine_probe.js`): +Kaito Ren examined himself -> "Male Sho",
"Life Caster", "Non-Player Killer", title "+Kaito Ren", spacer, `AL: 0/100/100`, `AL: 90/90/0`,
`AL: 100/100/20`, spacer, `Dmg/CritDmg` `Rating: 5/0`, spacer, `* = Unenchantable`, level 999; a
Town Crier -> "Male Aluvian", "Herald", title "Town Crier"; a Drudge Skulker -> creature type
"Drudge", level 8, no rows.

## Text-only combat channels

- **Spell projectile damage** has no typed attacker/defender notification from ACE;
  the only client boundary is F7E0 `ServerMessage` with `ChatMessageType::Magic`
  (`0x07`): dispatch `CM_Communication::DispatchUI_TextboxString` `0x2A5E90`, stable
  receive leaf `ClientCommunicationSystem::Handle_Communication__TextboxString`
  `0x181570` with `(PStringBase<char>* message, uint32 chat_type)`. The bridge parses
  only ACE's canonical hit/drain/resist sentences there.
- **Lethal hits:** ACE omits the physical `AttackerNotification` and the magic hit
  sentence after the target dies but delivers the flavored sentence through
  `HandleVictimNotificationEvent`; the bridge publishes it verbatim as tagged
  `AC_UI_COMBAT_TEXT`, never parsed. Do not synthesize a record from
  `QueryHealthResponse == 0` (it fabricates amount/type zero).
- **Drained vital** (v126, #2376): a drain line names the vital after "points of" / "points of
  your"; the combat record carries `AC_UI_COMBAT_STAMINA` or `AC_UI_COMBAT_MANA` (neither = health).
  Live 2026-10-03: Enfeeble Other I on a Drudge Skulker printed (0x07) "With Enfeeble Other I you
  drain 10 points of stamina from Drudge Skulker." and v125 published it as a 10-point health hit.
- **Heals, restores and periodic ticks** (v126, #2341 S3; ADR 0013 amendment): ACE sends no typed
  event for these, only TextboxString lines. The bridge parses exactly these grammars
  (`bridge/src/vital_text.h`, tested by `bridge/tests/vital_text_channel_test.cpp`) into
  `AC_UI_EVENT_VITAL_CHANGE` records, only when the magic combat parse did not take the line. ACE
  ends each line with a newline (trimmed). "Live" = seen on +Rethree with
  `re/tools/frida/combat_text_probe.js` (printed inside TextboxString, ret `0x8831e`), 2026-10-03.

  | Line (ACE source) | Chat type | Record | Evidence |
  |---|---|---|---|
  | `You cast <spell> and restore <n> points of your <vital>.` (WorldObject_Magic boost, self) | 0x07 | restore | live: "You cast Incantation of Heal Self and restore 124 points of your health." |
  | `You cast <spell> and drain <n> points of your <vital>.` (boost, self) | 0x07 | loss | ACE source |
  | `With <spell> you restore <n> points of <vital> to <target>.` (boost, other) | 0x07 | outgoing restore | ACE source (ACE refuses Heal Other on a creature: "... cannot be cast on Drudge Skulker.") |
  | `<caster> casts <spell> and restores <n> points of your <vital>.` | 0x07 | restore, name | ACE source |
  | `You gain <n> points of <vital> due to ...` / `You lose ...` (transfer) | 0x07 | restore / loss | live: "You gain 0 points of health due to casting Drain Health Other I on Drudge Skulker" |
  | `You [expertly ]heal yourself for <n> <Vital> points.[ Your <kit> has <k> uses left.]` (Healer) | 0x00 | restore (expertly = critical) | ACE source (no tool applies a kit to a target) |
  | `You [expertly ]heal <target> for <n> <Vital> points.[...]` | 0x00 | outgoing restore | ACE source |
  | `<healer> heals you for <n> <Vital> points.` | 0x00 | restore, name | ACE source (needs a second player) |
  | `The <item> restores <n> points of your <Vital>.` / `takes` (Food) | 0x00 | restore / loss | live: "The Health Draught restores 10 points of your Health.", "The Potion of Healing restores 25 points of your Health." |
  | `You receive <n> points of periodic healing.` / `harm.` (EnchantmentManager) | 0x06 (0x00 with aetheria_heal_color) | periodic restore / loss | ACE source |
  | `You receive <n> points of periodic damage.` / `nether damage.` (Player.TakeDamageOverTime) | 0x06 / 0x07 | periodic loss | ACE source |
  | `You <verb> <target> for <n> points of periodic nether damage!` | 0x07 | outgoing periodic loss | live: "You twist Drudge Skulker for 8 points of periodic nether damage!" (Destructive Curse I) |
  | `You bleed <target> for <n> points of periodic health damage!` | 0x16 | outgoing periodic loss | ACE source |
  | `With Surge of Affliction you <verb> <n> points of health from <target>!` | 0x07 | outgoing periodic loss | ACE source |

  Not parsed: "You fail to heal ...", "<healer> fails to heal you.", "... is already at full
  health!", "You cast <spell> on <target>" (an enchantment), the two-vital self transfer ("You cast
  ... on yourself and lose ... and also gain ...").
- **The lines the handlers print** (v109, re/offsets/chat.md "Combat lines"): every hooked
  handler prints its own line through `AddTextToScroll` while it runs, so the bridge holds back
  every system-text line printed inside one and publishes the other combat lines (chat types
  0x06, 0x15, 0x16) as system text.

## Driver exports

`SetSelectedObject` `0x18D110`, `AutoTarget` `0x16C9D0`, `SetCombatMode` `0x16CB80`,
`SetRequestedAttackHeight` `0x16D640`, `EndAttackRequest` `0x16CE30`, missile/melee
send-leaves `0x2AACC0` / `0x2AAB70`, and `GetDefaultCombatMode` `0x16C050`
`thiscall(this, quiet) -> COMBAT_MODE` (2=MELEE 4=MISSILE 8=MAGIC). Use the
equipped weapon's default mode; forcing MELEE with a bow wielded leaves the
character peaced and no attack goes out.

Frida 17 dropped the legacy `Memory.readU32` / `readUtf8String` free functions: use
`NativePointer.prototype.readU32()` etc.

## Reproduce

```
# client in-world first (mcp launch_client, or ac_login.py), near hostile mobs
cd re/tools/frida
py ac_ui_events.py --watch 30              # passive: health re-polls on the selected target
py ac_ui_events.py examine 0x<iid>         # appraise_info + ExamineObject round trip
py ac_ui_events.py attack  auto 2 1.0      # equipped-weapon mode; combat notifications
py ac_ui_events.py attack  auto 2 1.0 4    # force MISSILE (5th arg = COMBAT_MODE override)
```
