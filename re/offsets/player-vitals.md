# Player vitals

How the 2015 client stores the local player's vitals (health, stamina, mana -- each
a current value and a buffed maximum), and how the bridge publishes them
(`AcVitals`) so a reader can present them without becoming authoritative. RVAs
off the fixed image base `0x400000`. Probe: `re/tools/frida/ac_vitals_probe.py`.

Vitals live in the weenie's quality system (`CACQualities`), not the physics object
table. The three vitals are secondary attributes: a stored CURRENT value the server
updates on damage/heal, plus a MAXIMUM the client computes from the governing
primary attribute and any active enchantments.

## The data chain

```
player CPhysicsObj (global RVA 0x444D68)
  +300  -> ACCWeenieObject (weenie; LongHashData id @ +8 == player iid)
    +0x14C -> CACQualities (m_pQualities)
      +0x38 -> embedded CBaseQualities base (vtable)
      +0x60 -> AttributeCache (_attribCache)
        +0x08 -> endurance primary Attribute*   (health/stamina governor)
        +0x18 -> self primary Attribute*         (mana governor)
        +0x1C -> health  SecondaryAttribute*
        +0x20 -> stamina SecondaryAttribute*
        +0x24 -> mana    SecondaryAttribute*

Attribute            { +0x04 _level_from_cp, +0x08 _init_level, +0x0C _cp_spent }
SecondaryAttribute   { Attribute base, +0x10 _current_level }   ; _current_level = LIVE current vital
```

The `CPhysicsObj +300 -> ACCWeenieObject` hop is the same one the inventory gather
uses (`P_WEENIE`, [inventory-wield.md](inventory-wield.md)).

Decode anchors: `ACCWeenieObject::CanJump` (RVA `0x18D230`) reads `m_pQualities`
at `0x18D23C` (`mov eax,[esi+0x14C]`); `CACQualities::InqAttribute` (RVA
`0x192700`) reads `_attribCache` at `0x192703` (`mov ecx,[ebx+0x60]`);
`AttributeCache::InqAttribute2nd` (RVA `0x1CDA20`) is a jump table on the
secondary stype whose health/stamina/mana cases read cache `+0x1C`/`+0x20`/`+0x24`
and copy the four dwords, with `_current_level` last at `+0x10`.

## Current vs. maximum

- **CURRENT** = `SecondaryAttribute._current_level` (`+0x10`), the numerator of the
  client's own vital bar. A plain 4-byte load.
- **MAXIMUM (buffed)** is not a stored field. `CACQualities::InqAttribute2nd(stype,
  uint* out, int raw)` at RVA `0x192D20` (thiscall, `ret 0xC`) computes it: for the
  Max stypes it calls `InqAttribute2ndBaseLevel` (`0x192A20`, which folds in the
  governing primary via a spell/enchantment lookup at `0x415730`) and applies vital
  enchantments. Reproducing that from raw fields drops buffs, so the bridge calls
  the getter (inside SEH, on the client thread) and falls back to the unbuffed
  formula only if the call faults. The unbuffed formula matches the getter exactly
  on an unbuffed character:
  `health = floor(endurance/2) + health_base`, `stamina = endurance + stamina_base`,
  `mana = self + mana_base`, where `*_base = _init_level + _level_from_cp`. Only
  health halves its governing primary.

`STypeAttribute2nd`: `MaxHealth=1, Health=2, MaxStamina=3, Stamina=4, MaxMana=5,
Mana=6` (odd = Max, even = current).

## Bridge design

1. **Protocol** (`ac_bridge_protocol.h`): `AcVitals`, a single-buffered seqlocked
   channel; `AcVitalPair { current, max }` x3 plus `flags` (`AC_VITALS_VALID`),
   `player_iid`, and a reserved word (40 bytes, x86 == x64, size-asserted). A
   cleared VALID bit means unknown (pre-world / char-select / transient fault), not
   zero vitals. The bridge republishes only when a value or the valid/player state
   changes.
2. **Bridge** (`bridge/src/object_walk_vitals.cpp` GatherVitals/PublishVitals):
   SEH-guarded gather each frame. On logout (no player) it publishes one INVALID
   snapshot so readers stop presenting the old character's bars.
3. **Reader** (UE `UAcVitalsDomain`): presentation only; UE never writes vitals.
