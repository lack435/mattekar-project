#pragma once

/**
 * Copied-out snapshot state structs for FAcBridgeReader (AcBridgeReader.h), plus the
 * inline overlay-pixel helpers. Split out of AcBridgeReader.h so the reader public
 * surface stays in one header while the ~50 POD snapshot aggregates live here; the
 * reader header re-includes this, so every consumer sees these types unchanged.
 */

#include "AcBridgeReaderCharacterTypes.h"
#include "AcBridgeReaderCreationTypes.h"
#include "AcBridgeReaderUiEvents.h"
#include "AcCharacterVitae.h"
#include "CoreMinimal.h"
#include "Misc/Optional.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h" // the IPC contract (shared/include)
THIRD_PARTY_INCLUDES_END

/** A copied-out overlay frame (the captured Decal 2D overlay, protocol v16). Pixels are
 * BGRA (A8R8G8B8), top-down, Height*Pitch bytes. */
struct FAcOverlayFrame
{
	uint32 Width = 0;
	uint32 Height = 0;
	uint32 Pitch = 0;   // row stride in bytes (>= Width*4)
	uint32 Format = 0;  // source D3DFORMAT (21 = A8R8G8B8)
	uint32 Flags = 0;   // AcOverlayFlags (AC_OVERLAY_PREMULTIPLIED => color is C*A, v16)
	TArray<uint8> Pixels;
};

/** Process-owned ADR 0022 descriptor copy. Pixel bytes remain in the
 * independently versioned LegacyFrame mapping until ReadLegacyFrame succeeds. */
struct FAcLegacyFrameDescriptorState
{
	uint32 FrameVersion = 0;
	uint32 Flags = 0;
	uint32 RequestSeq = 0;
	uint32 BridgeEpoch = 0;
	uint32 FrameSequence = 0;
	uint32 Width = 0;
	uint32 Height = 0;
	uint32 Pitch = 0;
	uint32 Format = 0;
	uint32 ColorSpace = 0;
	uint32 SlotIndex = 0;
	uint32 CaptureTickMs = 0;
	uint32 Failure = 0;
	uint32 PrewarmCount = 0;
	uint32 DroppedFrames = 0;
};

struct FAcLegacyFrame : FAcLegacyFrameDescriptorState
{
	TArray<uint8> Pixels;
};

/** One complete ADR 0023 final-application cursor commit copied from v59. */
struct FAcCursorCommit
{
	uint32 BridgeEpoch = 0;
	uint32 CommitSequence = 0;
	uint32 ClientTickMs = 0;
	uint32 InputFence = 0;
	uint32 SourceDid = 0;
	int32 HotspotX = 0;
	int32 HotspotY = 0;
	uint32 Role = AC_CURSOR_ROLE_UNKNOWN;
	uint32 Mode = AC_CURSOR_MODE_UNKNOWN;
	uint32 Flags = AC_CURSOR_FLAG_NONE;
	uint32 Classification = AC_CURSOR_CLASS_UNKNOWN;
	uint32 ApplicationGeneration = 0;
	int32 BusyCounter = 0;
};

/** A copied-out vitals snapshot (protocol v23 AcVitals): the local player's three vitals,
 * each a (current, buffed maximum) pair. bValid mirrors AC_VITALS_VALID -- when false the
 * player's vitals are UNKNOWN (pre-world / char-select / transient fault), NOT zero, so a
 * reader must present nothing rather than empty bars. */
struct FAcVitalsState
{
	bool   bValid = false;
	uint32 PlayerIid = 0;
	uint32 HealthCurrent = 0, HealthMax = 0;
	uint32 StaminaCurrent = 0, StaminaMax = 0;
	uint32 ManaCurrent = 0, ManaMax = 0;

	bool operator==(const FAcVitalsState& Other) const = default;
};

/**
 * Coverage alpha for one captured overlay pixel (BGRA bytes). SHARED by the UE composite
 * (UpdateOverlay, straight-alpha texture) and the B1c input hit-test, so what the player
 * sees is exactly what they can click. When premultiplied, alpha is true coverage -- opaque
 * StretchRect copies land with A==0 but non-zero color, so treat color-but-no-alpha as
 * opaque; otherwise (legacy) color-key any drawn pixel. Returns 0..255.
 */
inline uint8 AcOverlayCoverageAlpha(uint8 B, uint8 G, uint8 R, uint8 A, bool bPremultiplied)
{
	if (bPremultiplied)
	{
		return A ? A : ((B | G | R) ? uint8(0xFF) : uint8(0));
	}
	return (B | G | R | A) ? uint8(0xFF) : uint8(0);
}

/**
 * Straight color from a premultiplied channel: min(255, C * 255 / A) for A in 1..255, computed
 * with one multiply and shift against a reciprocal table instead of an integer division per
 * channel per pixel (the overlay conversion runs over the whole captured HUD each update). Exact:
 * with m = ceil(2^32 / A) and n = C * 255 < 2^16, floor(n * m / 2^32) == floor(n / A).
 */
inline uint8 AcOverlayUnpremultiply(uint32 C, uint32 A)
{
	struct FReciprocals
	{
		uint64 M[256];
		FReciprocals()
		{
			M[0] = 0;
			for (uint32 Divisor = 1; Divisor < 256; ++Divisor)
			{
				M[Divisor] = ((uint64(1) << 32) + Divisor - 1) / Divisor;
			}
		}
	};
	static const FReciprocals Table;
	const uint64 Straight = (uint64(C * 255u) * Table.M[A & 0xFFu]) >> 32;
	return static_cast<uint8>(Straight < 255u ? Straight : 255u);
}

/** A copied-out target-selection snapshot (ADR 0013). bValid reports whether the source is known.
 * bHasTarget distinguishes a selected object from a deliberate deselection. bHealthValid gates HealthFraction.
 * Name is display-only. CastFlags and Use describe the same selected object. */
struct FAcSelectionState
{
	bool    bValid = false;
	bool    bHasTarget = false;
	bool    bHealthValid = false;
	uint32  SelectedIid = 0;
	float   HealthFraction = 0.0f;
	FString Name;
	AcSelectionUse Use{};
	AcSelectionMana Mana{};
	uint32 CastFlags = 0;
};

