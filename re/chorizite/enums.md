# AC Client Enums

Game enums extracted from Chorizite C# bindings over acclient.exe (2015 build, fixed base 0x400000).

Source: `Chorizite.NativeClientBootstrapper/AcClient/enum.cs`, `Chorizite.NativeClientBootstrapper/AcClient/_Enums.cs`

No addresses in this file -- these are pure enum definitions with no delegate bindings.
`_Enums.cs` is largely commented-out duplicate content; canonical values come from `enum.cs`.

---

## UI Element IDs

```
UIElement_ID / UIElementType  (UInt32)
  SBOX = 0x1000049A   // SmartBox -- 3D render area
  CHAT = 0x10000601   // Chat window
  FCH1 = 0x10000505   // rgFloatingChatWindows[0]
  FCH2 = 0x1000050E   // rgFloatingChatWindows[1]
  FCH3 = 0x1000050F   // rgFloatingChatWindows[2]
  FCH4 = 0x10000510   // rgFloatingChatWindows[3]
  EXAM = 0x100005F7   // Examination UI
  VITS = 0x100005FA   // m_pStackedVitals
  SVIT = 0x100006D5   // m_pSideBySideVitals
  ENVP = 0x100005FD   // Vendor/trade/loot window
  PANS = 0x100005FF   // Inventory / options / etc
  TBAR = 0x10000603   // Toolbar (shortcuts, backpack icon)
  INDI = 0x10000611   // Link status / X / etc
  PBAR = 0x10000613   // Jump/power bar
  COMB = 0x100006B5   // Combat bar
  RADA = 0x100006D2   // m_pSmartBoxRadar
```

---

## UIMode

```
UIMode  (no underlying type specified -- default int)
  None                   = 0
  IntroUI                = 0x10000001
  DisconnectedUI         = 0x10000002
  DataPatchUI            = 0x10000003
  CreditsUI              = 0x10000005
  GamePlayUI             = 0x10000008
  EpilogueUI             = 0x10000009
  CharacterManagementUI  = 0x1000000A
  CharGenMainUI          = 0x1000000B
```

---

## Combat

### COMBAT_MODE

```
COMBAT_MODE  (UInt32)
  UNDEF_COMBAT_MODE    = 0x0
  NONCOMBAT_COMBAT_MODE = 0x1
  MELEE_COMBAT_MODE    = 0x2
  MISSILE_COMBAT_MODE  = 0x4
  MAGIC_COMBAT_MODE    = 0x8
  VALID_COMBAT_MODES   = 0xF
  COMBAT_COMBAT_MODE   = 0xE
```

### CombatStyle

```
CombatStyle  (UInt32)
  Undef_CombatStyle          = 0x0
  Unarmed_CombatStyle        = 0x1
  OneHanded_CombatStyle      = 0x2
  OneHandedAndShield_CombatStyle = 0x4
  TwoHanded_CombatStyle      = 0x8
  Bow_CombatStyle            = 0x10
  Crossbow_CombatStyle       = 0x20
  Sling_CombatStyle          = 0x40
  ThrownWeapon_CombatStyle   = 0x80
  DualWield_CombatStyle      = 0x100
  Magic_CombatStyle          = 0x200
  Atlatl_CombatStyle         = 0x400
  ThrownShield_CombatStyle   = 0x800
  Reserved1..4               = 0x1000..0x8000
  StubbornMagic_CombatStyle  = 0x10000
  StubbornProjectile_CombatStyle = 0x20000
  StubbornMelee_CombatStyle  = 0x40000
  StubbornMissile_CombatStyle = 0x80000
  Melee_CombatStyles         = 0x10F
  Missile_CombatStyles       = 0xCF0
  Magic_CombatStyles         = 0x200
  All_CombatStyle            = 0xFFFF
```

### COMBAT_USE

```
COMBAT_USE  (UInt32)
  COMBAT_USE_NONE        = 0x0
  COMBAT_USE_MELEE       = 0x1
  COMBAT_USE_MISSILE     = 0x2
  COMBAT_USE_AMMO        = 0x3
  COMBAT_USE_SHIELD      = 0x4
  COMBAT_USE_TWO_HANDED  = 0x5
```

### ATTACK_HEIGHT

```
ATTACK_HEIGHT  (UInt32)
  UNDEF_ATTACK_HEIGHT  = 0x0
  HIGH_ATTACK_HEIGHT   = 0x1
  MEDIUM_ATTACK_HEIGHT = 0x2
  LOW_ATTACK_HEIGHT    = 0x3
  NUM_ATTACK_HEIGHTS   = 0x4
```

### BODY_HEIGHT

```
BODY_HEIGHT  (UInt32)
  UNDEF_BODY_HEIGHT  = 0x0
  HIGH_BODY_HEIGHT   = 0x1
  MEDIUM_BODY_HEIGHT = 0x2
  LOW_BODY_HEIGHT    = 0x3
  NUM_BODY_HEIGHTS   = 0x4
```

### AttackType

```
AttackType  (UInt32)
  Undef_AttackType             = 0x0
  Punch_AttackType             = 0x1
  Thrust_AttackType            = 0x2
  Slash_AttackType             = 0x4
  Kick_AttackType              = 0x8
  OffhandPunch_AttackType      = 0x10
  DoubleSlash_AttackType       = 0x20
  TripleSlash_AttackType       = 0x40
  DoubleThrust_AttackType      = 0x80
  TripleThrust_AttackType      = 0x100
  OffhandThrust_AttackType     = 0x200
  OffhandSlash_AttackType      = 0x400
  OffhandDoubleSlash_AttackType = 0x800
  OffhandTripleSlash_AttackType = 0x1000
  OffhandDoubleThrust_AttackType = 0x2000
  OffhandTripleThrust_AttackType = 0x4000
  Unarmed_AttackType           = 0x19
  MultiStrike_AttackType       = 0x79E0
```

### HoldKey

```
HoldKey  (UInt32)
  HoldKey_Invalid = 0x0
  HoldKey_None    = 0x1
  HoldKey_Run     = 0x2
  Num_HoldKeys    = 0x3
```

---

## Damage

### DAMAGE_TYPE

```
DAMAGE_TYPE  (UInt32)
  UNDEF_DAMAGE_TYPE    = 0x0
  SLASH_DAMAGE_TYPE    = 0x1
  PIERCE_DAMAGE_TYPE   = 0x2
  BLUDGEON_DAMAGE_TYPE = 0x4
  COLD_DAMAGE_TYPE     = 0x8
  FIRE_DAMAGE_TYPE     = 0x10
  ACID_DAMAGE_TYPE     = 0x20
  ELECTRIC_DAMAGE_TYPE = 0x40
  HEALTH_DAMAGE_TYPE   = 0x80
  STAMINA_DAMAGE_TYPE  = 0x100
  MANA_DAMAGE_TYPE     = 0x200
  NETHER_DAMAGE_TYPE   = 0x400
  BASE_DAMAGE_TYPE     = 0x10000000
```

### ImbuedEffectType

```
ImbuedEffectType  (UInt32)
  Undef_ImbuedEffectType                    = 0x0
  CriticalStrike_ImbuedEffectType           = 0x1
  CripplingBlow_ImbuedEffectType            = 0x2
  ArmorRending_ImbuedEffectType             = 0x4
  SlashRending_ImbuedEffectType             = 0x8
  PierceRending_ImbuedEffectType            = 0x10
  BludgeonRending_ImbuedEffectType          = 0x20
  AcidRending_ImbuedEffectType              = 0x40
  ColdRending_ImbuedEffectType              = 0x80
  ElectricRending_ImbuedEffectType          = 0x100
  FireRending_ImbuedEffectType              = 0x200
  MeleeDefense_ImbuedEffectType             = 0x400
  MissileDefense_ImbuedEffectType           = 0x800
  MagicDefense_ImbuedEffectType             = 0x1000
  Spellbook_ImbuedEffectType                = 0x2000
  NetherRending_ImbuedEffectType            = 0x4000
  IgnoreSomeMagicProjectileDamage_ImbuedEffectType = 0x20000000
  AlwaysCritical_ImbuedEffectType           = 0x40000000
  IgnoreAllArmor_ImbuedEffectType           = 0x80000000
```

---

## Items

### ITEM_TYPE

