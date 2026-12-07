# Decal legacy Hooks current skill values

The paired public SDK sweep calls IACHooks.Skill(eCurrentWarMagic), selector
34. Stock returns 9720; native returns 5226. The modern ICharacterStats child
for War Magic reports Base and Buffed 10226 on both, Bonus 5000 and Increment
226. The legacy train-level read also agrees at 3. These are separate APIs;
the modern child agreement does not establish a legacy current skill value.

Native was returning the stored skill start plus ranks only. The existing
accepted-state FDerivedQualities current calculation accounts for the stock
value: the 10226 base is multiplied by the character's 0.95 vitae, rounded to
9715, then the +5 JackOfAllTrades bonus gives 9720. This matches the retained
public observation without a new skill formula or gameplay calculation.

IACHooks current selectors use their modern numeric skill ID directly. In
particular current Summoning is 54, so selectors above 50 cannot all be treated
as base selectors. The public SDK also names base War Magic 84 and base
Summoning 104. A later generated normal-level control read selectors
34/84/54/104 as S_OK and 5/0/5/0 on both stock and native; the base-enum numbers
are not treated as aliases. This repair routes current IDs through the existing
HooksSkill effective query and
does not add inferred base-ID normalization. It uses HooksSkill's existing
missing-definition, missing-character and missing-table zero fallback.

Generated positive wire fixtures exercise three distinct current skills,
including 54, a vitae addition/removal, augmentation bonus and logout. They
reproduce the 9720 failure and verify that modern CharacterStats still follows
its separate projection. SkillTrainLevel and the other legacy advancement
getters are unchanged. No automatic-spell-choice causation is claimed.

Private public-SDK evidence remains on the LAN NAS under
`AC/Reports/6814/20261204-paired-v3/`; the supporting accepted integer map is
under `AC/Reports/6617/20261204-scoped-login-stock/`.
The normal-level selector control is under
`AC/Reports/6818/20261204-positive-stock/` and its native counterpart.