/** A copied-out selection-indicator snapshot (protocol v97 AcSelectionIndicator): the client-
 * authored inputs behind retail's VividTargetIndicator. bValid false means UNKNOWN (pre-world /
 * fault); bHasTarget gates TargetIid, Color, and the sphere, which is in the target's own frame
 * in AC meters with object scale applied. */
struct FAcSelectionIndicatorState
{
	bool         bValid = false;
	bool         bDisplayOn = false;
	bool         bHasTarget = false;
	uint32       TargetIid = 0;
	FLinearColor Color = FLinearColor::White;
	FVector3f    SphereCenter = FVector3f::ZeroVector;
	float        SphereRadius = 0.0f;
};

/** Copied-out action-bar favorite. The reader owns protocol validation and UTF-8
 * decoding so the versioned UI model never exposes raw shared-memory structs. */
struct FAcActionBarSpellState
{
	uint32 SpellId = 0;
	uint32 IconId = 0;
	uint32 IconPowerLevel = 0;
	uint32 Flags = 0;
	uint32 School = 0;
	uint32 Category = 0;
	uint32 Bitfield = 0;
	uint32 TargetType = 0;
	int32 BaseMana = 0;
	int32 Power = 0;
	int32 DisplayOrder = 0;
	float RecoveryInterval = 0.0f;
	float CooldownDuration = 0.0f;
	float CooldownRemaining = 0.0f;
	FString Name;
	FString Description;
};

struct FAcActionBarTabState
{
	uint32 SourceCount = 0;
	uint32 SelectedSpellId = 0;
	TArray<FAcActionBarSpellState> Spells;
};

struct FAcCombatBarState
{
	uint32 Flags = 0;
	uint32 AttackHeight = AC_ATK_HEIGHT_MEDIUM;
	uint32 PowerBarMode = 0;
	float DesiredPower = 0.0f;
	float ChargePower = 0.0f;
	float RequestedPower = 0.0f;
	float QueuedPower = 0.0f;
};

/** Independently seqlocked v35 mutually exclusive action-bar snapshot. */
struct FAcActionBarState
{
	bool bValid = false;
	bool bTruncated = false;
	bool bSpellsValid = false;
	bool bCombatValid = false;
	uint32 CombatMode = 0;
	uint32 Presentation = AC_ACTION_BAR_PRESENTATION_NONE;
	uint32 ActiveTab = 0;
	uint32 SourceSpellCount = 0;
	FAcCombatBarState Combat;
	TArray<FAcActionBarTabState> Tabs;
};

/** v146 (#3209): the spell-bar endowment as the bridge publishes it (AcSpellEndowmentState), copied out. */
struct FAcSpellEndowmentState
{
	bool bValid = false;    // the bridge read retail's spell bar (magic stance, its calls passed their checks)
	bool bPresent = false;  // a wielded caster's spell: ItemIid, Spell and SelectedTabs are set
	uint32 BridgeEpoch = 0;
	uint32 ItemIid = 0;
	uint32 SelectedTabs = 0;  // bit n: tab n's selection is the endowment
	FAcActionBarSpellState Spell;
};

/** Process-owned immutable copy of one ADR 0017 structural item record. */
struct FAcInventoryNodeState
{
	uint32 Iid = 0;
	uint32 Wcid = 0;
	uint32 ParentIid = 0;
	uint32 ParentKind = AC_INVENTORY_PARENT_NONE;
	uint32 SlotKind = AC_INVENTORY_SLOT_NONE;
	uint32 Ordinal = 0;
	uint32 Depth = 0;
	uint32 ItemType = 0;
	uint32 ClientFlags = 0;
	bool bWielded = false;
	uint32 CurrentWieldLocation = 0;
	uint32 ValidWieldLocations = 0;
	uint32 ItemCapacity = 0;
	uint32 ContainerCapacity = 0;
	uint32 StackSize = 0;
	uint32 MaxStackSize = 0;
	uint32 BaseBurden = 0;
	uint32 BaseValue = 0;
	uint32 Material = 0;
	float Workmanship = 0.0f;
	uint32 BaseIconDid = 0;
	uint32 UnderlayIconDid = 0;
	uint32 OverlayIconDid = 0;
	uint32 Useability = 0;
	uint32 ActionEligibility = 0;
	uint32 MetadataFlags = 0;
	uint32 UiEffects = 0;
	uint32 RareId = 0;
	// v104: units / uses left, 0 / 0 without AC_INVENTORY_META_STRUCTURE (max 0 = none).
	uint32 Structure = 0;
	uint32 MaxStructure = 0;
	// v135 (#2679): the item's shared cooldown group, 0 without AC_INVENTORY_META_COOLDOWN (0 = none).
	uint32 CooldownId = 0;
	// v140 (#2914): the item's coverage layers (retail's ClothingPriority), 0 without
	// AC_INVENTORY_META_CLOTHING_PRIORITY (0 = it takes none).
	uint32 ClothingPriority = 0;
	FString Name;
};

/** v144 (#3019): the secure trade session as the bridge publishes it (AcTradeSession), copied out. */
struct FAcTradeSessionState
{
	/** The bridge drives trade (its calls passed their checks). */
	bool bValid = false;
	/** A partner is registered: the trade is open. */
	bool bOpen = false;
	/** You opened it. */
	bool bInitiator = false;
	/** You accepted the trade as it stands; and your partner did. */
	bool bAccepted = false;
	bool bPartnerAccepted = false;
	/** A list held more than the bridge publishes (AC_TRADE_MAX_ITEMS). */
	bool bSelfOverflow = false;
	bool bPartnerOverflow = false;
	/** The wire trade shadow emptied its offers on ClearTradeAcceptance. */
	bool bServerClearedOffers = false;
	uint32 BridgeEpoch = 0;
	/** Bumps each time a trade opens; 0 = none yet. */
	uint32 SessionGeneration = 0;
	uint32 PartnerIid = 0;
	FString PartnerName;
	/** Your list and the partner's, in the trade's order. */
	TArray<FAcInventoryNodeState> SelfItems;
	TArray<FAcInventoryNodeState> PartnerItems;
	/** Server completion notices, when the native backend owns the trade. */
	TOptional<uint32> NativeCompletionCount;
	/** The request publish_seq the bridge last took, its AcTradeResult and, when refused, its AcTradeRefusal. */
	uint32 LastRequestSeq = 0;
	uint32 LastResult = AC_TRADE_RESULT_NONE;
	uint32 LastRefusal = AC_TRADE_REFUSAL_NONE;
};