```
ITEM_TYPE  (UInt32)
  TYPE_UNDEF                = 0x0
  TYPE_MELEE_WEAPON         = 0x1
  TYPE_ARMOR                = 0x2
  TYPE_CLOTHING             = 0x4
  TYPE_JEWELRY              = 0x8
  TYPE_CREATURE             = 0x10
  TYPE_FOOD                 = 0x20
  TYPE_MONEY                = 0x40
  TYPE_MISC                 = 0x80
  TYPE_MISSILE_WEAPON       = 0x100
  TYPE_CONTAINER            = 0x200
  TYPE_USELESS              = 0x400
  TYPE_GEM                  = 0x800
  TYPE_SPELL_COMPONENTS     = 0x1000
  TYPE_WRITABLE             = 0x2000
  TYPE_KEY                  = 0x4000
  TYPE_CASTER               = 0x8000
  TYPE_PORTAL               = 0x10000
  TYPE_LOCKABLE             = 0x20000
  TYPE_PROMISSORY_NOTE      = 0x40000
  TYPE_MANASTONE            = 0x80000
  TYPE_SERVICE              = 0x100000
  TYPE_MAGIC_WIELDABLE      = 0x200000
  TYPE_CRAFT_COOKING_BASE   = 0x400000
  TYPE_CRAFT_ALCHEMY_BASE   = 0x800000
  TYPE_CRAFT_FLETCHING_BASE = 0x1000000
  TYPE_CRAFT_ALCHEMY_INTERMEDIATE   = 0x4000000
  TYPE_CRAFT_FLETCHING_INTERMEDIATE = 0x8000000
  TYPE_LIFESTONE            = 0x10000000
  TYPE_TINKERING_TOOL       = 0x20000000
  TYPE_TINKERING_MATERIAL   = 0x40000000
  TYPE_GAMEBOARD            = 0x80000000
  // Composite masks
  TYPE_PORTAL_MAGIC_TARGET  = 0x10010000
  TYPE_LOCKABLE_MAGIC_TARGET = 0x280
  TYPE_VESTEMENTS           = 0x6
  TYPE_WEAPON               = 0x101
  TYPE_WEAPON_OR_CASTER     = 0x8101
  TYPE_ITEM                 = 0x2DFBEF
  TYPE_REDIRECTABLE_ITEM_ENCHANTMENT_TARGET = 0x8107
  TYPE_ITEM_ENCHANTABLE_TARGET = 0x88B8F
  TYPE_VENDOR_SHOPKEEP      = 0x480467A7
  TYPE_VENDOR_GROCER        = 0x446220
```

### INVENTORY_LOC

```
INVENTORY_LOC  (UInt32)  -- bitmask
  NONE_LOC             = 0x0
  HEAD_WEAR_LOC        = 0x1
  CHEST_WEAR_LOC       = 0x2
  ABDOMEN_WEAR_LOC     = 0x4
  UPPER_ARM_WEAR_LOC   = 0x8
  LOWER_ARM_WEAR_LOC   = 0x10
  HAND_WEAR_LOC        = 0x20
  UPPER_LEG_WEAR_LOC   = 0x40
  LOWER_LEG_WEAR_LOC   = 0x80
  FOOT_WEAR_LOC        = 0x100
  CHEST_ARMOR_LOC      = 0x200
  ABDOMEN_ARMOR_LOC    = 0x400
  UPPER_ARM_ARMOR_LOC  = 0x800
  LOWER_ARM_ARMOR_LOC  = 0x1000
  UPPER_LEG_ARMOR_LOC  = 0x2000
  LOWER_LEG_ARMOR_LOC  = 0x4000
  NECK_WEAR_LOC        = 0x8000
  WRIST_WEAR_LEFT_LOC  = 0x10000
  WRIST_WEAR_RIGHT_LOC = 0x20000
  FINGER_WEAR_LEFT_LOC = 0x40000
  FINGER_WEAR_RIGHT_LOC = 0x80000
  MELEE_WEAPON_LOC     = 0x100000
  SHIELD_LOC           = 0x200000
  MISSILE_WEAPON_LOC   = 0x400000
  MISSILE_AMMO_LOC     = 0x800000
  HELD_LOC             = 0x1000000
  TWO_HANDED_LOC       = 0x2000000
  TRINKET_ONE_LOC      = 0x4000000
  CLOAK_LOC            = 0x8000000
  SIGIL_ONE_LOC        = 0x10000000
  SIGIL_TWO_LOC        = 0x20000000
  SIGIL_THREE_LOC      = 0x40000000
  // Composite masks
  CLOTHING_LOC         = 0x80001FF
  ARMOR_LOC            = 0x7E00
  JEWELRY_LOC          = 0x7C0F8000
  WRIST_WEAR_LOC       = 0x30000
  FINGER_WEAR_LOC      = 0xC0000
  SIGIL_LOC            = 0x70000000
  READY_SLOT_LOC       = 0x3F00000
  WEAPON_LOC           = 0x2500000
  WEAPON_READY_SLOT_LOC = 0x3500000
  ALL_LOC              = 0x7FFFFFFF
```

### ITEM_USEABLE

```
ITEM_USEABLE  (UInt32)  -- bitmask
  USEABLE_UNDEF        = 0x0
  USEABLE_NO           = 0x1
  USEABLE_SELF         = 0x2
  USEABLE_WIELDED      = 0x4
  USEABLE_CONTAINED    = 0x8
  USEABLE_VIEWED       = 0x10
  USEABLE_REMOTE       = 0x20
  USEABLE_NEVER_WALK   = 0x40
  USEABLE_OBJSELF      = 0x80
  // source+target combos use upper/lower 16-bit halves
  USEABLE_SOURCE_MASK  = 0xFFFF
  USEABLE_TARGET_MASK  = 0xFFFF0000
  // representative combos: SOURCE_WIELDED_TARGET_CONTAINED = 0x80004 etc.
```

### AMMO_TYPE

```
AMMO_TYPE  (UInt32)
  AMMO_NONE           = 0x0
  AMMO_ARROW          = 0x1
  AMMO_BOLT           = 0x2
  AMMO_ATLATL         = 0x4
  AMMO_ARROW_CRYSTAL  = 0x8
  AMMO_BOLT_CRYSTAL   = 0x10
  AMMO_ATLATL_CRYSTAL = 0x20
  AMMO_ARROW_CHORIZITE  = 0x40
  AMMO_BOLT_CHORIZITE   = 0x80
  AMMO_ATLATL_CHORIZITE = 0x100
```

### WeaponType

```
WeaponType  (UInt32)
  Undef_WeaponType    = 0x0
  Unarmed_WeaponType  = 0x1
  Sword_WeaponType    = 0x2
  Axe_WeaponType      = 0x3
  Mace_WeaponType     = 0x4
  Spear_WeaponType    = 0x5
  Dagger_WeaponType   = 0x6
  Staff_WeaponType    = 0x7
  Bow_WeaponType      = 0x8
  Crossbow_WeaponType = 0x9
  Thrown_WeaponType   = 0xA
  TwoHanded_WeaponType = 0xB
  Magic_WeaponType    = 0xC
```

### AttunedStatusEnum / BondedStatusEnum

```
AttunedStatusEnum  (UInt32)
  Normal_AttunedStatus  = 0x0
  Attuned_AttunedStatus = 0x1
  Sticky_AttunedStatus  = 0x2

BondedStatusEnum  (UInt32)
  Destroy_BondedStatus  = 0xFFFFFFFE
  Slippery_BondedStatus = 0xFFFFFFFF
  Normal_BondedStatus   = 0x0
  Bonded_BondedStatus   = 0x1
  Sticky_BondedStatus   = 0x2
```

### InventoryRequest

```
InventoryRequest  (UInt32)
  IR_NONE                    = 0x0
  IR_MERGE                   = 0x1
  IR_SPLIT                   = 0x2
  IR_MOVE                    = 0x3
  IR_PICK_UP                 = 0x4
  IR_PUT_IN_CONTAINER        = 0x5
  IR_DROP                    = 0x6
  IR_WIELD                   = 0x7
  IR_VIEW_AS_GROUND_CONTAINER = 0x8
  IR_GIVE                    = 0x9
  IR_SHOP_EVENT              = 0xA
```

### DropItemFlags

```
DropItemFlags  (UInt32)
  DROPITEM_FLAGS_NONE   = 0x0
  DROPITEM_IS_CONTAINER = 0x1
  DROPITEM_IS_VENDOR    = 0x2
  DROPITEM_IS_SHORTCUT  = 0x4
  DROPITEM_IS_SALVAGE   = 0x8
  DROPITEM_IS_ALIAS     = 0xE
```

### DestinationType

```
DestinationType  (UInt32)
  Undef_DestinationType   = 0x0
  Contain_DestinationType = 0x1
  Wield_DestinationType   = 0x2
  Shop_DestinationType    = 0x4
  Treasure_DestinationType = 0x8
  HouseBuy_DestinationType = 0x10
  HouseRent_DestinationType = 0x20
```

