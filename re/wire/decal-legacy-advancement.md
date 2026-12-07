# Decal legacy Hooks advancement records

The matched public sweep calls attribute selector 1, skill selector 34 and
vital selector 2. These exact inputs are retained in the authored probe:
generate-sweep.py supplies Context.Attribute/Skill/Vital, initialized to
1/34/2 by Sweep.cpp. The stock S_OK results are:

| Getter group | Stored fields | Observed values |
| --- | --- | --- |
| AttributeClicks, AttributeStart, AttributeTotalXP | ranks, initial level, points spent | 190, 9809, -275528652 |
| SkillClicks, SkillFreePoints, SkillTotalXP | wire ranks, wire initial level, wire experience spent | 226, 5000, -194476858 |
| VitalClicks, VitalTotalXP | secondary attribute ranks and points spent | 196, -9537099 |

The XP values use signed 32-bit presentation, agreeing with the modern child
getters on those records. These are advancement records, not effective values:
attribute formulas, enchantments and vitae do not replace their stored fields.
Native reads the current accepted player description and private quality
updates; it adds no advancement calculation or new state store.

The installed legacy Core enums assign current attributes 1-6 in the same
strength/endurance/quickness/coordination/focus/self order as the description.
The existing maximum/current vital pairs 1/2, 3/4, 5/6 share one advancement
record each. The public control covers health selector 2; distinct generated
records exercise the other mappings and paired selectors on native.
Skill selectors use their record ID directly. Base attribute 7-12, base vital
7-9 and base skill aliases are not normalized from enum names alone; their
positive stock behavior has not been observed in this sweep.

Native returns zero for unavailable records or unsupported selector ranges,
E_POINTER for a null output, and clears the projected values with character
leave. Those boundary choices are native behavior, not measured stock HRESULT
claims. Generated wire cases cover all eight getters with distinct records,
signed high-bit XP, private changes and logout. The matched stock records and
authored probe stay private on the LAN NAS under
`AC/Reports/6814/20261204-paired-v3/` and
`AC/Reports/6787/sweep1-probe-v3/`.