/** v138 (#2902): one of the server's dialogs as the bridge published it: a popup or a yes/no question. */
struct FAcServerDialogEntry
{
	uint32 Serial = 0;
	uint32 Kind = AC_SERVER_DIALOG_KIND_NONE;
	/** A yes/no still waiting for its answer (never set on a popup). */
	bool bOpen = false;
	/** Answers the client refused to send for it (it stays open): a rise means ask again. */
	uint32 AnswerRefusals = 0;
	FString Text;
};

/** v138 (#2902): the bridge's ring of the server's dialogs, oldest first. */
struct FAcServerDialogSnapshotState
{
	uint32 BridgeEpoch = 0;
	uint32 LatestSerial = 0;
	TArray<FAcServerDialogEntry> Entries;
	bool bFromNativeSession = false;
};

/** v182 (#5387): one gameplay window's box as the retail client's player module holds it. */
struct FAcRetailUiWindowState
{
	uint32 ElementId = 0;
	uint32 WindowId = 0;
	bool bHasPosition = false;
	bool bHasSize = false;
	int32 X = 0;
	int32 Y = 0;
	int32 Width = 0;
	int32 Height = 0;
	/** v195: the module's visibility (0x1000008A) for the window, when it holds one. */
	bool bHasSavedVisibility = false;
	bool bSavedVisible = false;
	/** v195: whether the client's window element shows now (UIElement::IsVisible), when it was read. */
	bool bHasLiveVisible = false;
	bool bLiveVisible = false;
	/** v195: a chat window's resting and active opacities as its ChatInterface holds them, when they were read. */
	bool bHasOpacity = false;
	float DefaultOpacity = 0.0f;
	float ActiveOpacity = 0.0f;
};

/** v182 (#5387): the retail client's UI layout state (re/wire/ui-layout-state.md), as the bridge publishes it. */
struct FAcRetailUiLayoutSnapshot
{
	/** In world, and the module read. */
	bool bValid = false;
	/** The player system's layout-file flag: the client's own automatic layout file opened at login. */
	bool bLayoutFileOpened = false;
	/** Changes whenever anything here does. */
	uint32 Generation = 0;
	/** The login's world (empty until the bridge read it). */
	FString WorldName;
	TArray<FAcRetailUiWindowState> Windows;
};

/** v139 (#2903): retail's barber page as the bridge publishes it (AcBarberSession). */
struct FAcBarberSessionState
{
	/** The bridge drives the barber (its hooks are installed). */
	bool bValid = false;
	/** Retail's barber page is open now. */
	bool bOpen = false;
	uint32 BridgeEpoch = 0;
	/** Bumps each time the page opens; 0 = never opened. */
	uint32 SessionGeneration = 0;
	uint32 HeritageKey = 0;
	uint32 GenderKey = 0;
	/** Bit i: retail offers body option i for this character; OptionState bit i: it is on. */
	uint32 OptionMask = 0;
	uint32 OptionState = 0;
	/** The request publish_seq the bridge last took, and its AcBarberResult. */
	uint32 LastRequestSeq = 0;
	uint32 LastResult = AC_BARBER_RESULT_NONE;
};

/** Validated, copied-out player inventory snapshot. No shared-memory pointer escapes. */
struct FAcInventorySnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint64 Generation = 0;
	uint32 Flags = 0;
	uint32 DeclaredNodeCount = 0;
	uint32 DirectCount = 0;
	uint32 EquippedCount = 0;
	uint32 RecursiveCount = 0;
	uint32 PlayerIid = 0;
	uint32 CurrentBurden = 0;
	uint32 MaximumBurden = 0;
	uint32 EncumbranceState = 0;
	uint32 MainPackFreeSlots = 0;
	uint32 ContainerFreeSlots = 0;
	uint32 ItemCapacity = 0;
	uint32 ContainerCapacity = 0;
	/** v102 STypeInt 188; valid only with AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN in Flags. */
	uint32 HeritageGroup = 0;
	/** v102 STypeInt 322, raw; valid only with AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN in Flags. */
	uint32 AetheriaBitfield = 0;
	/** v199 STypeInt 113; valid only with AC_INVENTORY_SNAPSHOT_GENDER_KNOWN in Flags. */
	uint32 Gender = 0;
	/** v199 AcPlayerKillerStatus; valid only with AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN in Flags. */
	uint32 PlayerKillerStatus = 0;
	TArray<FAcInventoryNodeState> Nodes;
};

struct FAcInventoryBurdenState
{
	int32 Weight = 0;
	int32 Capacity = 0;
	int32 Encumbrance = 0;
};

/**
 * v107 (#1915): the rest of retail's examine lines, as the item-detail record carries them. Each
 * field means something only when its AcItemDetailExtraPresent bit is set in PresentMask (ratings:
 * RatingMask); AC_ITEM_DETAIL_EXTRA_READ says the whole group was read. See docs/item-detail-channel.md.
 */
struct FAcItemExamine
{
	uint32 Present = 0;
	uint32 Truncated = 0;
	uint32 Special = 0;
	int32 UniqueCount = 0;
	int32 CleaveCount = 0;
	int32 ResistanceType = 0;
	float PlayerDamage = 0.0f;
	uint64 TotalExperience = 0;
	uint64 NextLevelExperience = 0;
	double CooldownSeconds = 0.0;
	int32 SharedCooldown = 0;
	FString Description;
	FString LastTinkeredBy;
	FString ImbuedBy;
	FString Slayer;
	FString RequirementNames[4];
	bool Has(uint32 Bit) const { return (Present & Bit) != 0u; }
};

/**
 * v157 (#3832): what retail's examine panel shows of an item's use (the item-use record): its use text, level
 * restriction, destination, use requirements, what it restores, a healing kit's bonuses, capacity, pages, lock,
 * mana stone, keys, uses remaining and maker. Each field means something only with its AcItemUsePresent bit;
 * AC_ITEM_USE_READ says the record was filled, so an absent bit then means the panel shows no such line.
 */