### PositionState

```
PositionState  (UInt32)
  IN_3D_VIEW     = 0x0
  WIELDED        = 0x1
  IN_CONTAINER   = 0x2
  BEING_REMOVED  = 0x3
```

---

## Physics & Movement

### PhysicsState

```
PhysicsState  (UInt32)  -- bitmask
  STATIC_PS                         = 0x1
  UNUSED1_PS                        = 0x2
  ETHEREAL_PS                       = 0x4
  REPORT_COLLISIONS_PS              = 0x8
  IGNORE_COLLISIONS_PS              = 0x10
  NODRAW_PS                         = 0x20
  MISSILE_PS                        = 0x40
  PUSHABLE_PS                       = 0x80
  ALIGNPATH_PS                      = 0x100
  PATHCLIPPED_PS                    = 0x200
  GRAVITY_PS                        = 0x400
  LIGHTING_ON_PS                    = 0x800
  PARTICLE_EMITTER_PS               = 0x1000
  UNNUSED2_PS                       = 0x2000
  HIDDEN_PS                         = 0x4000
  SCRIPTED_COLLISION_PS             = 0x8000
  HAS_PHYSICS_BSP_PS                = 0x10000
  INELASTIC_PS                      = 0x20000
  HAS_DEFAULT_ANIM_PS               = 0x40000
  HAS_DEFAULT_SCRIPT_PS             = 0x80000
  CLOAKED_PS                        = 0x100000
  REPORT_COLLISIONS_AS_ENVIRONMENT_PS = 0x200000
  EDGE_SLIDE_PS                     = 0x400000
  SLEDDING_PS                       = 0x800000
  FROZEN_PS                         = 0x1000000
```

### TransientState

```
TransientState  (UInt32)  -- bitmask
  CONTACT_TS          = 0x1
  ON_WALKABLE_TS      = 0x2
  SLIDING_TS          = 0x4
  WATER_CONTACT_TS    = 0x8
  STATIONARY_FALL_TS  = 0x10
  STATIONARY_STOP_TS  = 0x20
  STATIONARY_STUCK_TS = 0x40
  ACTIVE_TS           = 0x80
  CHECK_ETHEREAL_TS   = 0x100
```

### MovementTypes

```
MovementTypes  (UInt32)
  Invalid               = 0x0
  RawCommand            = 0x1
  InterpretedCommand    = 0x2
  StopRawCommand        = 0x3
  StopInterpretedCommand = 0x4
  StopCompletely        = 0x5
  MoveToObject          = 0x6
  MoveToPosition        = 0x7
  TurnToObject          = 0x8
  TurnToHeading         = 0x9
```

### SetPositionFlag / SetPositionError

```
SetPositionFlag  (UInt32)
  PLACEMENT_SPF       = 0x1
  TELEPORT_SPF        = 0x2
  RESTORE_SPF         = 0x4
  SLIDE_SPF           = 0x10
  DONOTCREATECELLS_SPF = 0x20
  SCATTER_SPF         = 0x100
  RANDOMSCATTER_SPF   = 0x200
  LINE_SPF            = 0x400
  SEND_POSITION_EVENT_SPF = 0x1000

SetPositionError  (UInt32)
  OK_SPE                 = 0x0
  GENERAL_FAILURE_SPE    = 0x1
  NO_VALID_POSITION_SPE  = 0x2
  NO_CELL_SPE            = 0x3
  COLLIDED_SPE           = 0x4
  INVALID_ARGUMENTS      = 0x100
```

### PhysicsTimeStamp

```
PhysicsTimeStamp  (UInt32)
  POSITION_TS              = 0x0
  MOVEMENT_TS              = 0x1
  STATE_TS                 = 0x2
  VECTOR_TS                = 0x3
  TELEPORT_TS              = 0x4
  SERVER_CONTROLLED_MOVE_TS = 0x5
  FORCE_POSITION_TS        = 0x6
  OBJDESC_TS               = 0x7
  INSTANCE_TS              = 0x8
  NUM_PHYSICS_TS           = 0x9
```

### PhysicsDesc__PhysicsDescInfo

```
PhysicsDesc__PhysicsDescInfo  (UInt32)  -- bitmask
  CSetup              = 0x1
  MTABLE              = 0x2
  VELOCITY            = 0x4
  ACCELERATION        = 0x8
  OMEGA               = 0x10
  PARENT              = 0x20
  CHILDREN            = 0x40
  OBJSCALE            = 0x80
  FRICTION            = 0x100
  ELASTICITY          = 0x200
  TIMESTAMPS          = 0x400
  STABLE              = 0x800
  PETABLE             = 0x1000
  DEFAULT_SCRIPT      = 0x2000
  DEFAULT_SCRIPT_INTENSITY = 0x4000
  POSITION            = 0x8000
  MOVEMENT            = 0x10000
  ANIMFRAME_ID        = 0x20000
  TRANSLUCENCY        = 0x40000
```

### ObjCollisionProfile_Bitfield

```
ObjCollisionProfile_Bitfield  (UInt32)
  Undef_OCPB     = 0x0
  Creature_OCPB  = 0x1
  Player_OCPB    = 0x2
  Attackable_OCPB = 0x4
  Missile_OCPB   = 0x8
  Contact_OCPB   = 0x10
  MyContact_OCPB = 0x20
  Door_OCPB      = 0x40
  Cloaked_OCPB   = 0x80
```

### ObjectInfoEnum

```
ObjectInfoEnum  (UInt32)  -- bitmask, used in physics object flags
  DEFAULT_OI        = 0x0
  CONTACT_OI        = 0x1
  ON_WALKABLE_OI    = 0x2
  IS_VIEWER_OI      = 0x4
  PATH_CLIPPED_OI   = 0x8
  FREE_ROTATE_OI    = 0x10
  PERFECT_CLIP_OI   = 0x40
  IS_IMPENETRABLE   = 0x80
  IS_PLAYER         = 0x100
  EDGE_SLIDE        = 0x200
  IGNORE_CREATURES  = 0x400
  IS_PK             = 0x800
  IS_PKLITE         = 0x1000
```

---

## Spells & Enchantments

### SpellType

```
SpellType  (UInt32)
  Undef_SpellType              = 0x0
  Enchantment_SpellType        = 0x1
  Projectile_SpellType         = 0x2
  Boost_SpellType              = 0x3
  Transfer_SpellType           = 0x4
  PortalLink_SpellType         = 0x5
  PortalRecall_SpellType       = 0x6
  PortalSummon_SpellType       = 0x7
  PortalSending_SpellType      = 0x8
  Dispel_SpellType             = 0x9
  LifeProjectile_SpellType     = 0xA
  FellowBoost_SpellType        = 0xB
  FellowEnchantment_SpellType  = 0xC
  FellowPortalSending_SpellType = 0xD
  FellowDispel_SpellType       = 0xE
  EnchantmentProjectile_SpellType = 0xF
```

### EnchantmentTypeEnum

```
EnchantmentTypeEnum  (UInt32)  -- bitmask
  Undef_EnchantmentType             = 0x0
  Attribute_EnchantmentType         = 0x1
  SecondAtt_EnchantmentType         = 0x2
  Int_EnchantmentType               = 0x4
  Single_EnchantmentType            = 0x8
  Skill_EnchantmentType             = 0x10
  BodyDamageValue_EnchantmentType   = 0x20
  BodyDamageVariance_EnchantmentType = 0x40
  BodyArmorValue_EnchantmentType    = 0x80
  SingleStat_EnchantmentType        = 0x1000
  MultipleStat_EnchantmentType      = 0x2000
  Multiplicative_EnchantmentType    = 0x4000
  Additive_EnchantmentType          = 0x8000
  AttackSkills_EnchantmentType      = 0x10000
  DefenseSkills_EnchantmentType     = 0x20000
  Multiplicative_Degrade_EnchantmentType = 0x100000
  Additive_Degrade_EnchantmentType  = 0x200000
  Vitae_EnchantmentType             = 0x800000
  Cooldown_EnchantmentType          = 0x1000000
  Beneficial_EnchantmentType        = 0x2000000
  StatTypes_EnchantmentType         = 0xFF
```

### SpellIndex

