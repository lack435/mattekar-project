# Decal World object classes

Plugins sort world objects by `IWorldObject.ObjectClass` and
`IWorld.ByObjectClass`. Virindi Tank and Mag-Tools query the class for most
visible objects. The sidecar's World filter derives it from two words every
CreateObject carries: the public item type and the description flags
([create-object](../wire/create-object.md), fields 5 and 6).

## Evidence

- **Class values.** The installed DecalFilters type library defines
  `eObjectClass`, from `eUnknown` (0) to `eScroll` (42).
- **Assignment order.** The installed Decal 3.0 `DecalFilters.dll` keeps one
  debug label per assignment, in program order. The labels run `eMeleeWeapon`
  to `eSalvage`, then `ePlayer` to `eLockpick`, then `eFoci`, `eJournal`,
  `eSign` and `eBook`. Duplicate labels (`eFood`, `ePortal` and `eContainer`
  in the second group) appear once.
- **Bit names.** The retail item type and description flag names are in
  [the Chorizite enum notes](../chorizite/enums.md) (`ITEM_TYPE`) and the
  retail `BF_*` bitfield constants.
- **Oracle.** The source-only observer plugin
  (`tools/decal_plugin_host/TestPlugin`) logs each World object's class, item
  type, description flags, icon and name. Under real Decal on the retail
  client, those rows are Decal's own answers.
  `MattekarPlugins.exe --object-class-oracle <observer.tsv>` runs every
  distinct row through the sidecar's rules and reports each mismatch.

## Rules

1. **Item type.** The lowest bit in this table decides. Item type bits not
   listed (writable 0x2000, lockable 0x20000, lifestone 0x10000000,
   gameboard 0x80000000) assign nothing.

   | Bit | Retail name | Class |
   |---|---|---|
   | 0x00000001 | melee weapon | MeleeWeapon |
   | 0x00000002 | armor | Armor |
   | 0x00000004 | clothing | Clothing |
   | 0x00000008 | jewelry | Jewelry |
   | 0x00000010 | creature | Monster |
   | 0x00000020 | food | Food |
   | 0x00000040 | money | Money |
   | 0x00000080 | misc | Misc |
   | 0x00000100 | missile weapon | MissileWeapon |
   | 0x00000200 | container | Container |
   | 0x00000400 | useless | Bundle |
   | 0x00000800 | gem | Gem |
   | 0x00001000 | spell components | SpellComponent |
   | 0x00004000 | key | Key |
   | 0x00008000 | caster | WandStaffOrb |
   | 0x00010000 | portal | Portal |
   | 0x00040000 | promissory note | TradeNote |
   | 0x00080000 | mana stone | ManaStone |
   | 0x00100000 | service | Services |
   | 0x00200000 | magic wieldable | Plant |
   | 0x00400000 | cooking base | BaseCooking |
   | 0x00800000 | alchemy base | BaseAlchemy |
   | 0x01000000 | fletching base | BaseFletching |
   | 0x02000000 | (unnamed) | CraftedCooking |
   | 0x04000000 | alchemy intermediate | CraftedAlchemy |
   | 0x08000000 | fletching intermediate | CraftedFletching |
   | 0x20000000 | tinkering tool | Ust |
   | 0x40000000 | tinkering material | Salvage |

   The class labels follow the bits in ascending order, so the names pair
   one to one. `Plant` on the magic-wieldable bit is the one pairing the
   names alone do not explain. The oracle settles it.

2. **Description flags** override the item type. The first listed bit
   decides. Openable comes last, so a corpse stays a corpse.

   | Bit | Retail name | Class |
   |---|---|---|
   | 0x00000008 | player | Player |
   | 0x00000200 | vendor | Vendor |
   | 0x00001000 | door | Door |
   | 0x00002000 | corpse | Corpse |
   | 0x00004000 | lifestone | Lifestone |
   | 0x00008000 | -- | Food |
   | 0x00010000 | -- | HealingKit |
   | 0x00020000 | -- | Lockpick |
   | 0x00040000 | -- | Portal |
   | 0x00000001 | openable | Container |

   Our retail references do not name the four bits above lifestone. They
   continue the ascending order of the labels, and the oracle confirms them.

3. **Foci.** A Misc object with description bit 0x00800000 is Foci. The
   retail item-use check treats that bit like a pack. In the oracle runs
   every object with it was a "Foci of ..." misc item, and Decal classed
   each as Foci. A misc item without the bit stayed Misc.

4. **Informational objects.** An object still unclassified with the
   writable item type and the book flag (0x100) is a Journal when it is
   inscribable (0x2), a Sign when it is stuck (0x4), and otherwise a Book.

5. **NPCs.** A Monster without the attackable flag (0x10) is an NPC.

## Oracle runs

Retail client with real Decal 3.0 on the private ACE: a starting area,
Holtburg, and spawned healing kit, lockpick, pack, foci, mana stone, trade
note, salvage and salvage bag. All 102 distinct rows matched. They cover
29 classes: Unknown, MeleeWeapon, Armor, Clothing, Monster, NPC, Player,
Vendor, Door, Portal, Lifestone, Food, Money, Misc, MissileWeapon,
Container, Gem, SpellComponent, WandStaffOrb, TradeNote, ManaStone,
BaseCooking, HealingKit, Lockpick, Book, Sign, Foci, Ust and Salvage.
Jewelry, Key, Bundle, Plant, the other crafting classes, Corpse, Journal
and Services follow the same tables but no oracle row carried them yet.

## Gaps

Decal also assigns `eHousing` and `eScroll`. No oracle row carried either,
so the sidecar does not assign them yet. Those objects keep their item type
class.