struct FAcItemUse
{
	uint32 Present = 0;
	uint32 Truncated = 0;
	int32 MinLevel = 0;
	int32 MaxLevel = 0;
	int32 UseLevel = 0;
	int32 UseSkill = 0;
	int32 UseSkillLevel = 0;
	int32 SpecializedSkill = 0;
	int32 BoosterVital = 0;
	int32 BoostValue = 0;
	int32 RestorationPercent = 0;
	int32 ItemsCapacity = 0;
	int32 ContainersCapacity = 0;
	int32 PagesUsed = 0;
	int32 PagesMax = 0;
	int32 Locked = 0;
	int32 LockResistance = 0;
	int32 LockpickChance = 0;
	int32 StoredMana = 0;
	int32 EfficiencyPercent = 0;
	int32 DestroyPercent = 0;
	int32 Keys = 0;
	int32 Structure = 0;
	/** v163: the portal's AcPortalBitmask (AC_ITEM_USE_PORTAL). */
	uint32 PortalBitmask = 0;
	/** v163: seconds left when it was appraised, negative while it disintegrates (AC_ITEM_USE_LIFESPAN). */
	int32 RemainingLifespan = 0;
	FString UseText;
	FString Destination;
	FString Craftsman;
	FString UseSkillName;
	FString SpecializedSkillName;
	bool Has(uint32 Bit) const { return (Present & Bit) != 0u; }
};

/**
 * v161 (#4010): the item's inscription as retail's examine panel holds it (the inscription record): whether the item
 * takes one, who wrote it, and whether this player may change it. The inscription's words are the detail's Text.
 * Flags is AcItemInscriptionFlags; AC_ITEM_INSCRIPTION_READ says the record was filled.
 */
struct FAcItemInscription
{
	uint32 Flags = 0;
	/** The scribe, empty when nobody has inscribed it. */
	FString ScribeName;
	bool Has(uint32 Bit) const { return (Flags & Bit) != 0u; }
};

/**
 * v164 (#4641): the rest of retail's examine lines (the item-lines record): the weenie's valid locations and
 * ammunition type, a missile weapon's maximum velocity, a weapon's elemental damage bonus, a salvage's item count,
 * the cloak line, the Allegiance Rank / heritage / attribute / vital activation requirements and the allowed wielder
 * and activator. Each field means something only with its AcItemLinesPresent bit; AC_ITEM_LINES_READ says the record
 * was filled, so an absent bit then means the panel shows no such line.
 */
struct FAcItemLines
{
	uint32 Present = 0;
	uint32 ValidLocations = 0;
	/** Public object priority layers for native wearables. Set even with no layers. */
	TOptional<uint32> ClothingPriority;
	/** Weapon subtype from the native appraisal's integer properties. Zero omits the skill suffix. */
	int32 WeaponType = 0;
	int32 AmmoType = 0;
	int32 ElementalDamageBonus = 0;
	int32 SalvagedCount = 0;
	int32 AllegianceRank = 0;
	int32 AttributeLevel = 0;
	int32 VitalLevel = 0;
	bool bVelocityEstimated = false;
	double MaxVelocity = 0.0;
	FString HeritageName;
	FString AttributeName;
	FString VitalName;
	/** String 25 (the client copy, as the examine names); empty means the panel says "the original owner". */
	FString AllowedName;
	bool Has(uint32 Bit) const { return (Present & Bit) != 0u; }
};

struct FAcItemDetailExtras
{
	struct FShieldAppraisal
	{
		TOptional<int32> Level;
		FString UnknownText;
	};

	struct FRequirement
	{
		int32 Kind = 0;
		int32 SkillType = 0;
		int32 Difficulty = 0;
	};

	uint32 PresentMask = 0;
	/** AcItemDetailItemFlag bits 0-15; the bonded and attuned bytes are split out below. */
	uint32 ItemFlags = 0;
	int32 Bonded = 0;
	int32 Attuned = 0;
	int32 RareId = 0;
	uint32 ImbuedEffects = 0;
	FRequirement Requirements[3];
	float MissileDefense = 0.0f;
	float MagicDefense = 0.0f;
	float ManaConversion = 0.0f;
	float ElementalDamage = 0.0f;
	uint32 RatingMask = 0;
	int32 Ratings[AC_ITEM_DETAIL_RATING_COUNT] = {};
	int32 ItemLevel = 0;
	int32 ItemMaxLevel = 0;
	int32 CasterDamageType = 0;
	FAcItemExamine Examine;
	FAcItemUse Use; // v157 (#3832)
	FAcItemInscription Inscription; // v161 (#4010)
	FAcItemLines Lines; // v164 (#4641)
	TOptional<FShieldAppraisal> ShieldAppraisal;

	bool Has(uint32 Bit) const { return (PresentMask & Bit) != 0u; }
	bool HasRating(int32 Index) const
	{
		return Index >= 0 && Index < static_cast<int32>(AC_ITEM_DETAIL_RATING_COUNT) && (RatingMask & (1u << Index)) != 0u;
	}
	bool HasItemFlag(uint32 Flag) const { return Has(AC_ITEM_DETAIL_EXTRA_READ) && (ItemFlags & Flag) != 0u; }
};

/** One v60 item-detail record copied out of shared memory (ADR 0017 P9b1).
 *  Presence is the mask, never a zero test: a legitimate zero and an unobserved
 *  property are otherwise identical bits. See docs/item-detail-channel.md. */
struct FAcItemDetailRecordState
{
	uint32 Iid = 0;
	uint32 PlayerEpoch = 0;
	uint32 DetailGeneration = 0;
	uint32 Flags = 0;
	uint32 IdentityState = 0;
	uint32 CombatState = 0;
	uint32 ArmorState = 0;
	uint32 MagicState = 0;
	uint32 RestrictionState = 0;
	uint32 TextState = 0;
	uint32 ErrorCode = 0;
	uint32 ValuePresentMask = 0;
	TArray<int32> Values;
	TArray<uint32> Spells;
	FString Text;
	/** ADR 0046 P3-14c: the appraisal's enchantment bitfields (see AcItemDetailArmorEnchantBit). */
	uint32 EnchantState = 0;
	uint32 ArmorEnchantBits = 0;
	uint32 WeaponEnchantBits = 0;
	uint32 ResistEnchantBits = 0;
	/** v107 (#1915): retail's remaining examine lines. */
	FAcItemDetailExtras Extras;