```
SpellIndex  (UInt32)  -- bitmask, spell flags
  Undef_SpellIndex                = 0x0
  Resistable_SpellIndex           = 0x1
  PKSensitive_SpellIndex          = 0x2
  Beneficial_SpellIndex           = 0x4
  SelfTargeted_SpellIndex         = 0x8
  Reversed_SpellIndex             = 0x10
  NotIndoor_SpellIndex            = 0x20
  NotOutdoor_SpellIndex           = 0x40
  NotResearchable_SpellIndex      = 0x80
  Projectile_SpellIndex           = 0x100
  CreatureSpell_SpellIndex        = 0x200
  ExcludedFromItemDescriptions_SpellIndex = 0x400
  IgnoresManaConversion_SpellIndex = 0x800
  NonTrackingProjectile_SpellIndex = 0x1000
  FellowshipSpell_SpellIndex      = 0x2000
  FastCast_SpellIndex             = 0x4000
  IndoorLongRange_SpellIndex      = 0x8000
  DamageOverTime_SpellIndex       = 0x10000
```

### SpellbookFilter

```
SpellbookFilter  (UInt32)  -- bitmask
  Undef_SpellbookFilter    = 0x0
  Creature_SpellbookFilter = 0x1
  Item_SpellbookFilter     = 0x2
  Life_SpellbookFilter     = 0x4
  War_SpellbookFilter      = 0x8
  Level_1..9               = 0x10..0x1000
  Void_SpellbookFilter     = 0x2000
  Default_SpellbookFilter  = 0x3FFF
```

### SpellComponentCategory / SpellComponentType

```
SpellComponentCategory  (UInt32)
  Scarab_SpellComponentCategory            = 0x0
  Herb_SpellComponentCategory              = 0x1
  PowderedGem_SpellComponentCategory       = 0x2
  AlchemicalSubstance_SpellComponentCategory = 0x3
  Talisman_SpellComponentCategory          = 0x4
  Taper_SpellComponentCategory             = 0x5
  Pea_SpellComponentCategory               = 0x6
  Num_SpellComponentCategories             = 0x7

SpellComponentType  (UInt32)
  Undef_SpellComponentType         = 0x0
  Power_SpellComponentType         = 0x1
  Action_SpellComponentType        = 0x2
  ConceptPrefix_SpellComponentType = 0x3
  ConceptSuffix_SpellComponentType = 0x4
  Target_SpellComponentType        = 0x5
  Accent_SpellComponentType        = 0x6
  Pea_SpellComponentType           = 0x7
```

### EnchantmentRegistryPackHeader

```
EnchantmentRegistryPackHeader  (UInt32)
  Packed_None     = 0x0
  Packed_MultList = 0x1
  Packed_AddList  = 0x2
  Packed_Vitae    = 0x4
  Packed_Cooldown = 0x8
```

---

## Skills

### SKILL_ADVANCEMENT_CLASS

```
SKILL_ADVANCEMENT_CLASS  (UInt32)
  UNDEF       = 0x0
  UNTRAINED   = 0x1
  TRAINED     = 0x2
  SPECIALIZED = 0x3
```

### SKILL_CATEGORY

```
SKILL_CATEGORY  (UInt32)
  UNDEF_SKILL_CATEGORY      = 0x0
  WEAPON_SKILL_CATEGORY     = 0x1
  NONWEAPON_SKILL_CATEGORY  = 0x2
  MAGIC_SKILL_CATEGORY      = 0x3
  NUM_SKILL_CATEGORIES      = 0x4
```

### ATTRIBUTE_CACHE_MASK

```
ATTRIBUTE_CACHE_MASK  (UInt32)  -- bitmask
  UNDEF_MASK        = 0x0
  STRENGTH_MASK     = 0x1
  ENDURANCE_MASK    = 0x2
  QUICKNESS_MASK    = 0x4
  COORDINATION_MASK = 0x8
  FOCUS_MASK        = 0x10
  SELF_MASK         = 0x20
  HEALTH_MASK       = 0x40
  STAMINA_MASK      = 0x80
  MANA_MASK         = 0x100
```

### ExperienceType

```
ExperienceType  (UInt32)
  Undef_ExperienceType        = 0x0
  Attribute_ExperienceType    = 0x1
  Attribute2nd_ExperienceType = 0x2
  TrainedSkill_ExperienceType = 0x3
  SpecializedSkill_ExperienceType = 0x4
  Level_ExperienceType        = 0x5
  Credit_ExperienceType       = 0x6
```

---

## Player Options / Character

### CharacterOption

```
CharacterOption  (UInt32)  -- bitmask used in character save data
  AutoRepeatAttack_CharacterOption        = 0x2
  IgnoreAllegianceRequests_CharacterOption = 0x4
  IgnoreFellowshipRequests_CharacterOption = 0x8
  AllowGive_CharacterOption               = 0x40
  ViewCombatTarget_CharacterOption        = 0x80
  ShowTooltips_CharacterOption            = 0x100
  UseDeception_CharacterOption            = 0x200
  ToggleRun_CharacterOption               = 0x400
  StayInChatMode_CharacterOption          = 0x800
  AdvancedCombatUI_CharacterOption        = 0x1000
  AutoTarget_CharacterOption              = 0x2000
  VividTargetingIndicator_CharacterOption = 0x8000
  DisableMostWeatherEffects_CharacterOption = 0x10000
  IgnoreTradeRequests_CharacterOption     = 0x20000
  FellowshipShareXP_CharacterOption       = 0x40000
  AcceptLootPermits_CharacterOption       = 0x80000
  FellowshipShareLoot_CharacterOption     = 0x100000
  SideBySideVitals_CharacterOption        = 0x200000
  CoordinatesOnRadar_CharacterOption      = 0x400000
  SpellDuration_CharacterOption           = 0x800000
  DisableHouseRestrictionEffects_CharacterOption = 0x2000000
  DragItemOnPlayerOpensSecureTrade_CharacterOption = 0x4000000
  DisplayAllegianceLogonNotifications_CharacterOption = 0x8000000
  UseChargeAttack_CharacterOption         = 0x10000000
  AutoAcceptFellowRequest_CharacterOption = 0x20000000
  HearAllegianceChat_CharacterOption      = 0x40000000
  UseCraftSuccessDialog_CharacterOption   = 0x80000000
  Default_CharacterOption                 = 0x50C4A54A
```

### CharacterOptions2

```
CharacterOptions2  (UInt32)  -- bitmask, second options word
  PersistentAtDay_CharacterOptions2       = 0x1
  DisplayDateOfBirth_CharacterOptions2    = 0x2
  DisplayChessRank_CharacterOptions2      = 0x4
  DisplayFishingSkill_CharacterOptions2   = 0x8
  DisplayNumberDeaths_CharacterOptions2   = 0x10
  DisplayAge_CharacterOptions2            = 0x20
  TimeStamp_CharacterOptions2             = 0x40
  SalvageMultiple_CharacterOptions2       = 0x80
  HearGeneralChat_CharacterOptions2       = 0x100
  HearTradeChat_CharacterOptions2         = 0x200
  HearLFGChat_CharacterOptions2           = 0x400
  HearRoleplayChat_CharacterOptions2      = 0x800
  AppearOffline_CharacterOptions2         = 0x1000
  DisplayNumberCharacterTitles_CharacterOptions2 = 0x2000
  MainPackPreferred_CharacterOptions2     = 0x4000
  LeadMissileTargets_CharacterOptions2    = 0x8000
  UseFastMissiles_CharacterOptions2       = 0x10000
  FilterLanguage_CharacterOptions2        = 0x20000
  ConfirmVolatileRareUse_CharacterOptions2 = 0x40000
  HearSocietyChat_CharacterOptions2       = 0x80000
  ShowHelm_CharacterOptions2              = 0x100000
  DisableDistanceFog_CharacterOptions2    = 0x200000
  UseMouseTurning_CharacterOptions2       = 0x400000
  ShowCloak_CharacterOptions2             = 0x800000
  LockUI_CharacterOptions2                = 0x1000000
  Default_CharacterOptions2               = 0x948700
```

### PlayerOption

```
PlayerOption  (UInt32)  -- indexed (0-based) player option list, NOT bitmask
  Invalid_PlayerOption        = 0xFFFFFFFF
  AutoRepeatAttack_PlayerOption = 0x0
  IgnoreAllegianceRequests_PlayerOption = 0x1
  ...
  TotalNumberOfPlayerOptions_PlayerOption = 0x34  (52 options total)
```

---

## PKStatus / Radar

### PKStatusEnum

```
PKStatusEnum  (UInt32)
  Undef_PKStatus     = 0x0
  Protected_PKStatus = 0x1   // NPC
  NPK_PKStatus       = 0x2
  PK_PKStatus        = 0x4
  Unprotected_PKStatus = 0x8  // also Creature, Trap
  RubberGlue_PKStatus = 0x10  // also Vendor
  Free_PKStatus      = 0x20   // also Baelzharon
  PKLite_PKStatus    = 0x40
```

### RadarEnum / RadarBlipShape

