# Decal character detail getters

## Legacy experience and option fields

The public paired SDK sweep returned TotalXP_64 = 191226310247 and
TotalExp = -2047218073 on stock. The latter is the low 32 bits interpreted
as signed, not saturation and not a second experience counter. UnassignedXP_64
and UnassignedExp both returned zero. Native projects the legacy getter from
the same accepted int64 quality (1 total, 2 unassigned), preserving the signed
low-word representation independently of the modern 64-bit getter.

Stock CharacterOptions returned 1355064650 and CharacterOptionFlags returned
43288320 (0x02948700). These match the module's primary and secondary bitfields.
The secondary field uses the decoder's existing default when absent from the
module. Positive generated packets give the fields distinct nondefault words,
and give both XP counters nonzero high words and negative signed low words.
Private XP updates must be visible through both old and modern getters;
leaving a character clears the values with the existing character lifecycle.

## Vitae

Stock reports a positive Vitae value of 5 for the retained character's penalty.
Native uses the accepted enchantment registry's dedicated vitae multiplier,
with the existing retail percentage presentation rule (gmVitaeUI::Update):
100 minus the integer part of multiplier times 100 plus 0.5. No active penalty
reports zero. A generated 0.95 modifier and its removal exercise the public
getter; the registry owns classification and lifecycle, as for the other
character projections. The calculation is a projection of accepted state, not
a change to gameplay or enchantment evaluation.

Private stock evidence remains on the LAN NAS under
`AC/Reports/6814/20261204-paired-v3/`.

## Identity and rank

The scoped public PlayerDescription capture contains integer quality 188 = 1
and 113 = 2, and string quality 5 = War Mage; strings 3 and 4 are absent.
The public Race, Gender and ClassTemplate reads for that generated character
are Aluvian, Female and War Mage. The numeric qualities select the heritage
and gender names from the player's existing character-generation DAT record
0x0E000002; the class reads the accepted string (SDK keyTitle, 5). This avoids
inventing missing string properties or baking a heritage name into the host.
Other heritage/gender combinations are covered with generated DAT-name objects,
not claimed as additional stock captures. A missing DAT/name returns an empty
native string, with a loader diagnostic if the record cannot be read.

Rank projects integer keyRank (30), following the public SDK's named quality.
The retained stock control has no rank entry and returns zero. Positive native
fixtures exercise a supplied rank and a private change; a positive stock rank
control is queued separately, so that mapping remains inferred beyond zero.

## Legacy augmentation list

Despite the API names, AugmentationCount, Augmentation(index) and
AugmentationArray enumerate all private integer VALUES, not just the qualities
named by eAugmentations and not property keys. The stock count is 15, the first
indexed value is 2277, and all 15 array elements match the accepted integer
table in ascending numeric key order: 5, 7, 20, 24, 25, 43, 98, 113, 125, 129,
139, 188, 326, 354, 355. The later login capture has the same values except the
elapsed Age value. Zero-valued entries count and appear in the array.
AugmentationExists remains a separate lookup by the requested quality key.

Native returns a one-dimensional, zero-based VT_I4 SAFEARRAY with those current
values. Generated positive packets include ordinary and augmentation-named
keys, zero and negative values, plus private insertion/removal and character
leave. Native invalid indices return E_INVALIDARG; no invalid stock call was
made to establish a boundary HRESULT. The full public login schema/property
map remains private under AC/Reports/6617/20261204-scoped-login-stock/.

Spell-bar counts, ordered values and arrays, the legacy quickslot view and
normal-level XP-to-next are specified in [decal-character-bars.md](decal-character-bars.md).