	bool HasValue(int32 Slot) const
	{
		return Slot >= 0 && Slot < 32 && (ValuePresentMask & (1u << Slot)) != 0u;
	}
};

/** The v60 item-detail snapshot. Its generation is independent of the inventory
 *  generation on purpose -- appraising does not change the ownership graph, and
 *  tying them would make every appraisal trigger an inventory widget rebuild. */
/** v161 (#4010): the bridge's answer to an inscription: its request's seq, AcInscriptionResult and AcInscriptionRefusal. */
struct FAcInscriptionAnswer
{
	uint32 Seq = 0;
	uint32 Result = 0;
	uint32 Refusal = 0;
	uint32 Iid = 0;
};

struct FAcItemDetailSnapshotState
{
	uint32 PlayerEpoch = 0;
	uint32 Generation = 0;
	uint32 Flags = 0;
	bool bOverflowed = false;
	TArray<FAcItemDetailRecordState> Records;
};

/** Validated, copied-out ADR 0017 external-container session and contents. */
struct FAcExternalContainerSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	bool bActive = false;
	bool bOpening = false;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint64 Generation = 0;
	uint32 Flags = 0;
	uint32 ExternalFlags = 0;
	uint32 DeclaredNodeCount = 0;
	uint32 DirectCount = 0;
	uint32 RecursiveCount = 0;
	uint32 PlayerIid = 0;
	uint32 RootIid = 0;
	uint32 RequestedIid = 0;
	uint32 SessionGeneration = 0;
	uint32 CloseReason = AC_EXTERNAL_CLOSE_NONE;
	uint32 Wcid = 0;
	uint32 ItemType = 0;
	uint32 BaseIconDid = 0;
	uint32 UnderlayIconDid = 0;
	uint32 OverlayIconDid = 0;
	uint32 ClientFlags = 0;
	uint32 Useability = 0;
	uint32 UiEffects = 0;
	uint32 ItemCapacity = 0;
	uint32 ContainerCapacity = 0;
	FString Name;
	TArray<FAcInventoryNodeState> Nodes;
};

struct FAcVendorItemState
{
	uint32 Iid = 0;
	uint32 Wcid = 0;
	uint32 StockOrdinal = 0;
	uint32 Flags = 0;
	uint32 Quantity = 0;
	uint32 MaximumQuantity = 0;
	uint32 UnitPrice = 0;
	uint32 UnitValue = 0;
	uint32 TotalPrice = 0;
	uint32 CurrencyWcid = 0;
	uint32 BaseIconDid = 0;
	uint32 UnderlayIconDid = 0;
	uint32 OverlayIconDid = 0;
	uint32 ItemType = 0;
	uint32 MetadataFlags = 0;
	uint32 ClientFlags = 0;
	uint32 UiEffects = 0;
	FString Name;
};

/** Validated, copied-out ADR 0017 read-only vendor session. */
struct FAcVendorSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	bool bActive = false;
	bool bAlternateCurrency = false;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint64 Generation = 0;
	uint32 Flags = 0;
	uint32 DeclaredItemCount = 0;
	uint32 StockCount = 0;
	uint32 RecentlySoldCount = 0;
	uint32 PlayerSellCandidateCount = 0;
	uint32 VendorIid = 0;
	uint32 CurrencyWcid = 0;
	uint32 SessionGeneration = 0;
	uint32 ResponseGeneration = 0;
	uint32 CloseReason = AC_VENDOR_CLOSE_NONE;
	uint32 AvailableCurrency = 0;
	uint32 AcceptedItemTypes = 0;
	int32 MinimumValue = -1;
	int32 MaximumValue = -1;
	bool bAcceptsMagic = false;
	float BuyPriceMultiplier = 0.0f;
	float SellPriceMultiplier = 0.0f;
	FString CurrencyName;
	FString VendorName;
	TArray<FAcVendorItemState> Items;
};

struct FAcItemShortcutSlotState
{
	uint32 Index = 0;
	uint32 Kind = AC_ITEM_SHORTCUT_EMPTY;
	uint32 ObjectIid = 0;
	uint32 SpellId = 0;
	uint32 Flags = 0;
	uint32 CooldownId = 0;
	float CooldownDuration = 0.0f;
	float CooldownRemaining = 0.0f;
};

/** Validated, copied-out ADR 0017 P8 item shortcut snapshot. */
struct FAcItemShortcutState
{
	bool bValid = false;
	bool bComplete = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	uint32 OccupiedCount = 0;
	TArray<FAcItemShortcutSlotState> Slots;
};

/** One running item cooldown group (v135, #2679). */
struct FAcItemCooldownEntry
{
	uint32 CooldownId = 0;
	float Duration = 0.0f;
	float Remaining = 0.0f;
};

/**
 * Validated, copied-out v135 active item cooldowns (#2679): the player's running item cooldown groups. Every item
 * tile reads its item's group here (an item's CooldownId), the shortcut bar's included, so one item cooling down
 * shows the same on every surface.
 */
struct FAcItemCooldownsState
{
	bool bValid = false;
	uint32 PlayerIid = 0;
	TArray<FAcItemCooldownEntry> Cooldowns;

	/** The running group CooldownId; null when it is not running (or CooldownId is 0, or this is not valid). */
	const FAcItemCooldownEntry* Find(uint32 CooldownId) const
	{
		if (!bValid || CooldownId == 0u)
		{
			return nullptr;
		}
		return Cooldowns.FindByPredicate([CooldownId](const FAcItemCooldownEntry& Entry)
		{
			return Entry.CooldownId == CooldownId;
		});
	}
};

/** Validated, copied-out ADR 0021 P4 player-option snapshot. */
struct FAcPlayerOptionState
{
	bool bValid = false;
	bool bComplete = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 SupportedBits = 0;
	uint64 ValueBits = 0;
	uint64 DefaultBits = 0;
	uint64 ObservedFrame = 0;
};