```
RadarEnum  (UInt32)
  Undef_RadarEnum       = 0x0
  ShowNever_RadarEnum   = 0x1
  ShowMovement_RadarEnum = 0x2
  ShowAttacking_RadarEnum = 0x3
  ShowAlways_RadarEnum  = 0x4

RadarBlipShape  (UInt32)
  Undef_RadarBlipShape         = 0x0
  Circle_RadarBlipShape        = 0x1
  Box_RadarBlipShape           = 0x2
  X_RadarBlipShape             = 0x3
  Plus_RadarBlipShape          = 0x4   // Default
  Triangle_RadarBlipShape      = 0x5   // FellowshipLeader
  InvertedTriangle_RadarBlipShape = 0x6 // Fellowship
  XBox_RadarBlipShape          = 0x7   // ThreatAllegiance
  Threat_RadarBlipShape        = 0x3
  AllegianceMember_RadarBlipShape = 0x2
```

---

## Network / Connection

### NetStatus / ConnectionState / LinkStatus

```
NetStatus  (UInt32)
  Net_Initializing         = 0x0
  Net_LoginAuthenticating  = 0x1
  Net_LoginConnecting      = 0x2
  Net_LoginConnected       = 0x3
  Net_LoginConnectionError = 0x4
  Net_WorldConnectionError = 0x5

ConnectionState  (UInt32)
  cs_Disconnected            = 0x0
  cs_AwaitingWorldAuth       = 0x1
  cs_AuthSent                = 0x2
  cs_ConnectionRequestSent   = 0x3
  cs_ConnectionRequestAcked  = 0x4
  cs_Connected               = 0x5
  cs_DisconnectReceived      = 0x6
  cs_DisconnectSent          = 0x7

LinkStatus  (UInt32)
  LinkStatus_Created       = 0x0
  LinkStatus_Initialized   = 0x1
  LinkStatus_Connecting    = 0x2
  LinkStatus_Connected     = 0x3
  LinkStatus_Disconnected  = 0x4
```

### CharError / charError

```
CharError / charError  (UInt32)  -- login/char select error codes
  CHAR_ERROR_UNDEF                           = 0x0
  CHAR_ERROR_LOGON                           = 0x1
  CHAR_ERROR_LOGGED_ON                       = 0x2
  CHAR_ERROR_ACCOUNT_LOGON                   = 0x3
  CHAR_ERROR_SERVER_CRASH                    = 0x4
  CHAR_ERROR_LOGOFF                          = 0x5
  CHAR_ERROR_DELETE                          = 0x6
  CHAR_ERROR_NO_PREMADE                      = 0x7
  CHAR_ERROR_ACCOUNT_IN_USE                  = 0x8
  CHAR_ERROR_ACCOUNT_INVALID                 = 0x9
  CHAR_ERROR_ACCOUNT_DOESNT_EXIST            = 0xA
  CHAR_ERROR_ENTER_GAME_GENERIC              = 0xB
  CHAR_ERROR_ENTER_GAME_STRESS_ACCOUNT       = 0xC
  CHAR_ERROR_ENTER_GAME_CHARACTER_IN_WORLD   = 0xD
  CHAR_ERROR_ENTER_GAME_PLAYER_ACCOUNT_MISSING = 0xE
  CHAR_ERROR_ENTER_GAME_CHARACTER_NOT_OWNED  = 0xF
  CHAR_ERROR_ENTER_GAME_CHARACTER_IN_WORLD_SERVER = 0x10
  CHAR_ERROR_ENTER_GAME_OLD_CHARACTER        = 0x11
  CHAR_ERROR_ENTER_GAME_CORRUPT_CHARACTER    = 0x12
  CHAR_ERROR_ENTER_GAME_START_SERVER_DOWN    = 0x13
  CHAR_ERROR_ENTER_GAME_COULDNT_PLACE_CHARACTER = 0x14
  CHAR_ERROR_LOGON_SERVER_FULL               = 0x15
  CHAR_ERROR_CHARACTER_IS_BOOTED             = 0x16
  CHAR_ERROR_ENTER_GAME_CHARACTER_LOCKED     = 0x17
  CHAR_ERROR_SUBSCRIPTION_EXPIRED           = 0x18
  CHAR_ERROR_NUM_ERRORS                      = 0x19
```

---

## Chat

### eChatTypes

```
eChatTypes  (UInt32)
  Default            = 0x0
  AllChannels        = 0x1
  Speech             = 0x2
  SpeechDirect       = 0x3
  SpeechDirectSend   = 0x4
  SystemSvent        = 0x5
  Combat             = 0x6
  Magic              = 0x7
  Channel            = 0x8
  ChannelCend        = 0x9
  SocialChannel      = 0xA
  SocialChannelSend  = 0xB
  Emote              = 0xC
  Advancement        = 0xD
  AbuseChannel       = 0xE
  HelpChannel        = 0xF
  AppraisalChannel   = 0x10
  MagicCastingChannel = 0x11
  AllegienceChannel  = 0x12
  FellowshipChannel  = 0x13
  World_broadcast    = 0x14
  CombatEnemy        = 0x15
  CombatSelf         = 0x16
  Recall             = 0x17
  Craft              = 0x18
  Salvaging          = 0x19
  Transient          = 0x1A
  GeneralChannel     = 0x1B
  TradeChannel       = 0x1C
  LFGChannel         = 0x1D
  RoleplayChannel    = 0x1E
  AdminTell          = 0x1F
  Olthoi             = 0x20
  Society            = 0x21
```

### ChatTypeEnum

```
ChatTypeEnum  (UInt32)  -- global chat channel IDs
  Undef_ChatTypeEnum         = 0x0
  Allegiance_ChatTypeEnum    = 0x1
  General_ChatTypeEnum       = 0x2
  Trade_ChatTypeEnum         = 0x3
  LFG_ChatTypeEnum           = 0x4
  Roleplay_ChatTypeEnum      = 0x5
  Society_ChatTypeEnum       = 0x6
  SocietyCelHan_ChatTypeEnum = 0x7
  SocietyEldWeb_ChatTypeEnum = 0x8
  SocietyRadBlo_ChatTypeEnum = 0x9
  Olthoi_ChatTypeEnum        = 0xA
```

---

## Rendering

### SurfaceType

```
SurfaceType  (UInt32)  -- bitmask, used in Surface flags for material pipeline
  BASE1_SOLID    = 0x1
  BASE1_IMAGE    = 0x2
  BASE1_CLIPMAP  = 0x4
  TRANSLUCENT    = 0x10
  DIFFUSE        = 0x20
  LUMINOUS       = 0x40
  ALPHA          = 0x100
  INVALPHA       = 0x200
  ADDITIVE       = 0x10000
  DETAIL         = 0x20000
  GOURAUD        = 0x10000000
  STIPPLED       = 0x40000000
  PERSPECTIVE    = 0x80000000
```

### SurfaceHandlerEnum

```
SurfaceHandlerEnum  (UInt32)
  SH_UNKNOWN   = 0x0
  SH_DATABASE  = 0x1
  SH_PALSHIFT  = 0x2
  SH_TEXMERGE  = 0x3
  SH_CUSTOMDB  = 0x4
  NUM_SURFACE_HANDLER = 0x5
```

### PixelFormatID

Large enum mapping AC internal pixel format IDs. Key entries:

```
PixelFormatID  (UInt32)
  PFID_UNKNOWN    = 0x0
  PFID_R8G8B8     = 0x14
  PFID_A8R8G8B8   = 0x15
  PFID_X8R8G8B8   = 0x16
  PFID_R5G6B5     = 0x17
  PFID_DXT1       = 0x31545844
  PFID_DXT2       = 0x32545844
  PFID_DXT3       = 0x33545844
  PFID_DXT4       = 0x34545844
  PFID_DXT5       = 0x35545844
  PFID_CUSTOM_R8G8B8A8     = 0xF0
  PFID_CUSTOM_A8B8G8R8     = 0xF1
  PFID_CUSTOM_B8G8R8       = 0xF2
  PFID_CUSTOM_LSCAPE_R8G8B8 = 0xF3
  PFID_CUSTOM_LSCAPE_ALPHA  = 0xF4
  PFID_CUSTOM_RAW_JPEG      = 0x1F4
  PFID_INVALID    = 0x7FFFFFFF
  // Full enum: ~45 members; see source for complete list
```

### BlendMode / BlendOpType

