# Decal WorldObject property projection

## Evidence boundary

The installed Decal SDK is observed through public API calls in a source-only
observer. Installed plugins are black boxes. Stock and native use the same
generated character, owned items, Arwic placement and server endpoint. Captures
remain private on the LAN NAS; no client or server implementation is copied.

## Observed API gaps

Stock Adapter WorldObject.LongKeys returns 21 keys for the identified, wielded
Training Wand. BoolKeys returns an empty list. Both getters throw
NotImplementedException (0x80004001) on native. The host reports unsupported
IWorldObject.EnumLongKey and EnumBoolKey. The double and string enumerators
share that native stub seam and require the same stock comparison.

The direct getter comparison uses explicit default sentinels to distinguish
absence from a stored zero. Both clients report ObjectClass=31, Category=0x8000,
Behavior=0x12, HasIdData=true and Container=the player. The following differ:

| Public SDK key | Stock | Native |
| --- | --- | --- |
| LongValueKey.WieldingSlot | 1 | 0x01000000 |
| UsageMask | 16 | absent |
| HookMask | 2 | absent |
| Model | 0x02000ED7 | absent |
| Flags | 18 | absent |
| CreateFlags1 | 0x102B8018 | absent |
| Unknown10 | 1 | absent |
| DoubleValueKey.Heading | 0 | absent |

Stock also enumerates long key 353 with value zero. The native fallback probe
does not query this non-enum key, so it establishes no value comparison for it.

All captured public FileService spell properties agree. These object API gaps
are confirmed independently of the remaining automatic-spell-selection failure;
neither gap is yet established as that failure's cause.

## Comparison needed before implementation

Observe indexed enumeration order and termination for all four value types,
including an empty table and the first index after the reported key count.
Compare the reported keys with direct existence/default reads. Include other
owned object classes and an unplaced inventory object; distinguish wielded
location masks from the stock WieldingSlot member using observed placement
data. Pair the public property values with the same object's create message
to identify optional-field presence without inventing meanings for SDK names.

The projection must reflect the current object and appraisal state for every
object class. It must not use a character, item id or spell-specific fallback.
Enumeration must agree with direct getters and must handle empty and invalid
index boundaries as stock does. Missing properties must preserve the caller's
supplied default rather than appear as stored zeroes.

## Indexed enumeration contract

The bounded stock probe covers 20 object classes, including the player, a
creature, NPCs, a door, clothing, armor, a sack, spell components, a wand and
a melee weapon. Each Adapter key list agrees with the corresponding raw
EnumLongKey, EnumBoolKey, EnumDoubleKey or EnumStringKey call at index zero
through the last key. The first two indices after the last key return -1.
Empty tables return -1 at index zero, without throwing. Observed table sizes
are 11-21 long keys, zero bool keys, 0-3 double keys and 1-3 string keys.

Stock key order is not numeric. This observation establishes indexed traversal
and membership, not a stable cross-object ordering guarantee. Native uses a
unique ascending order over its current projected keys. The remaining missing
creation properties are a separate projection gap; enumeration must not invent
values for them. Description flags do not put bool keys in an otherwise empty
stored bool table or make the stored bool accessors report presence. Appraisal string keys must be readable as
well as enumerable, with the create-object name remaining authoritative.

The paired create records identify Model as Physics.SetupId, UsageMask as
TargetType, HookMask as HookType and Unknown10 as Useability across the sampled
objects that carry those keys. The wielded wand and melee weapon both report
WieldingSlot=1 with Physics.Parent.LocationId=1, while their wielded masks differ
(0x01000000 and 0x00100000). Unwielded samples do not expose WieldingSlot.
CreateFlags1 preserves the signed 32-bit primary mask.

## Creation-property mappings

The minimal Flags rule that agrees with all 20 captured objects combines 1
when the create header carries stack count, 2 when physics carries position,
16 for the inscribable description bit, 32 when the create header carries uses
(structure, bit 10, and maximum structure, bit 11; every control carried both),
and 128 for the creature/container item type bits (0x10/0x200). A zero result is
absent, as on Letter From Home. This is an inference from the paired
observations, not an assertion about retail's implementation or any unobserved
flag bits.