/** One retained terminal from the ADR 0021 P4 option-operation channel. */
struct FAcPlayerOptionResultState
{
	uint32 PublishedSeq = 0;
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 SubmittedBridgeEpoch = 0;
	uint32 SubmittedPlayerEpoch = 0;
	uint32 SubmittedPlayerIid = 0;
	uint64 SubmittedGeneration = 0;
	uint32 OptionId = 0;
	bool bDesiredValue = false;
	uint32 TerminalState = 0;
	uint32 ErrorCode = 0;
	uint32 NativeResult = 0;
	uint32 Flags = 0;
	bool bBeforeValue = false;
	bool bAfterValue = false;
	uint32 ObservedBridgeEpoch = 0;
	uint32 ObservedPlayerEpoch = 0;
	uint32 ObservedPlayerIid = 0;
	uint64 ObservedGeneration = 0;
};

/** One validated Fellowship row from the ADR 0034 Social snapshot. */
struct FAcFellowshipMemberState
{
	uint32 ObjectId = 0;
	uint32 Level = 0;
	uint32 CachedCp = 0;
	uint32 CachedLuminance = 0;
	uint32 ShareLootFlags = 0;
	uint32 MaxHealth = 0;
	uint32 MaxStamina = 0;
	uint32 MaxMana = 0;
	uint32 CurrentHealth = 0;
	uint32 CurrentStamina = 0;
	uint32 CurrentMana = 0;
	int32 XpSharePercent = 0; // Existing bridge or even-share display value, negative when absent.
	uint32 XpShareWeight = 0;
	uint32 XpShareTotalWeight = 0;
	FString Name;
};

/** Validated, copied-out ADR 0034 Fellowship snapshot. */
struct FAcSocialSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	bool bFellowshipPresent = false;
	bool bInvitePending = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	uint32 FellowshipFlags = 0;
	uint32 LeaderIid = 0;
	uint32 PendingInviteContext = 0;
	FString FellowshipName;
	FString PendingInviterName;
	TArray<FAcFellowshipMemberState> Members;
};

/** Validated, copied-out ADR 0036 native title snapshot. */
struct FAcTitleSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	uint32 DisplayTitleId = 0;
	TArray<uint32> TitleIds;
};

/** Validated, copied-out ADR 0039 native server-link telemetry. */
struct FAcLinkStatusState
{
	bool bValid = false;
	bool bConnected = false;
	bool bHeartbeatValid = false;
	bool bLatencyValid = false;
	bool bPacketLossValid = false;
	bool bPingPending = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 Generation = 0;
	uint32 ConnectionState = 0;
	uint32 LatencyMs = 0;
	uint32 PacketLossPpm = 0;
	uint32 HeartbeatAgeMs = 0;
	uint32 SampleAgeMs = 0;
	uint64 ObservedFrame = 0;
};

/** One validated purchase or maintenance requirement from ADR 0038 housing state. */
struct FAcHousingPaymentState
{
	uint32 Wcid = 0;
	uint32 Required = 0;
	uint32 Paid = 0;
	uint32 Flags = 0;
	FString Singular;
	FString Plural;
};

/** Validated, copied-out ADR 0038 authoritative housing snapshot. */
struct FAcHousingSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	bool bHasHouse = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	uint32 PurchaseTime = 0;
	uint32 MaintenanceTime = 0;
	uint32 HouseType = 0;
	uint32 MaintenanceFree = 0;
	uint32 CellId = 0;
	uint32 HookVisibility = AC_HOUSING_HOOK_VISIBILITY_UNKNOWN;
	uint64 HookGeneration = 0;
	FVector3f Origin = FVector3f::ZeroVector;
	TArray<FAcHousingPaymentState> Purchase;
	TArray<FAcHousingPaymentState> Maintenance;
};

/** Validated, copied-out ADR 0040 v81 UST session snapshot. */
struct FAcCraftingSessionState
{
	bool bValid = false;
	bool bOpen = false;
	bool bHooksInstalled = false;
	bool bStagingOnly = true;
	bool bMutationReady = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint32 ToolIid = 0;
	uint32 SessionGeneration = 0;
	uint32 LastEvent = AC_CRAFTING_EVENT_NONE;
	uint32 OpenCount = 0;
	uint32 CloseCount = 0;
	uint64 ObservedFrame = 0;
};

/** Validated client-authored profile for the currently active physical property marker. */
struct FAcHousingProfileState
{
	bool bValid = false;
	bool bComplete = false;
	bool bActive = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	uint32 MarkerIid = 0;
	uint32 HouseId = 0;
	uint32 OwnerIid = 0;
	uint32 Bitmask = 0;
	uint32 HouseType = 0;
	uint32 MinLevel = 0;
	uint32 MaxLevel = 0;
	uint32 MinAllegianceRank = 0;
	uint32 MaxAllegianceRank = 0;
	uint32 MaintenanceFree = 0;
	/** v111 (#2086): the profile's owner name; empty for no owner or one the client left out. */
	FString OwnerName;
	TArray<FAcHousingPaymentState> Purchase;
	TArray<FAcHousingPaymentState> Maintenance;
};

struct FAcHousingGuestState
{
	uint32 Iid = 0;
	bool bStorage = false;
	uint32 Flags = 0;
	FString Name;
};

/** Validated authoritative UpdateHAR access record. */
struct FAcHousingAccessState
{
	bool bValid = false;
	bool bComplete = false;
	bool bOpenHouse = false;
	bool bAllegianceGuest = false;
	bool bAllegianceStorage = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	uint32 HarVersion = 0;
	uint32 MonarchIid = 0;
	uint32 RoommateCount = 0;
	TArray<FAcHousingGuestState> Guests;
};

struct FAcAllegianceMemberState
{
	uint32 ObjectId = 0;
	uint32 Rank = 0;
	uint32 Level = 0;
	uint32 Gender = 0;
	uint32 Heritage = 0;
	uint32 XpProduced = 0;
	uint32 XpCached = 0;
	uint32 Loyalty = 0;
	uint32 Leadership = 0;
	FString Name;
	FString Title;
	bool bOnline = false;
};