```
BlendMode  (UInt32)
  BLEND_ZERO            = 0x1
  BLEND_ONE             = 0x2
  BLEND_SRCCOLOR        = 0x3
  BLEND_INVSRCCOLOR     = 0x4
  BLEND_SRCALPHA        = 0x5
  BLEND_INVSRCALPHA     = 0x6
  BLEND_DSTALPHA        = 0x7
  BLEND_INVDSTALPHA     = 0x8
  BLEND_DSTCOLOR        = 0x9
  BLEND_INVDSTCOLOR     = 0xA
  BLEND_SRCALPHASAT     = 0xB
  BLEND_BOTHSRCALPHA    = 0xC
  BLEND_BOTHINVSRCALPHA = 0xD
  BLEND_BLENDFACTOR     = 0xE
  BLEND_INVBLENDFACTOR  = 0xF
  BLEND_INVALID         = 0x7FFFFFFF

BlendOpType  (UInt32)
  BLENDOP_ADD         = 0x1
  BLENDOP_SUBTRACT    = 0x2
  BLENDOP_REVSUBTRACT = 0x3
  BLENDOP_MIN         = 0x4
  BLENDOP_MAX         = 0x5
  BLENDOP_INVALID     = 0x7FFFFFFF
```

### RenderPassType

Large enum covering ambient+directional+point-light render pass combinations.

```
RenderPassType  (UInt32)
  RenderPass_Default                                  = 0x0
  RenderPass_DirectionalLightDiffuseAndSpecular        = 0x1
  RenderPass_PointLightDiffuseAndSpecular              = 0x2
  RenderPass_AmbientLight_DirectionalLightDiffuseAndSpecular = 0x4
  RenderPass_DistanceFog                              = 0x6
  RenderPass_FixedFunctionGlow                        = 0x7
  RenderPass_ShaderGlow                               = 0x8
  RenderPass_LandscapeShadowMap                       = 0x9
  RenderPass_AlphaBlend                               = 0xA
  RenderPass_AL_0DL_0PL .. RenderPass_AL_1DL_7PL_Fog  = 0xB..0x2C
  RenderPass_MaxPasses                                = 0x2D
  RenderPass_Invalid                                  = 0x2E
  // 46 members total
```

### TextureType / TextureOp / TexAddress / TexFilterMode

```
TextureType  (UInt32)
  TEXTURETYPE_UNDEFINED = 0x1
  TEXTURETYPE_2D        = 0x2
  TEXTURETYPE_3D        = 0x3
  TEXTURETYPE_CUBE      = 0x4
  TEXTURETYPE_MOVIE2D   = 0x5

TexAddress  (UInt32)
  TEXADDRESS_WRAP       = 0x1
  TEXADDRESS_MIRROR     = 0x2
  TEXADDRESS_CLAMP      = 0x3
  TEXADDRESS_BORDER     = 0x4
  TEXADDRESS_MIRRORONCE = 0x5
  TEXADDRESS_INVALID    = 0x7FFFFFFF

TexFilterMode  (UInt32)
  TEXFILTER_NONE         = 0x0
  TEXFILTER_POINT        = 0x1
  TEXFILTER_LINEAR       = 0x2
  TEXFILTER_ANISOTROPIC  = 0x3
  TEXFILTER_PYRAMIDALQUAD = 0x6
  TEXFILTER_GAUSSIANQUAD = 0x7
  TEXFILTER_INVALID      = 0x7FFFFFFF
```

### CullModeType / DepthTestMode / AlphaTestFunc / FillModeType

```
CullModeType  (UInt32)
  CULLMODE_NONE  = 0x1
  CULLMODE_CW    = 0x2
  CULLMODE_CCW   = 0x3
  CULLMODE_INVALID = 0x7FFFFFFF

DepthTestMode  (UInt32)
  DEPTHTEST_NEVER       = 0x1
  DEPTHTEST_LESS        = 0x2
  DEPTHTEST_EQUAL       = 0x3
  DEPTHTEST_LESSEQUAL   = 0x4
  DEPTHTEST_GREATER     = 0x5
  DEPTHTEST_NOTEQUAL    = 0x6
  DEPTHTEST_GREATEREQUAL = 0x7
  DEPTHTEST_ALWAYS      = 0x8
  DEPTHTEST_INVALID     = 0x7FFFFFFF

AlphaTestFunc  (UInt32) -- same range 0x1..0x8 as DepthTestMode
  ALPHATESTFUNC_NEVER .. ALPHATESTFUNC_ALWAYS = 0x1..0x8
  ALPHATESTFUNC_INVALID = 0x7FFFFFFF

FillModeType  (UInt32)
  FILLMODE_POINT     = 0x1
  FILLMODE_WIREFRAME = 0x2
  FILLMODE_SOLID     = 0x3
  FILLMODE_INVALID   = 0x7FFFFFFF
```

### LightClass / Render__LightingType

```
LightClass  (UInt32)
  SUNLIGHT  = 0x0
  STATIC    = 0x1
  DYNAMIC   = 0x2
  NO_LIGHT  = 0xFFFFFFFF

Render__LightingType  (UInt32)
  DYNAMIC_LIGHTING = 0x0
  STATIC_LIGHTING  = 0x1
  FULL_LIGHTING    = 0x2
```

### LayerModType / RMFieldType / RMDataType

```
LayerModType  (UInt32)
  LAYERMOD_UVTRANSLATE  = 0x1
  LAYERMOD_UVROTATE     = 0x2
  LAYERMOD_UVSCALE      = 0x3
  LAYERMOD_UVTRANSFORM  = 0x4
  LAYERMOD_INVALID      = 0x5

RMDataType  (UInt32)
  RMDATA_WAVEFORM    = 0x3E8
  RMDATA_COLOR       = 0x7D0
  RMDATA_TEXTURE     = 0xBB8
  RMDATA_BOOL        = 0xFA0
  RMDATA_TEXTURE_PTR = 0x2710
  RMDATA_INVALID     = 0x7FFFFFFF
```

### WaveformType

```
WaveformType  (UInt32)
  WAVEFORM_INVALID   = 0x0
  WAVEFORM_NONE      = 0x1
  WAVEFORM_SPEED     = 0x2
  WAVEFORM_NOISE     = 0x3
  WAVEFORM_SINE      = 0x4
  WAVEFORM_SQUARE    = 0x5
  WAVEFORM_BOUNCE    = 0x6
  WAVEFORM_PERLIN    = 0x7
  WAVEFORM_FRACTAL   = 0x8
  WAVEFORM_FRAMELOOP = 0x9
  NUM_WAVEFORMS      = 0xA
```

### PScriptType

Large (0xAE members) particle-script type enum. All entries follow the pattern below:

```
PScriptType  (UInt32)
  PS_Invalid             = 0x0
  PS_Launch              = 0x4
  PS_Explode             = 0x5
  PS_AttribUpRed..PS_AttribDownPurple  = 0x6..0x11
  PS_SkillUp/Down (color variants)     = 0x12..0x1E
  PS_HealthUp/Down (color variants)    = 0x1F..0x24
  PS_RegenUp/Down                      = 0x25..0x2A
  PS_ShieldUp/Down                     = 0x2B..0x38
  PS_EnchantUp/Down                    = 0x39..0x44
  PS_VitaeUpWhite = 0x45, PS_VitaeDownBlack = 0x46
  PS_Fizzle       = 0x51
  PS_PortalEntry  = 0x52, PS_PortalExit = 0x53
  PS_BreatheFlame..PS_BreatheLightning  = 0x54..0x57
  PS_Create = 0x58, PS_Destroy = 0x59
  PS_ProjectileCollision = 0x5A
  PS_Splatter/Spark (dir variants)     = 0x5B..0x72
  PS_Hide = 0x74, PS_UnHide = 0x75, PS_Hidden = 0x76
  PS_DisappearDestroy = 0x77
  SpecialState1..SpecialStateBlack      = 0x78..0x89
  PS_LevelUp = 0x8A
  PS_WeddingBliss = 0x8D
  PS_DispelLife/Creature/All           = 0x92..0x94
  PS_AetheriaLevelUp = 0xA1
  PS_AetheriaSurge variants            = 0xA2..0xA6
  PS_HealthDownVoid..PS_SkillDownVoid  = 0xA7..0xA9
  PS_DirtyFighting variants            = 0xAA..0xAD
  NUM_PSCRIPT_TYPES = 0xAE
```

### SoundType

Large (0xCD members) sound type enum.