UsesRemaining (92) is the create header's structure and UsesTotal (91) its
maximum structure, both listed by the long-key enumeration. Healing kits,
lockpicks and a Frost K'nath Essence reported 20/20 and 50/50 with Flags 48
before any appraisal; a mana stone, which carries neither field, reported
neither key and Flags 16 (#6735). As with Value, the native host reads the
create's uses ahead of an appraisal's; the observed controls never differed.

MissileType (218103825) is the create header's ammunition type (bit 8): an
atlatl and its darts both reported 4 from the create, before any appraisal, and
a melee weapon, which carries no ammunition type, reported none. Four weapon
keys come from the appraisal's weapon profile and appear only once an appraisal
carrying one arrives: WeapSpeed (218103839) is its weapon time, EquipSkill
(218103840) its skill, DamageType (218103841) its damage type mask and MaxDamage
(218103842) its damage. A Training Bastone reported 35, 46, 4 and 9; a Training
Atlatl, a launcher whose profile carries no damage of its own, reported 20, 47,
0 and 0, so a zero is present (#6753).

The same profile answers four double keys (#9569): Variance (167772171) is its
damage variance, AttackBonus (167772172) its offense, Range (167772173) its
maximum velocity and DamageBonus (167772174) its damage modifier. Stock values:

| Weapon | Variance | AttackBonus | Range | DamageBonus |
| --- | --- | --- | --- | --- |
| Singularity Sword | 0.16 | 1.07 | 0 | 1 |
| Singularity Bow | 0 | 1 | 27.3 | 1.9 |
| Singularity Crossbow | 0 | 1 | 27.3 | 2.1 |
| Gertarh's Throwing Dagger | 0.25 | 1 | 1 | 1 |
| Training Knife | 0.5 | 1 | 0 | 1 |

A zero is present here too. A caster and armour list none of the four. Mag-Tools
reads them for its item line: without Variance it shows no damage range.

The item mana reply (game event 0x0264: object, mana fraction, success), which
the client asks for when an owned item is selected, fires a ManaChange world
event and sets CurrentMana (107) and MaximumMana (108), listing both, whether or
not the item has mana. For an item without mana the server's reply is a failure
(success 0, fraction 0), and stock applies it all the same: the message hashes
of every no-mana reply in the evidence match that failed form, and each was
followed by a ManaChange listing 0 and 0. MaximumMana keeps the maximum already known, or is 0;
CurrentMana is the fraction times that maximum, rounded toward zero. Before any
appraisal both read 0, even on an Impious Staff with 600 of 3600 mana. Once an
appraisal had given a Sceptre of Syliph 90 of 100, a reply after it drained read
88 of 100, and the appraisal that followed read 89 (0.89 times 100 just under
89, so the product is not rounded to single precision). An appraisal carrying
either key is newer than an earlier reply, and a reply is newer than an earlier
appraisal or public update (#6752).

An appraisal's spell list (appraisal flag 0x10) holds the object's own spells
and the enchantments currently on it, each enchantment marked with the high bit
(0x80000000). Stock splits it: SpellCount (218103838) counts the object's own
spells and ActiveSpellCount (218103848) the enchantments, both present, zero
included, whenever the appraisal carries a list, and absent otherwise. The
indexed Spell and ActiveSpell methods return the two lists' ids in list order,
without the bit. A Heaume of the Inscrutable Mind read 4 and 0 in a pack and
while worn, then 4 and 8 once item buffs were cast on it; a buffed bastone
read 0 and 4 and a buffed shield 0 and 8, with ActiveSpell giving ids such as
4407 and 4417; a Nexus Celdon Breastplate read 3 and 0 with spells 909, 272 and
209. Objects whose appraisal carries no list (an unbuffed bastone) list neither
key (#6761). The native host answers an index outside a list with
E_INVALIDARG, which the evidence does not cover.

The other observed optional mappings are ItemSlots/PackSlots to the unsigned
capacity bytes, StackMax to MaxStackSize, AssociatedSpell to SpellId, Coverage
to Priority, EquipType to CombatUse, IconOutline to Effects, Unknown100000 to
RadarBlipColor, Unknown800000 to RadarBehavior and CreateFlags2 to the secondary
mask. Material uses the create MaterialType. Icon, IconOverlay and IconUnderlay
omit the 0x06000000 DAT base. IconUnderlay is present with zero whenever the
secondary header exists, even when its explicit underlay bit is clear (the
Blackmoor's Favor control). Burden is the create header's burden when carried.
Stock reports Value=-1 when neither create nor appraisal supplies it.
Presence follows the field's header bit, including a stored zero, rather than
the numeric value's truthiness. Container and Wielder are absent as long-value
keys on unowned world objects, though the dedicated Container getter returns
zero there.

A public integer update (0x02CE) on a world object sets the long key with the
property's id, listing it, and fires no world-filter event: a kit's UsesRemaining
read 12 straight after an update to 12, with no appraisal between, and a later
appraisal read the same value. The server sends such an update for each change
after the create, so the native host reads it ahead of the create and any
appraisal; a removal (0x01D2) hides the key. A public instance-id update of the
wielder (0x02DA, key 3) sets Wielder and fires a storage change. The server
sends one with zero when an item is wielded from a pack and when it is
unwielded, so a weapon created in a pack, wielded and then unwielded reports
Wielder present with 0, where its create never carried one (#6735).

Apart from those updates, stock's Wielder is the physics parent: an item hung
from its wielder's body, not the wielder the create header names (#6751). A
create lists Wielder, as the parent's id, exactly when its physics description
carries a parent. Wands created wielded did; worn armour, clothing and jewellery,
whose headers name the player as wielder but which hang from no parent, did not,
in every create of the evidence. A physics parent event (0xF749) sets Wielder to
its parent and fires a storage change. The wield placement (game event 0x0023)
fires a storage change and leaves Wielder alone: a kite shield read 0 (from the
preceding wielder update) after its wield and the player only after its parent
event, while a ring and a stack of arrows, which get no parent event, kept 0.
The same held for a bow and a two-handed sword. An unwield leaves EquippedSlots
present at the zero the server sends before the item goes back to a pack. The
physics pickup event (0xF74A) that then lifts an unwielded weapon off the body
fires a storage change and leaves Wielder at that zero; the evidence has it only
for unwields.

Heading is present with physics position and reports clockwise degrees from
the rotated forward vector, wrapped to [0,360). The door and two NPCs provide
nonzero controls; the observed heading is the negative quaternion yaw modulo
360. ApproachDistance matches the optional create UseRadius, including a zero
when that field is present.

Slot (231735296) and SlotLegacy (218103817) are inventory ordinals, not
create-message fields (#6656). Stock keeps two lists per container: one for
items (container type 0) and one shared by packs (1) and foci (2). Slot is the
object's index in its list and is absent when the object is in none. SlotLegacy
is that index when it is above zero, is absent at index zero, and is -1 for an
object in no list: the character, worn or wielded items and world objects.
"Absent" means a read with a default returns the default. Stock computes both
keys only when they are read: neither is listed by the long-key enumeration,
and neither ever exists to the long existence query (the SDK's Exists), even
when a read returns an index or -1 (#6735). A plain SDK observer saw this on
pack items at index zero and above, the character, worn armour and clothing, a
wielded wand and a second wielded weapon, at login and across a wield and an unwield;
private evidence is in Z:\AC\Reports\6735\.
The lists follow the server: PlayerDescription and ViewContents give the order
(items and packs numbered separately); PutInContainer (0x0022) removes the item
from its old list, closing the gap, and inserts it at the message's slot,
moving later entries up; removal (0x0024), dropping and wielding take it out
and close the gap. Stock briefly shows a moved item at the front of its new
container when the container change (0x02DA) arrives before the 0x0022; the
settled order always matches the server's, and the host projects only that.
The controls moved, created, dropped, wielded and removed items in a backpack
and the main pack on a generated character; private evidence is in
Z:\AC\Reports\6656\.

Scale (167772170) is present whenever the physics description carries a scale
(HasScale, 0x80) and always reads zero: controls with scales 0.5, 0.67, 0.9, 1
and 1.75 on creatures, packs, foci, gems and tokens all reported 0 (#6657).
SalvageWorkmanship (167772169) is the create's workmanship float when primary
header bit 24 carries it (a flask reported 1, a loot breastplate 9) and is
absent otherwise. Both are listed by the double-key enumeration when present.

## Armour appraisal coefficients

An appraisal carrying the armour profile (mask `0x0080`) exposes seven synthetic
double keys. They are not entries in the appraisal's general float table.
The profile's float32 values are widened to double, including a stored zero.

| SDK key | Value | Decoded armour field |
| --- | --- | --- |
| SlashProt | `0x0A000000` | Slash |
| PierceProt | `0x0A000001` | Pierce |
| BludgeonProt | `0x0A000002` | Bludgeon |
| AcidProt | `0x0A000003` | Acid |
| LightningProt | `0x0A000004` | Electric |
| FireProt | `0x0A000005` | Fire |
| ColdProt | `0x0A000006` | Cold |

The shared generated armour in the paired public-interface sweep reports all
seven present and readable. Native must expose the same fields to Doubles,
DoubleExists and EnumDoubleKey whenever that optional profile exists, regardless
of object class. Replacing an appraisal with one that has no armour profile
removes these projected keys. The eighth decoded coefficient, Nether, does not
add a synthetic SDK key: `0x0A000007` already means Heading.

The wire stores coefficients in slash, pierce, bludgeon, cold, fire, acid,
nether, electric order. This differs from SDK key order, so projection uses the
decoded field names. Private paired evidence is retained under
`Y:\AC\Reports\6814\20261204-paired-v3\`.

Landblock (`0x0D000003`) is a stored projected long, not a test for a valid
physical position. All nine roles in that paired sweep enumerate it and report
it present. The player, creature and wielded caster report their stored cell;
the six inventory roles without a position report a present zero. Longs returns
that zero rather than the caller's default. The native projection follows the
decoded position's stored cell, including its default zero, without inventing a
HasPosition flag or changing coordinate-query validity. A subsequent position
update changes the value, and a replacement unpositioned description restores
zero.

## Stored bool presence and defaults

A public observer on stock queried Retained (91) and Inscribable (201326593)
on the generated armour, container and stack after identify. Both keys were
absent from enumeration; BoolExists returned false with an out-value of false.
Bools with defaults false and true returned false and true respectively. The
Adapter Values overloads preserved those same defaults and Exists was false.
The armour carried the inscribable description flag, so the flag does not
supply a stored bool or override a caller default. The retained flag was clear;
a live retained true-to-false transition was not measured.

Native reads stored bools from the current appraisal table, including a stored
false as present. Replacement appraisals replace that presence. Generated COM
fixtures cover absent, false, true and replacement states independently of
both description flags; their transition cases are regression coverage, not
additional stock observations. The stock rows are retained privately under
AC/Reports/6819/20261204-stock-contract/ on the LAN NAS.