/** Validated, copied-out ADR 0034 Allegiance snapshot. */
struct FAcAllegianceSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	bool bPresent = false;
	bool bInvitePending = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	uint32 Rank = 0;
	uint32 TotalMembers = 0;
	uint32 TotalFollowers = 0;
	uint32 MonarchIid = 0;
	uint32 PatronIid = 0;
	uint32 PendingSwearContext = 0;
	FString AllegianceName;
	FString PendingSwearerName;
	FAcAllegianceMemberState Self;
	FAcAllegianceMemberState Monarch;
	FAcAllegianceMemberState Patron;
	TArray<FAcAllegianceMemberState> Vassals;
};

struct FAcFriendState
{
	uint32 ObjectId = 0;
	bool bOnline = false;
	FString Name;
};

/** Validated, process-owned copy of the independent v67 Friends snapshot. */
struct FAcFriendsSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	TArray<FAcFriendState> Friends;
};

struct FAcSquelchEntryState
{
	bool bAccount = false;
	FString Name;
};

/** Validated, process-owned copy of the independent v68 Squelch snapshot. */
struct FAcSquelchSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	TArray<FAcSquelchEntryState> Entries;
};

struct FAcMagicSpellState
{
	uint32 SpellId = 0;
	uint32 IconId = 0;
	uint32 IconPowerLevel = 0;
	uint32 Flags = 0;
	uint32 School = 0;
	uint32 Category = 0;
	uint32 Bitfield = 0;
	uint32 TargetType = 0;
	int32 BaseMana = 0;
	int32 Power = 0;
	int32 DisplayOrder = 0;
	/** v125 (#2334): retail's scarab level (1-10; 0 unknown); IconPowerLevel is the spell level I-VIII. */
	uint32 ScarabLevel = 0;
	bool bLearned = false;
	FString Name;
	FString Description;
};

struct FAcMagicEffectState
{
	uint32 RawEnchantmentId = 0;
	uint32 SpellId = 0;
	uint32 SpellSetId = 0;
	uint32 SourceIid = 0;
	uint32 Flags = 0;
	uint32 Category = 0;
	int32 PowerLevel = 0;
	uint32 StatType = 0;
	uint32 StatKey = 0;
	float StatValue = 0.0f;
	float DurationSeconds = 0.0f;
	float RemainingSeconds = 0.0f;
	bool bHelpful = false;
	bool bHarmful = false;
	bool bTimed = false;
	bool bSourceSustained = false;
};

/** Validated, process-owned copy of the v69 ADR 0035 Magic snapshot. */
struct FAcMagicSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	bool bSpellbookOnly = false;
	uint32 Flags = 0;
	uint32 PlayerIid = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	/**
	 * v127 (#2370): the client clock (AcBridge_ClientClockMs of Timer::cur_time) the effects'
	 * RemainingSeconds were taken at; meaningful only with bObservedTimeValid.
	 */
	bool bObservedTimeValid = false;
	uint32 ObservedClientMs = 0;
	uint32 SourceSpellCount = 0;
	uint32 SourceEffectCount = 0;
	uint32 HelpfulCount = 0;
	uint32 HarmfulCount = 0;
	TArray<FAcMagicSpellState> Spells;
	TArray<FAcMagicEffectState> Effects;
};

struct FAcJournalContractState
{
	uint32 ContractId = 0;
	uint32 Stage = 0;
	uint32 Flags = 0;
	uint32 ContactStartCellId = 0;
	uint32 ContactEndCellId = 0;
	uint32 QuestCellId = 0;
	double TimeWhenDone = 0.0;
	double TimeWhenRepeats = 0.0;
	double TimeOfServerUpdate = 0.0;
	FString Name;
	FString Description;
	FString DescriptionProgress;
	FString ContactStartName;
	FString ContactEndName;
};

/** Validated, process-owned copy of the v70 ADR 0037 Contracts snapshot. */
struct FAcJournalSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	bool bOverflow = false;
	uint32 Flags = 0;
	uint32 PlayerIid = 0;
	uint32 ActionBridgeEpoch = 0;
	uint32 ActionPlayerEpoch = 0;
	uint64 Generation = 0;
	uint64 ObservedFrame = 0;
	uint32 SourceCount = 0;
	uint32 OverflowCount = 0;
	double ClientTime = 0.0;
	TArray<FAcJournalContractState> Contracts;
};

struct FAcPreWorldIdentityState
{
	uint32 Gid = 0;
	uint32 Flags = 0;
	uint32 RosterOrder = 0;
	uint32 NativeSlot = UINT32_MAX;
	uint32 GreyedSeconds = 0;
	FString RawName;
	FString DisplayName;
};

/** Validated, copied-out ADR 0020 authoritative pre-world roster. */
struct FAcPreWorldSnapshotState
{
	bool bValid = false;
	bool bComplete = false;
	bool bStale = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint64 Generation = 0;
	uint32 Mode = AC_PREWORLD_MODE_UNAVAILABLE;
	uint32 Availability = 0;
	uint32 SelectedGid = 0;
	uint32 AllowedCharacters = 0;
	uint32 ActiveCount = 0;
	uint32 DeletedCount = 0;
	uint32 InvalidReason = AC_PREWORLD_INVALID_NONE;
	uint32 StaleTicks = 0;
	uint32 NativeSetStatus = 0;
	TArray<FAcPreWorldIdentityState> Identities;
};

/** Validated, process-owned copy of one retained ADR 0020 terminal. */
struct FAcPreWorldOperationResultState
{
	uint32 PublishedSeq = 0;
	uint32 RequestSeq = 0;
	uint64 RequestId = 0;
	uint32 Flags = 0;
	uint32 SubmittedBridgeEpoch = 0;
	uint64 ObservedGeneration = 0;
	uint32 Operation = AC_PREWORLD_OPERATION_NONE;
	uint32 TargetGid = 0;
	uint32 TerminalState = AC_PREWORLD_TERMINAL_NONE;
	uint32 ErrorCode = AC_PREWORLD_ERROR_NONE;
	uint32 NativeResult = 0;
	uint32 ObservedMode = AC_PREWORLD_MODE_UNAVAILABLE;
	uint32 ObservedSelectedGid = 0;
	uint32 CreationFlags = 0;
	uint32 VerificationResponse = 0;
	uint32 ResultGid = 0;
	FString ReturnedName;
};