```
SoundType  (UInt32)
  Sound_Invalid     = 0x0
  Sound_Speak1      = 0x1
  Sound_Attack1..3  = 0x3..0x5
  Sound_SpecialAttack1..3 = 0x6..0x8
  Sound_Damage1..3  = 0x9..0xB
  Sound_Death1..3   = 0xF..0x11
  Sound_Swoosh1..3  = 0x1E..0x20
  Sound_Walk1       = 0x39
  Sound_Eat1        = 0x40
  Sound_Open        = 0x42, Sound_Close = 0x43
  Sound_LogOut      = 0x4F, Sound_LogIn = 0x50
  Sound_LifestoneOn = 0x51
  Sound_AttribUp    = 0x52, Sound_AttribDown = 0x53
  Sound_SkillUp     = 0x54, Sound_SkillDown = 0x55
  Sound_EnchantUp   = 0x5A, Sound_EnchantDown = 0x5B
  Sound_Fizzle      = 0x5E
  Sound_BreatheFlaem..Sound_BreatheLightning = 0x63..0x66
  Sound_Create      = 0x67, Sound_Destroy = 0x68
  Sound_UI_EnterPortal = 0x6A, Sound_UI_ExitPortal = 0x6B
  Sound_UI_ButtonPress = 0x72
  Sound_TriggerActivated = 0x95
  Sound_TriggerActivated1..50 = 0x98..0xC9
  Sound_HealthDownVoid = 0xCA
  Sound_RegenDownVoid  = 0xCB
  Sound_SkillDownVoid  = 0xCC
  NUM_SOUND_TYPES   = 0xCD
```

---

## Terrain / Landblock

### LandDefs__TerrainType

```
LandDefs__TerrainType  (UInt32)
  BarrenRock           = 0x0
  Grassland            = 0x1
  Ice                  = 0x2
  LushGrass            = 0x3
  MarshSparseSwamp     = 0x4
  MudRichDirt          = 0x5
  ObsidianPlain        = 0x6
  PackedDirt           = 0x7
  PatchyDirt           = 0x8
  PatchyGrassland      = 0x9
  SandYellow           = 0xA
  SandGrey             = 0xB
  SandRockStrewn       = 0xC
  SedimentaryRock      = 0xD
  SemiBarrenRock       = 0xE
  Snow                 = 0xF
  WaterRunning         = 0x10
  WaterStandingFresh   = 0x11
  WaterShallowSea      = 0x12
  WaterShallowStillSea = 0x13
  WaterDeepSea         = 0x14
  Reserved21..31       = 0x15..0x1F
  RoadType             = 0x20
```

### LandDefs__WaterType / LandDefs__Rotation / LandDefs__PalType

```
LandDefs__WaterType  (UInt32)
  NOT_WATER        = 0x0
  PARTIALLY_WATER  = 0x1
  ENTIRELY_WATER   = 0x2

LandDefs__Rotation  (UInt32)
  ROT_0   = 0x0
  ROT_90  = 0x1
  ROT_180 = 0x2
  ROT_270 = 0x3

LandDefs__PalType  (UInt32)
  SWTerrain = 0x0
  SETerrain = 0x1
  NETerrain = 0x2
  NWTerrain = 0x3
  Road      = 0x4
```

### LBIPackMask

```
LBIPackMask  (UInt32)
  NoAdditionalData_LBIPackMaskEnum  = 0x0
  RestrictionTable_LBIPackMaskEnum  = 0x1
  CellIDTable_LBIPackMaskEnum       = 0x2
```

---

## Targeting / Selection

### Target_Mode

```
Target_Mode  (UInt32)
  TARGET_MODE_NONE       = 0x0
  TARGET_MODE_USE        = 0x1
  TARGET_MODE_EXAMINE    = 0x2
  TARGET_MODE_USE_TARGET = 0x3
```

### UI_SELECTION_TYPE

```
UI_SELECTION_TYPE  (UInt32)
  SELECTION_TYPE_UNDEF          = 0x0
  SELECTION_TYPE_ITEM           = 0x1
  SELECTION_TYPE_COMPASS_ITEM   = 0x2
  SELECTION_TYPE_MONSTER        = 0x3
  SELECTION_TYPE_PLAYER         = 0x4
  SELECTION_TYPE_UNOPENED_CORPSE = 0x5
```

### ObjectDrawStatus / ObjectSelectStatus

```
ObjectDrawStatus  (UInt32)
  UNKNOWN_ODS          = 0x0
  OUTSIDE_VIEWCONE_ODS = 0x1
  INSIDE_VIEWCONE_ODS  = 0x2
  UNDER_CURSOR_ODS     = 0x3

ObjectSelectStatus  (UInt32)
  Invalid_OSS          = 0x0
  ObjectOnscreen_OSS   = 0x1
  ObjectOffscreen_OSS  = 0x2
  ObjectNotFound_OSS   = 0x3
```

### TargetStatus

```
TargetStatus  (UInt32)
  Undef_TargetStatus     = 0x0
  Ok_TargetStatus        = 0x1
  ExitWorld_TargetStatus = 0x2
  Teleported_TargetStatus = 0x3
  Contained_TargetStatus = 0x4
  Parented_TargetStatus  = 0x5
  TimedOut_TargetStatus  = 0x6
```

---

## Camera

### CameraTarget

```
CameraTarget  (UInt32)
  INVALID_TARGET    = 0x0
  LOOK_IN_DIRECTION = 0x1
  LOOK_AT_OBJECT    = 0x2
  LOOK_AT_PIVOT     = 0x4
  ALIGN_WITH_PIVOT  = 0x8
  ALIGN_WITH_PLANE  = 0x10
```

---

## Data / DAT

### DATFILE_TYPE

```
DATFILE_TYPE  (UInt32)
  UNDEF_DISK     = 0x0
  PORTAL_DATFILE = 0x1
  CELL_DATFILE   = 0x2
  LOCAL_DATFILE  = 0x3
```

### StatType

```
StatType  (UInt32)
  Undef_StatType             = 0x0
  Int_StatType               = 0x1
  Single_StatType / Float_StatType = 0x2
  Position_StatType          = 0x3
  Skill_StatType             = 0x4
  String_StatType            = 0x5
  DataID_StatType / DID_StatType = 0x6
  InstanceID_StatType / IID_StatType = 0x7
  Attribute_StatType         = 0x8
  Attribute_2nd_StatType     = 0x9
  BodyDamageValue_StatType   = 0xA
  BodyDamageVariance_StatType = 0xB
  BodyArmorValue_StatType    = 0xC
  Bool_StatType              = 0xD
  Int64_StatType             = 0xE
  Num_StatTypes              = 0xF
```

### CACHE_OBJECT_CODES / DBOBJ_STATUS

```
CACHE_OBJECT_CODES  (UInt32)
  CACHE_OBJECT_INVALID    = 0xFFFFFFFE
  CACHE_OBJECT_NET_GETTING = 0xFFFFFFFF
  CACHE_OBJECT_LOOKING    = 0x0
  CACHE_OBJECT_IN_FILE    = 0x1
  CACHE_OBJECT_IN_MEMORY  = 0x2

DBOBJ_STATUS  (UInt32)
  DBOBJ_UNDEF    = 0x0
  DBOBJ_OK       = 0x1
  DBOBJ_NOTFOUND = 0x2
  DBOBJ_DEFERRED = 0x3
  DBOBJ_NOTLOADED = 0x4
  DBOBJ_FROZEN   = 0x5
```

---

## Network Packet Headers

### PublicWeenieDescPackHeader / PublicWeenieDescPackHeader2

```
PublicWeenieDescPackHeader  (UInt32)  -- bitmask, what fields are present in the packet
  PWD_Packed_PluralName        = 0x1
  PWD_Packed_ItemsCapacity     = 0x2
  PWD_Packed_ContainersCapacity = 0x4
  PWD_Packed_Value             = 0x8
  PWD_Packed_Useability        = 0x10
  PWD_Packed_UseRadius         = 0x20
  PWD_Packed_Monarch           = 0x40
  PWD_Packed_UIEffects         = 0x80
  PWD_Packed_AmmoType          = 0x100
  PWD_Packed_CombatUse         = 0x200
  PWD_Packed_Structure         = 0x400
  PWD_Packed_MaxStructure      = 0x800
  PWD_Packed_StackSize         = 0x1000
  PWD_Packed_MaxStackSize      = 0x2000
  PWD_Packed_ContainerID       = 0x4000
  PWD_Packed_WielderID         = 0x8000
  PWD_Packed_ValidLocations    = 0x10000
  PWD_Packed_Location          = 0x20000
  PWD_Packed_Priority          = 0x40000
  PWD_Packed_TargetType        = 0x80000
  PWD_Packed_BlipColor         = 0x100000
  PWD_Packed_Burden            = 0x200000
  PWD_Packed_SpellID           = 0x400000
  PWD_Packed_RadarEnum         = 0x800000
  PWD_Packed_Workmanship       = 0x1000000
  PWD_Packed_HouseOwner        = 0x2000000
  PWD_Packed_HouseRestrictions = 0x4000000
  PWD_Packed_PScript           = 0x8000000
  PWD_Packed_HookType          = 0x10000000
  PWD_Packed_HookItemTypes     = 0x20000000
  PWD_Packed_IconOverlay       = 0x40000000
  PWD_Packed_MaterialType      = 0x80000000

PublicWeenieDescPackHeader2  (UInt32)
  PWD2_Packed_IconUnderlay    = 0x1
  PWD2_Packed_CooldownID      = 0x2
  PWD2_Packed_CooldownDuration = 0x4
  PWD2_Packed_PetOwner        = 0x8
```