/** A copied-out teleport/load-handshake snapshot (protocol v27 AcTeleport, ADR 0012).
 * bActive mirrors AC_TP_ACTIVE: the bridge is withholding the client's load-complete ack
 * (a portal-space transition is in progress). TeleportSeq bumps once per hold begun --
 * the reader edge-detects it to start a fresh transition. DestLandblock/DestCellId are the
 * destination the reader must stream before publishing readiness (AcBridge_PublishReady). */
struct FAcTeleportState
{
	bool   bActive = false;
	/** AC_TP_CLIENT_EXITED: acclient left portal space (SmartBox.creature_mode fell). This -- not bActive's
	 *  falling edge -- is where the exit's hard CUT belongs: the client emits its ack ~1 s AFTER its portal
	 *  space ends, so the replay (bActive->false) is measurably late.
	 *  A LEVEL, not a pulse: it stays set for the rest of the hold, so consumers must edge-detect it.
	 *  CORRECTED 2026-07-17: this comment used to add "and its exit warp is playing". It is the MIDPOINT of
	 *  that warp -- the client's collapse is already ~1 s old by here. It is the right edge for the cut and
	 *  the WRONG edge to start a transition on; use ClientWarp for the arc itself. */
	bool   bClientExited = false;
	/** AC_TP_CLIENT_WARP: acclient is driving its own exit distortion, so ClientWarp is live. Rising edge is
	 *  the collapse START (~1 s before bClientExited); falling edge is the true end of the transition.
	 *  False against an older bridge that never sets it -- consumers must keep a fallback. */
	bool   bClientWarpValid = false;
	/** v53 discriminator for otherwise-identical idle warp arcs. Require bClientModeValid before using
	 *  bClientInPortalSpace: logout begins its warp in world mode, while teleport/login begins inside
	 *  portal space. */
	bool   bClientModeValid = false;
	bool   bClientInPortalSpace = false;
	/** acclient's OWN exit distortion, normalised: 0 = undistorted, 1 = the central singularity. Valid only
	 *  while bClientWarpValid. Spans the WHOLE arc -- ramps 0->1 as portal space collapses, is ~1 at the cut
	 *  (bClientExited), then falls 1->0 as the world opens back out. Following this keeps the visual in sync
	 *  with the client by construction, with no duration to tune and no curve to fit. */
	float  ClientWarp = 0.0f;
	uint32 TeleportSeq = 0;
	uint32 DestLandblock = 0;
	uint32 DestCellId = 0;
	uint32 HeldMs = 0;
	uint32 NativeEpoch = 0;
	bool bNativeLogoffRequested = false;
};

/**
 * A coherent snapshot of the bridge-written AcAudioControl block (ADR 0025 P2/P3,
 * protocol v62). Read every tick (not dirty-gated): UAcAudioDomain needs the live
 * readiness/generation each frame. See FAcBridgeReader::ReadAudioControl.
 */
struct FAcAudioControlState
{
	uint32 Epoch = 0;              // == AcSoundEvents.epoch for this install; 0 = reset in progress
	uint32 Generation = 0;         // bridge ownership generation (bumped per REPLAY drain attempt)
	uint32 AckedModeGen = 0;       // CERTIFIED echo of AcAudioRequest.mode_gen (set with RING_DRAINED)
	uint32 AckedMode = 0;          // AcAudioMode established, or AC_AUDIO_MODE_REJECTED
	uint32 Flags = 0;              // AcAudioControlFlags
	uint32 FaultCode = 0;          // AcAudioFaultCode (meaningful only while AC_AUDIO_FAULT set)
	uint32 SuppressCutoverSeq = 0; // v62: arm-time ring-seq boundary; the render baseline UE latches
	bool   bValid = false;         // false if not connected or the seqlock could not be read
};

/** Independently seqlocked retail player-map state (ADR 0026 P3, protocol v63). */
struct FAcMapPlayerState
{
	bool bSnapshotValid = false;
	bool bMarkerValid = false;
	bool bCoordinateQueryValid = false;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
	uint64 ObservedFrame = 0;
	double CoordinateEastWest = 0.0;
	double CoordinateNorthSouth = 0.0;
};

/**
 * Per-drain result + producer-side counters from FAcBridgeReader::ReadSoundEvents (ADR 0025 P3).
 * The Ring* fields are the bridge's CUMULATIVE per-epoch counters (reset to 0 on a bridge reload);
 * the consumer tracks their per-epoch deltas. ReaderDropped is this reader's own loss (lag resync
 * + a torn/lapped copy discarded rather than delivered).
 */
struct FAcSoundRingStats
{
	uint32 Epoch = 0;         // the epoch this drain read under (0 = reset in progress / not read)
	uint32 FirstOrdinal = 0;  // ring ordinal of Out's first appended element this drain (Out[i] -> +i)
	uint32 ReaderDropped = 0; // reader-side loss THIS drain: lag resync + a torn/lapped copy
	uint32 RingDropped = 0;   // producer cumulative capture-ring overflow (AcSoundEvents.dropped)
	uint32 RingBackstop = 0;  // producer cumulative AC_SOUND_BACKSTOP dispatches (defect)
	uint32 RingNested = 0;    // producer cumulative AC_SOUND_NESTED dispatches (anomaly)
	bool   bValid = false;    // true when Epoch is a live nonzero epoch (Ring* fields meaningful)
};

struct FAcBridgeReaderScratch;

/** Retained cursor for executed particle operations; never shared with script requests. */
struct FAcParticleEventCursor
{
	uint32 Epoch = 0;
	uint32 NextSequence = 0;
	uint32 Dropped = 0;
	uint32 Faults = 0;
	uint32 RegistryOverflow = 0;
	uint32 ThreadMismatch = 0;
	bool bInitialized = false;
};

struct FAcParticleEventBatch
{
	uint32 Epoch = 0;
	uint32 NextSequence = 0;
	// Loss counters belong to the paired census, not a potentially newer ring.
	uint32 Dropped = 0;
	uint32 Faults = 0;
	uint32 RegistryOverflow = 0;
	uint32 ThreadMismatch = 0;
	uint32 ReaderDropped = 0;
	bool bReady = false;
	// Discard retained ownership. If ready, restore only complete owner censuses
	// from the paired frame; never replay the ring as invented historical Creates.
	bool bReset = false;
	TArray<AcParticleEvent> Events;
};