### PlayerModulePackHeader

```
PlayerModulePackHeader  (UInt32)
  PM_Packed_ShortCutManager       = 0x1
  PM_Packed_SquelchList           = 0x2
  PM_Packed_MultiSpellLists       = 0x4
  PM_Packed_DesiredComps          = 0x8
  PM_Packed_ExtendedMultiSpellLists = 0x10
  PM_Packed_SpellbookFilters      = 0x20
  PM_Packed_2ndCharacterOptions   = 0x40
  PM_Packed_TimeStampFormat       = 0x80
  PM_Packed_GenericQualitiesData  = 0x100
  PM_Packed_GameplayOptions       = 0x200
  PM_Packed_8_SpellLists          = 0x400
```

---

## Input

### DeviceType / ControlType

```
DeviceType  (UInt32)
  dt_Invalid  = 0x0
  dt_Keyboard = 0x1
  dt_Mouse    = 0x2
  dt_Joystick = 0x3
  dt_Virtual  = 0x4

ControlType  (UInt32)
  ct_Invalid = 0x0
  ct_Button  = 0x1
  ct_RelAxis = 0x2
  ct_AbsAxis = 0x3
  ct_POV     = 0x4
```

### InputMapPriority

```
InputMapPriority  (UInt32)
  impri_Lowest      = 0x0
  impri_Gameplay    = 0x3E8
  impri_UnfocusedUI = 0x7D0
  impri_FocusedUI   = 0xBB8
  impri_DebugConsole = 0xFA0
```

---

## Miscellaneous Gameplay

### ConfirmationType

```
ConfirmationType  (UInt32)
  UNDEF_CONFIRM              = 0x0
  ALLEGIANCE_SWEAR_CONFIRM   = 0x1
  ALTER_SKILL_CONFIRM        = 0x2
  ALTER_ATTRIBUTE_CONFIRM    = 0x3
  FELLOWSHIP_RECRUIT_CONFIRM = 0x4
  CRAFT_INTERACTION_CONFIRM  = 0x5
  USE_AUGMENTATION_CONFIRM   = 0x6
  YESNO_CONFIRM              = 0x7
```

### TeleportAnimState

```
TeleportAnimState  (UInt32)
  TAS_OFF              = 0x0
  TAS_WORLD_FADE_OUT   = 0x1
  TAS_TUNNEL_FADE_IN   = 0x2
  TAS_TUNNEL           = 0x3
  TAS_TUNNEL_CONTINUE  = 0x4
  TAS_TUNNEL_FADE_OUT  = 0x5
  TAS_WORLD_FADE_IN    = 0x6
```

### PortalLinkType / PortalRecallType / PortalSummonType

```
PortalLinkType  (UInt32)
  LinkedLifestone_PortalLinkType  = 0x1
  LinkedPortalOne_PortalLinkType  = 0x2
  LinkedPortalTwo_PortalLinkType  = 0x3

PortalRecallType  (UInt32)
  LastLifestone_PortalRecallType    = 0x1
  LinkedLifestone_PortalRecallType  = 0x2
  LastPortal_PortalRecallType       = 0x3
  LinkedPortalOne_PortalRecallType  = 0x4
  LinkedPortalTwo_PortalRecallType  = 0x5

PortalSummonType  (UInt32)
  LinkedPortalOne_PortalSummonType = 0x1
  LinkedPortalTwo_PortalSummonType = 0x2
```

### HouseOp / HouseBitmask / HookTypeEnum

```
HouseOp  (UInt32)
  Buy_House  = 0x1
  Rent_House = 0x2

HouseBitmask  (UInt32)
  Active_HouseBitmask          = 0x1
  RequiresMonarch_HouseBitmask = 0x2

HookTypeEnum  (UInt32)
  Floor_HookTypeEnum   = 0x1
  Wall_HookTypeEnum    = 0x2
  Ceiling_HookTypeEnum = 0x4
  Yard_HookTypeEnum    = 0x8
  Roof_HookTypeEnum    = 0x10
```

### UI_EFFECT_TYPE

```
UI_EFFECT_TYPE  (UInt32)
  UI_EFFECT_UNDEF          = 0x0
  UI_EFFECT_MAGICAL        = 0x1
  UI_EFFECT_POISONED       = 0x2
  UI_EFFECT_BOOST_HEALTH   = 0x4
  UI_EFFECT_BOOST_MANA     = 0x8
  UI_EFFECT_BOOST_STAMINA  = 0x10
  UI_EFFECT_FIRE           = 0x20
  UI_EFFECT_LIGHTNING      = 0x40
  UI_EFFECT_FROST          = 0x80
  UI_EFFECT_ACID           = 0x100
  UI_EFFECT_BLUDGEONING    = 0x200
  UI_EFFECT_SLASHING       = 0x400
  UI_EFFECT_PIERCING       = 0x800
  UI_EFFECT_NETHER         = 0x1000
```

### SecurityLevelEnum

```
SecurityLevelEnum  (UInt32)
  Player_SecurityLevel    = 0x0
  Advocate1..5            = 0x1..0x5
  Sentinel1..3            = 0x6..0x8
  Turbine_SecurityLevel   = 0x9
  Arch_SecurityLevel      = 0xA
  Admin_SecurityLevel     = 0xB
```

### PowerBarMode / ShopMode / TradeStatusEnum

```
PowerBarMode  (UInt32)
  PBM_UNDEF          = 0x0
  PBM_COMBAT         = 0x1
  PBM_ADVANCED_COMBAT = 0x2
  PBM_JUMP           = 0x3
  PBM_DDD            = 0x4

ShopMode  (UInt32)
  SHOP_MODE_NONE = 0x1
  SHOP_MODE_BUY  = 0x2
  SHOP_MODE_SELL = 0x3

TradeStatusEnum  (UInt32)
  Pending_TradeStatus       = 0x1
  Open_TradeStatus          = 0x2
  WaitingToClose_TradeStatus = 0x4
```

### GeneratorTimeType / GeneratorType / GeneratorDestruct

```
GeneratorTimeType  (UInt32)
  RealTime_GeneratorTimeType = 0x1
  Defined_GeneratorTimeType  = 0x2
  Event_GeneratorTimeType    = 0x3
  Night_GeneratorTimeType    = 0x4
  Day_GeneratorTimeType      = 0x5

GeneratorType  (UInt32)
  Relative_GeneratorType = 0x1
  Absolute_GeneratorType = 0x2

GeneratorDestruct  (UInt32)
  Nothing_GeneratorDestruct = 0x1
  Destroy_GeneratorDestruct = 0x2
  Kill_GeneratorDestruct    = 0x3
```

---

## Notes / Gotchas

- `_Enums.cs` is almost entirely wrapped in `/* ... */` -- the live enum is `BasePropertyType` at the top; the rest is commented-out duplicate content of `enum.cs`. Do not cross-reference values from the commented block as authoritative.
- `StatType`: two variants exist (`Single_StatType = 0x2` in enum.cs vs. `Float_StatType = 0x2` in _Enums.cs). Same value, different name -- prefer `Single_StatType` per enum.cs.
- `PlayerOption` is an **index** (0..0x33), not a bitmask; `CharacterOption` and `CharacterOptions2` are bitmasks. These map the same logical options differently.
- `SurfaceType` (0x10=TRANSLUCENT, 0x20=DIFFUSE, 0x40=LUMINOUS) is the flag word used in the object-materials pipeline -- directly relevant for transparency/emissive detection noted in `object-materials-pipeline.md`.
- `UIElement_ID` values (SBOX=0x1000049A, RADA=0x100006D2, PBAR=0x10000613, COMB=0x100006B5) are the same element IDs used in SmartBox.viewer camera reads -- cross-reference with `re/offsets/camera.md`.
- `DATFILE_TYPE` values (PORTAL=1, CELL=2, LOCAL=3) align with the datpipe pipeline; CELL_DATFILE is where LandblockInfo and terrain data lives.
- `PhysicsDesc__PhysicsDescInfo` and `PublicWeenieDescPackHeader` define the wire-format bit presence fields for object update packets -- useful for the bridge object_walk parser.
