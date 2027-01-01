#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AcBridgeReaderTypes.h"
#include "AcUiInventoryModel.generated.h"

class UAcInventoryDomain;
struct FAcUiAppraisal; // ADR 0017 P9b2: ApplyAppraisalToDetail takes it by const ref (full def in .cpp).

UENUM(BlueprintType)
enum class EAcInventoryTransferAction : uint8
{
	None = 0,
	Give = 1,
	Drop = 2,
};

USTRUCT(BlueprintType)
struct FAcUiInventoryTransferRequest
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Inventory|Transfer")
	EAcInventoryTransferAction Action = EAcInventoryTransferAction::None;
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Inventory|Transfer")
	int64 ExpectedBridgeEpoch = 0;
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Inventory|Transfer")
	int64 ExpectedPlayerEpoch = 0;
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Inventory|Transfer")
	int64 ExpectedInventoryGeneration = 0;
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Inventory|Transfer")
	int64 SourceIid = 0;
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Inventory|Transfer")
	int64 TargetIid = 0;
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Inventory|Transfer")
	int32 Quantity = 0;
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Inventory|Transfer")
	bool bForceProtected = false;
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Inventory|Transfer")
	bool bConfirmed = false;
};

USTRUCT(BlueprintType)
struct FAcUiInventoryTransferDecision
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory|Transfer")
	bool bAllowed = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory|Transfer")
	bool bRequiresProtectedForce = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory|Transfer")
	bool bRequiresConfirmation = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory|Transfer")
	int64 ReasonFlags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory|Transfer")
	int32 Error = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory|Transfer")
	FString Message;
};

USTRUCT(BlueprintType)
struct FAcUiInventoryItem
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 Iid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 Wcid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ParentIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ParentKind = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bContainerSlot = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Ordinal = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Depth = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ItemType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ClientFlags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bWielded = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ValidWieldLocations = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 CurrentWieldLocation = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 StackSize = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 MaxStackSize = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ItemCapacity = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ContainerCapacity = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 BaseBurden = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 BaseValue = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Material = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") float Workmanship = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 BaseIconDid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 UnderlayIconDid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 OverlayIconDid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Useability = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ActionEligibility = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 MetadataFlags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 UiEffects = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 RareId = 0;
	/** Units or uses left (a salvage bag's units, a kit's uses); MaxStructure 0 = the item has none. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Structure = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 MaxStructure = 0;
	/** The item's shared cooldown group (0: none); UAcInventoryDomain::GetItemCooldowns says whether it is running. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 CooldownId = 0;
	/**
	 * The coverage layers a piece of armour or clothing takes (retail's ClothingPriority), known while MetadataFlags
	 * carries AC_INVENTORY_META_CLOTHING_PRIORITY: retail refuses a piece whose layers meet a worn one's, and the
	 * higher value is the outer piece.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ClothingPriority = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bFavorite = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bProtected = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") FString Name;
};

UENUM(BlueprintType)
enum class EAcInventoryView : uint8
{
	PhysicalBags,
	OneBag,
	Equipment,
};

UENUM(BlueprintType)
enum class EAcInventorySort : uint8
{
	Physical,
	Manual,
	Name,
	Type,
	Value,
	Burden,
};

UENUM(BlueprintType)
enum class EAcInventoryFilter : uint8
{
	All,
	Favorites,
	Protected,
	Usable,
};

/** The player's heritage (ACE HeritageGroup, STypeInt 188). Unknown also covers values it does not name. */
UENUM(BlueprintType)
enum class EAcHeritageGroup : uint8
{
	Unknown = 0,
	Aluvian = 1,
	Gharundim = 2,
	Sho = 3,
	Viamontian = 4,
	Umbraen = 5, // ACE Shadowbound
	GearKnight = 6,
	Tumerok = 7,
	Lugian = 8,
	Empyrean = 9,
	Penumbraen = 10,
	Undead = 11,
	Olthoi = 12,
	OlthoiAcid = 13,
};

/** The player's PK status as retail's character panels name it (v199). */
UENUM()
enum class EAcPlayerKillerStatus : uint8
{
	Unknown = 0,
	NonPlayerKiller,
	PlayerKiller,
	PlayerKillerLite,
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcInventoryChanged);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcExternalContainerChanged);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcVendorChanged);

USTRUCT(BlueprintType)
struct FAcUiExternalContainer
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bValid = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bComplete = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bActive = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bOpening = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bHouseStorage = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bHouseHook = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 Generation = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 SnapshotFlags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 RootIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 RequestedIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 SessionGeneration = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 CloseReason = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 Wcid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ItemType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 BaseIconDid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 UnderlayIconDid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 OverlayIconDid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ClientFlags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 UiEffects = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ItemCapacity = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ContainerCapacity = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 DirectCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 RecursiveCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") FString Name;
};

/** v144 (#3019): the open secure trade as UAcTradeDomain reads it (re/offsets/trade.md). */
struct FAcUiTrade
{
	bool bOpen = false;
	/** You opened it. */
	bool bInitiator = false;
	/** You accepted the trade as it stands; your partner did. */
	bool bAccepted = false;
	bool bPartnerAccepted = false;
	/** A list held more items than the bridge publishes. */
	bool bOverflow = false;
	/** Bumps each time a trade opens. */
	uint32 SessionGeneration = 0;
	int64 PartnerIid = 0;
	FString PartnerName;
	/** Your list and your partner's, in the trade's order. */
	TArray<FAcUiInventoryItem> SelfItems;
	TArray<FAcUiInventoryItem> PartnerItems;
};

USTRUCT(BlueprintType)
struct FAcUiVendorItem
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 Iid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 Wcid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 Ordinal = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 Flags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 Quantity = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 MaximumQuantity = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 UnitPrice = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 UnitValue = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 TotalPrice = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 CurrencyWcid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 BaseIconDid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 UnderlayIconDid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 OverlayIconDid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 ItemType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 MetadataFlags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 ClientFlags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 UiEffects = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bFavorite = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bProtected = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") FString Name;
};

/**
 * #2445: sell-candidate refusals retail's acceptability check (the bridge's AC_VENDOR_ITEM_ACCEPTED) cannot
 * see but the server makes, laid over FAcUiVendorItem::Flags by the model in place of ACCEPTED. They sit
 * above the protocol's 32 flag bits. UNSELLABLE: the item's appraisal says it cannot be sold (IsSellable
 * false: Arrows, keys, Water, Academy gear), or, until it is appraised itself, an appraisal of another item
 * of its class (WCID) says so (#2552). NOT_EMPTY: a pack that still holds items. An item whose class no
 * appraisal has answered yet is not known to be unsellable; the server's refusal of it is reported after
 * the sale.
 */
static constexpr int64 AC_UI_VENDOR_ITEM_REJECTED_UNSELLABLE = 1ll << 32;
static constexpr int64 AC_UI_VENDOR_ITEM_REJECTED_NOT_EMPTY = 1ll << 33;

/**
 * The most of one item a purchase line may ask for: retail's buy list refuses more ("I can't possibly
 * sell you that much!", gmVendorUI AddToBuyList), and the bridge's own gate is the same.
 */
inline constexpr int64 AcVendorMaxLineQuantity = 5000;

USTRUCT(BlueprintType)
struct FAcUiVendor
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bValid = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bComplete = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bActive = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bAlternateCurrency = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 Generation = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 SnapshotFlags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 VendorIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 CurrencyWcid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 SessionGeneration = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 ResponseGeneration = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 CloseReason = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 AvailableCurrency = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 StockCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 RecentlySoldCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 PlayerSellCandidateCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 AcceptedItemTypes = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 MinimumValue = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 MaximumValue = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bAcceptsMagic = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") float BuyPriceMultiplier = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") float SellPriceMultiplier = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") FString CurrencyName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") FString VendorName;
};

USTRUCT(BlueprintType)
struct FAcUiVendorStageEntry
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 Iid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 Wcid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bSell = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 Quantity = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 MaximumQuantity = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 UnitPrice = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int64 TotalPrice = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bEquipped = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bFavorite = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bProtected = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") FString Name;
};

UENUM(BlueprintType)
enum class EAcUiInventoryDetailState : uint8
{
	Unknown,
	Pending,
	Known,
	Stale,
	Failed,
};

// ADR 0017 P9b2: per-field presence for the appraisal channel. Coarse group states cannot
// gate individual fields -- HandleAppraisal marks a whole group KNOWN when ANY member is
// present, so gating on the group would render a genuinely-absent field as 0 (invariant 6).
// These bits track exactly which appraisal fields were observed.
namespace AcAppraisalField
{
	enum Type : int32
	{
		Value         = 1 << 0,
		Encumbrance   = 1 << 1,
		Workmanship   = 1 << 2,
		ArmorLevel    = 1 << 3,
		ArmorMods     = 1 << 4,
		Weapon        = 1 << 5, // damage/time/variance/mod/offense + skill/type
		WeaponDefense = 1 << 6,
	};
}

// ADR 0017 P9b2 appraisal-channel error codes, disjoint from the v60 producer codes (< 16).
static constexpr int32 AC_UI_DETAIL_ERR_APPRAISAL_FAILED = 100;
static constexpr int32 AC_UI_DETAIL_ERR_APPRAISAL_TIMEOUT = 101;

USTRUCT(BlueprintType)
struct FAcUiInventoryDetail
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 Iid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 PlayerEpoch = 0;
	// Overall detail-request lifecycle (data availability). In-flight is tracked separately by
	// the domain's PendingDetailIid, NOT by this being Pending. Recomputed after every channel
	// mutation: Known if any usable data, Failed if the appraisal failed with no v60 data, etc.
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") EAcUiInventoryDetailState State = EAcUiInventoryDetailState::Unknown;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") FString Text;
	/** Long-text group state. KNOWN with empty Text is not produced -- an item without an
	 *  inscription leaves this UNKNOWN (we have no long text), never a known-empty string. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 TextState = 0;
	/** AcItemDetailFlags: SPELLS_TRUNCATED / TEXT_TRUNCATED, so the UI can mark a clipped
	 *  spell list or description rather than presenting it as complete. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Flags = 0;
	/** Failure reason, meaningful only when a group is FAILED (e.g. a malformed spellbook). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ErrorCode = 0;
	// ADR 0017 P9b2 appraisal channel, INDEPENDENT of the v60 detail channel above. The two
	// channels never write each other's status: IngestItemDetails owns the v60 half, the model's
	// ApplyAppraisalToDetail/MarkAppraisalFailed own this half. Overall State (above) is recomputed
	// from both. AppraisalState is the appraisal-success signal that bSuccess used to carry.
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") EAcUiInventoryDetailState AppraisalState = EAcUiInventoryDetailState::Unknown;
	/** Per-field presence for the appraisal channel; bits are AcAppraisalField::Type. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 AppraisalPresentMask = 0;
	/** Appraisal failure reason when AppraisalState==Failed: AC_UI_DETAIL_ERR_APPRAISAL_*. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 AppraisalErrorCode = 0;
	// ADR 0017 P9b1 typed fields from the v60 detail channel.
	//
	// Presence is ValuePresentMask, never a zero test: an item tinkered zero times and
	// an unread property are otherwise the same value. Use HasValue().
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ValuePresentMask = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") TArray<int32> Values;
	/** Client SpellID values, NOT DataIDs -- resolving these as assets will fail. An
	 *  empty array with MagicState KNOWN means the item genuinely has no spells; with
	 *  MagicState UNKNOWN it means we have not read them. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") TArray<int64> Spells;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 RestrictionState = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 MagicState = 0;
	/** ADR 0046 P3-14c: the appraisal's enchantment bitfields, as the client's own examine panel
	 *  colours its lines from them (bits 0-15 enchanted, bit << 16 beneficial). EnchantState is an
	 *  AcItemDetailFieldState: UNKNOWN from a producer that did not read them. Read them through
	 *  UAcUiInventoryModel::GetStatEnchantment. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 EnchantState = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ArmorEnchantBits = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 WeaponEnchantBits = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ResistEnchantBits = 0;
	/** v107 (#1915): retail's remaining examine lines (the item tooltip reads them; not Blueprint-facing). */
	FAcItemDetailExtras Extras;
	// Armor and weapon numbers travel on the UI-event appraisal, not the detail channel
	// (AcUiAppraisal already carries them and duplicating a value is two things to keep
	// in step). They are merged into this same record, so a consumer sees one item.
	// DEPRECATED (ADR 0017 P9b2): these coarse group states could not gate individual fields --
	// a group went KNOWN when ANY member was present, so gating on them fabricated absent fields
	// (invariant 6). Presence is now per-field via AppraisalState + AppraisalPresentMask; the
	// appraisal path no longer writes these three, so they stay Unknown. Retained (not deleted) so
	// no Blueprint reader breaks. The v60 MagicState/RestrictionState/TextState above are LIVE.
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 IdentityState = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 CombatState = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ArmorState = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ArmorLevel = 0;
	/** Eight resistances in AcUiArmorModIndex order: slash, pierce, bludgeon, cold,
	 *  fire, acid, electric, nether. ADR 0017 P9b0 proved the last two were published
	 *  transposed from v29 until it was fixed -- do not reorder without live evidence. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") TArray<float> ArmorMods;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 DamageType = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 WeaponSkill = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 WeaponDamage = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 WeaponTime = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") float DamageVariance = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") float DamageMod = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") float WeaponOffense = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") float WeaponDefense = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Value = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Encumbrance = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Workmanship = 0;
	/** Detail-channel generation this came from; independent of inventory generation. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 SourceGeneration = 0;
	/** World seconds at ingestion. Without this, ADR 0017 section 11's stale state and
	 *  the 5 s dynamic refresh are literally unrepresentable. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") float LastRefreshedSeconds = 0.0f;

	/** Plain accessor: UFUNCTION is not permitted inside a USTRUCT. Blueprint consumers
	 *  read ValuePresentMask directly, or go through the model's helper. */
	bool HasValue(int32 Slot) const
	{
		return Slot >= 0 && Slot < 32 && Values.IsValidIndex(Slot) &&
			(ValuePresentMask & (1 << Slot)) != 0;
	}

	// ADR 0017 P9b2: was this appraisal field observed? Bit is one of AcAppraisalField::Type.
	// Presence is the mask, never a zero test -- a genuinely-absent field and a zero-valued one
	// are otherwise indistinguishable (invariant 6).
	bool HasAppraisalField(int32 Bit) const
	{
		return (AppraisalPresentMask & Bit) != 0;
	}
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnAcInventoryDetailChanged,
	const FAcUiInventoryDetail&, Detail);

USTRUCT(BlueprintType)
struct FAcUiInventoryOperationResult
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 RequestId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Action = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 State = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Error = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 Flags = 0;
	/** The item the request acted on (0 for the game's own notices). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 SourceIid = 0;
	/** What a use on something acted on, or whom a gift went to, else 0. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 TargetIid = 0;
	/** The game's own refusal code (a WeenieError) with Error SERVER_REFUSED; 0 when it gave none. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 NativeError = 0;
	/** Human-readable refusal reason from the native backend when available (display only). */
	FString Reason;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ObservedInventoryGeneration = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ObservedExternalGeneration = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 ObservedVendorGeneration = 0;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnAcInventoryOperationResult,
	const FAcUiInventoryOperationResult&, Result);

// ADR 0017 P9b2: identifies a comparable stat. The model owns presence + value (per each
// stat's channel); the widget maps the StatId to a label + printf format. Keeping the two in
// one enum guarantees the readout and the comparison line cannot describe different stats.
enum class EAcComparableStat : uint8
{
	Value0, Value1, Value2, Value3, Value4, Value5,
	Value6, Value7, Value8, Value9, Value10,
	TinkerCount,
	ArmorLevel,
	ArmorMod0, ArmorMod1, ArmorMod2, ArmorMod3,
	ArmorMod4, ArmorMod5, ArmorMod6, ArmorMod7,
	WeaponDamage, WeaponTime, DamageVariance, DamageMod, WeaponOffense,
	WeaponDefense,
	DamageType, WeaponSkill,
	ItemValue, Encumbrance, Workmanship,
	/** v107: a caster's mana conversion and elemental damage bonuses (the resist enchantment bits). */
	ManaConversion, ElementalDamage,
};

/** ADR 0046 P3-14c: how enchantments change one appraised stat, from the appraisal's bitfields. */
enum class EAcStatEnchantment : uint8
{
	/** The bitfields were not read, or the stat has no bit. */
	Unknown,
	/** Read, and no enchantment changes the stat. */
	None,
	/** Enchanted for the better (the client panel's green line). */
	Beneficial,
	/** Enchanted for the worse (the client panel's red line). */
	Harmful,
};

// One row of the comparable-stat table. Present() folds in the stat's CHANNEL state, so a gate
// is never a coarse group state nor a non-zero value (invariant 6). Value() widens every stat to
// double for a single delta subtraction; bFloat picks the format, bIsDelta excludes label-only
// stats (DamageType/WeaponSkill) from deltas and from the "is comparable" test.
struct FAcComparableStatDesc
{
	enum class EKind : uint8 { ValueSlot, ArmorMod, AppraisalScalar };

	EAcComparableStat StatId;
	EKind Kind;
	int32 Index;        // ValueSlot: value slot; ArmorMod: resistance index; else unused.
	int32 AppraisalBit; // AcAppraisalField bit for appraisal-channel stats; 0 for value slots.
	bool bFloat;
	bool bIsDelta;

	ACBRIDGE_API bool Present(const FAcUiInventoryDetail& Detail) const;
	ACBRIDGE_API double Value(const FAcUiInventoryDetail& Detail) const;
};

/**
 * Immutable Blueprint/mod-facing inventory read/detail model (ADR 0017 P0/P1). The
 * inventory domain replaces the complete snapshot atomically; callers never
 * receive mutable shared-memory storage or pointers.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcUiInventoryModel : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool IsComplete() const { return bComplete; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int64 GetSnapshotFlags() const { return SnapshotFlags; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int64 GetGeneration() const { return Generation; }
	// ADR 0017 P9a: Favorite, Protected, and manual-slot edits are local presentation
	// state. They change what every slot renders but deliberately do NOT advance the
	// authoritative Generation, so a generation-only rebuild gate would freeze them on
	// screen. Consumers that cache rendered content must include this too.
	uint64 GetLocalRevision() const { return LocalRevision; }
	// ADR 0017 P9a: authoritative snapshots accepted. Paired with the widget's
	// content-rebuild count it shows how many applies produced no rebuild, which is
	// the whole point of the generation gate.
	uint64 GetSnapshotApplyCount() const { return SnapshotApplyCount; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int64 GetBridgeEpochForRequest() const { return BridgeEpoch; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int64 GetPlayerEpochForRequest() const { return PlayerEpoch; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int64 GetPlayerIidForRequest() const { return PlayerIid; }
	uint32 GetPlayerEpoch() const { return PlayerEpoch; }
	uint32 GetBridgeEpoch() const { return BridgeEpoch; }
	uint32 GetPlayerIid() const { return PlayerIid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetItemCount() const { return Items.Num(); }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetCurrentBurden() const { return CurrentBurden; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetMaximumBurden() const { return MaximumBurden; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetEncumbranceState() const { return EncumbranceState; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetMainPackFreeSlots() const { return MainPackFreeSlots; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetContainerFreeSlots() const { return ContainerFreeSlots; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetItemCapacity() const { return ItemCapacity; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetContainerCapacity() const { return ContainerCapacity; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetDirectCount() const { return DirectCount; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetEquippedCount() const { return EquippedCount; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetRecursiveCount() const { return RecursiveCount; }
	// v102 player traits for the paper doll. Each is known only once the bridge has
	// published it on a valid snapshot; the values read 0 while unknown.
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool IsHeritageKnown() const { return bHeritageKnown; }
	/** The raw HeritageGroup (0 while unknown); see GetHeritage for the named value. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetHeritageGroup() const { return HeritageGroup; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") EAcHeritageGroup GetHeritage() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool IsAetheriaKnown() const { return bAetheriaKnown; }
	/** The raw AetheriaBitfield: 1 blue, 2 yellow, 4 red sigil slot unlocked (0 while unknown). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetAetheriaBitfield() const { return AetheriaBitfield; }
	// v199 player identity for the character sheet header, known like the traits above.
	bool IsGenderKnown() const { return bGenderKnown; }
	/** The raw Gender, STypeInt 113: 1 Male, 2 Female (0 while unknown). */
	int32 GetGender() const { return Gender; }
	/** Unknown until the bridge publishes the status. */
	EAcPlayerKillerStatus GetPlayerKillerStatus() const { return PlayerKillerStatus; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") TArray<FAcUiInventoryItem> GetItems() const { return Items; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool FindItem(int64 Iid, FAcUiInventoryItem& OutItem) const;
	/**
	 * #2301: how many of Wcid the player holds, every stack in every pack and worn counted (0 without a
	 * complete snapshot, whose sum would be partial): of the Pyreal, the coin total retail's toolbar names an owned coin stack with.
	 */
	int64 CountHeld(int64 Wcid) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") TArray<FAcUiInventoryItem> GetChildren(int64 ParentIid) const;
	/**
	 * #10294: the stack in the pack ContainerIid that Quantity of the owned stack SourceIid joins when it is put there
	 * (retail's ItemHolder::AttemptAutoMerge): the pack's first of the same kind with room for all of it, no item in a
	 * trade. 0 when none does; a stack that fits only in part joins none.
	 */
	int64 FindStackToJoin(int64 SourceIid, int64 ContainerIid, int32 Quantity) const;
	/** The owned item Iid is on your side of the open trade. */
	bool IsOfferedInTrade(int64 Iid) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetItemSlotCount(int64 ParentIid) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetContainerSlotCount(int64 ParentIid) const;
	int32 GetFirstFreeOrdinal(int64 ParentIid, bool bContainerSlot) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") TArray<FAcUiInventoryItem> GetEquippedItems() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") TArray<FAcUiInventoryItem> GetViewItems(
		EAcInventoryView View, int64 ContainerIid, EAcInventorySort Sort,
		EAcInventoryFilter Filter, const FString& Search) const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool SetFavorite(int64 Iid, bool bFavorite);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool SetProtected(int64 Iid, bool bProtected);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool SetManualSlot(int64 Iid, int32 Slot);
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetManualSlot(int64 Iid) const;
	/** My order, rearranged: the owned items Iids take slots 0, 1, 2, ... in turn (one change, one broadcast). */
	bool SetManualOrder(const TArray<int64>& Iids);
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool GetItemDetail(int64 Iid, FAcUiInventoryDetail& OutDetail) const;
	/** #8221: Iid's detail without a copy, or null. Points into the model: valid until its details next change. */
	const FAcUiInventoryDetail* FindItemDetail(int64 Iid) const { return DetailsByIid.Find(Iid); }
	/** #8221: rises whenever the details change (one taken, pruned or reset), for a reader that polls them. */
	uint64 GetDetailRevision() const { return DetailRevision; }
	/** ADR 0017 P9b1 diagnostic: how much of the detail channel actually reached the
	 *  model. Reported through the ADR 0011 mirror so "the UE reader ingests it" is an
	 *  assertion rather than something a human once watched happen. OutValueBits is the
	 *  union of every cached record's presence mask, so a slot map that silently stops
	 *  being populated shows up as a missing bit. */
	void GetDetailSummary(int32& OutCached, int32& OutKnown, int32& OutSpells,
		int32& OutValueBits, int32& OutTextChars) const;

	// ADR 0017 P9b2 comparison core (pure, unit-testable). The equipped items whose slot the
	// selected item could take -- multi-slot intrinsic via an int64 wield-mask AND -- sorted by
	// (Ordinal, Iid) so the widget lines and the summary's first-match delta iterate one order.
	TArray<FAcUiInventoryItem> GetEquippedOccupants(int64 SelectedIid) const;
	// The comparable-stat table. Model-side (not the widget TU) so GetComparisonSummary and the
	// widget's AppendComparisonLines share ONE presence + value definition.
	static const TArray<FAcComparableStatDesc>& GetComparableStatDescriptors();
	/**
	 * ADR 0046 P3-14c: whether enchantments raise or lower Stat on this item, with the client's own
	 * bit map (armor level and the eight protections; attack, melee defense, speed, damage, variance
	 * and damage modifier). Unknown when the bitfields were not read or Stat has no bit.
	 */
	static EAcStatEnchantment GetStatEnchantment(const FAcUiInventoryDetail& Detail, EAcComparableStat Stat);
	// True iff some bIsDelta descriptor's Present() holds on this record: the ONE definition of
	// "has comparable data", used by the widget's reachability gate and the summary parity gate.
	bool HasAnyDeltaStat(const FAcUiInventoryDetail& Detail) const;
	// Harness-facing summary, PARITY with the pane: 0/0/0 unless the selected has comparable data.
	// OutComparable = occupants sharing >=1 present delta stat; OutWeaponDamageDelta = selected -
	// first (Ordinal, Iid) occupant that shares WeaponDamage (0 if none).
	void GetComparisonSummary(int64 SelectedIid, int32& OutOccupants, int32& OutComparable,
		int32& OutWeaponDamageDelta) const;

	// ADR 0017 P9b2 appraisal-channel mutators (pure; the domain and the Automation Spec both
	// call these so the merge lives in ONE place). ApplyAppraisalToDetail owns the appraisal half
	// end-to-end (success merges each field behind its bHas* guard and OR-s the presence bit; a
	// failed appraisal routes to MarkAppraisalFailed) and recomputes the overall State.
	// MarkAppraisalFailed clears ONLY the appraisal channel (state, mask, appraisal numbers) --
	// never the v60 half, Text/TextState, or the overall State; its callers recompute after.
	static void ApplyAppraisalToDetail(FAcUiInventoryDetail& Detail, const FAcUiAppraisal& Appraisal);
	static void MarkAppraisalFailed(FAcUiInventoryDetail& Detail, int32 ErrorCode);
	// Overall data-availability State from BOTH channels: Known if any v60 data or appraisal Known;
	// else Failed if appraisal Failed; else a previously-set Stale is preserved; else Unknown.
	// In-flight is the domain's PendingDetailIid, never this being Pending.
	static void RecomputeOverallState(FAcUiInventoryDetail& Detail);
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory")
	TArray<FAcUiInventoryOperationResult> GetRecentOperationResults() const { return RecentResults; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool IsOperationPending() const { return PendingRequestId != 0; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int64 GetPendingRequestId() const { return PendingRequestId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int32 GetPendingAction() const { return PendingAction; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") int64 GetPendingSourceIid() const { return PendingSourceIid; }
	/** The pending request's target (whom a gift goes to, a move's destination), or 0. */
	int64 GetPendingTargetIid() const { return PendingTargetIid; }
	/**
	 * #2687: a request on Iid is in flight: the pending request's source item, or, during a vendor sell commit, an item
	 * on its sell lines. The one answer every item tile's pending fade reads (the Inventory's grid and paper doll, the
	 * loot window, the item shortcuts).
	 */
	bool IsItemRequestPending(int64 Iid) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") FAcUiExternalContainer GetExternalContainer() const { return ExternalContainer; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") TArray<FAcUiInventoryItem> GetExternalItems() const { return ExternalItems; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool FindExternalItem(int64 Iid, FAcUiInventoryItem& OutItem) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") TArray<FAcUiInventoryItem> GetExternalChildren(int64 ParentIid) const;
	/**
	 * #2325: Iid is an item in the open external container (a chest's, a corpse's), not its root. Its
	 * appraisal is kept beside the owned items' until that container's session ends.
	 */
	bool IsOpenExternalItem(int64 Iid) const;
	/** v144 (#3019): the open secure trade (UAcTradeDomain fills it); bOpen false while none is. */
	const FAcUiTrade& GetTrade() const { return Trade; }
	/**
	 * Iid is on either list of the open trade. A partner's item is in no pack the player can open, so it is
	 * appraised on hover and its appraisal is kept while it stays in the trade, as the open container's.
	 */
	bool IsTradeItem(int64 Iid) const;
	/** The open trade's entry for Iid, on either list. */
	bool FindTradeItem(int64 Iid, FAcUiInventoryItem& OutItem) const;
	/** The trade domain's latest read; broadcasts OnTradeChanged. */
	void ReplaceTrade(FAcUiTrade&& InTrade);
	FSimpleMulticastDelegate& OnTradeChanged() { return TradeChanged; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor") FAcUiVendor GetVendor() const { return Vendor; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor") TArray<FAcUiVendorItem> GetVendorItems() const { return VendorItems; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor") TArray<FAcUiVendorItem> GetVendorStock() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor") TArray<FAcUiVendorItem> GetRecentlySold() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor") TArray<FAcUiVendorItem> GetPlayerSellCandidates(
		bool bIncludeRejected = false, bool bIncludeProtectedOrFavorite = false) const;
	/**
	 * #2321: Iid is the open vendor's own goods (its stock, or what it bought back), not the player's.
	 * Its appraisal is kept beside the owned items' while it stays on the vendor's list; one that left
	 * the list mid-session stays until the next inventory snapshot shows whether the player bought it.
	 */
	bool FindVendorGoods(int64 Iid, FAcUiVendorItem& OutItem) const;
	/** Iid on the open vendor's lists: the player's items it would buy (bPlayerItem), else its goods. */
	bool FindVendorItem(int64 Iid, bool bPlayerItem, FAcUiVendorItem& OutItem) const;
	/** Quantity names part of one of the player's stacks; a vendor buys only whole items. */
	bool IsPartialVendorSell(int64 Iid, int64 Quantity) const;
	/**
	 * StageVendorItem(Iid, bSell) with its default quantity (a sale's whole stack) would stage the item:
	 * the same test, without staging (a drag's verdict over the Vendor).
	 */
	bool CanStageVendorItem(int64 Iid, bool bSell) const;
	/**
	 * #6726: retail's notice when the open vendor refuses the player's item Iid dropped for sale
	 * (DragItemAcceptable's texts, re/wire/ui-vendor.md "Refusals"); empty when it takes the item or does not list it.
	 */
	FString GetRetailSellRefusal(int64 Iid) const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") bool StageVendorItem(
		int64 Iid, bool bSell, int64 Quantity = 0);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") int32 StageVendorItems(
		const TArray<int64>& Iids, bool bSell);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") bool AdjustVendorStage(
		int64 Iid, bool bSell, int64 Quantity);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") bool UnstageVendorItem(
		int64 Iid, bool bSell);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") void ClearVendorStage();
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor")
	TArray<FAcUiVendorStageEntry> GetVendorStage() const { return VendorStage; }
	/**
	 * #2682: Iid is on the open vendor's sell list (retail's sell state): the one answer the Inventory's tiles,
	 * its item menu and the Vendor's sell prompt read.
	 */
	bool IsStagedForSale(int64 Iid) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor") int64 GetVendorBuyTotal() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor") int64 GetVendorSellTotal() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor") int64 GetVendorProjectedBalance() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor")
	TArray<FString> GetVendorConfirmationReasons() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory|Transfer")
	FAcUiInventoryTransferRequest MakeTransferRequest(
		EAcInventoryTransferAction Action, int64 SourceIid, int64 TargetIid,
		int32 Quantity) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory|Transfer")
	FAcUiInventoryTransferDecision EvaluateTransfer(
		const FAcUiInventoryTransferRequest& Request) const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory|Transfer")
	bool SubmitTransfer(const FAcUiInventoryTransferRequest& Request);

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Inventory")
	FOnAcInventoryChanged OnInventoryChanged;
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Inventory")
	FOnAcExternalContainerChanged OnExternalContainerChanged;
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Vendor")
	FOnAcVendorChanged OnVendorChanged;
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Inventory")
	FOnAcInventoryDetailChanged OnDetailChanged;
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Inventory")
	FOnAcInventoryOperationResult OnOperationResult;

	void ReplaceSnapshot(bool bInValid, bool bInComplete, uint32 InSnapshotFlags,
		uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint32 InPlayerIid, uint64 InGeneration,
		int32 InCurrentBurden, int32 InMaximumBurden, int32 InEncumbranceState,
		int32 InMainPackFreeSlots, int32 InContainerFreeSlots, int32 InItemCapacity,
		int32 InContainerCapacity, int32 InDirectCount, int32 InEquippedCount,
		int32 InRecursiveCount, TArray<FAcUiInventoryItem>&& InItems,
		uint32 InHeritageGroup = 0u, uint32 InAetheriaBitfield = 0u, uint32 InGender = 0u,
		uint32 InPlayerKillerStatus = 0u);
	void ResetSnapshot();
	void ReplaceExternalSnapshot(const FAcUiExternalContainer& InContainer,
		TArray<FAcUiInventoryItem>&& InItems);
	void ResetExternalSnapshot();
	void ReplaceVendorSnapshot(const FAcUiVendor& InVendor,
		TArray<FAcUiVendorItem>&& InItems,
		bool bAllowCorrelatedSuccessor = false, const struct FAcNativeVendorStageView* NativeStage = nullptr);
	void ResetVendorSnapshot();
	void AppendOperationResult(const FAcUiInventoryOperationResult& Result);
	/** ItemIids: the request's items besides its source (a vendor sell commit's sell lines), pending with it. */
	void MarkOperationSubmitted(uint64 RequestId, uint32 Action, uint32 SourceIid, TArray<int64> ItemIids = {},
		uint32 TargetIid = 0);
	void SetItemDetail(const FAcUiInventoryDetail& Detail);
	void SetActionOwner(UAcInventoryDomain* InOwner) { ActionOwner = InOwner; }

private:
	friend class UAcInventoryDomain;

	void UpdateBurden(int32 InWeight, int32 InCapacity, int32 InEncumbrance)
	{
		if (CurrentBurden != InWeight || MaximumBurden != InCapacity || EncumbranceState != InEncumbrance)
		{
			CurrentBurden = InWeight;
			MaximumBurden = InCapacity;
			EncumbranceState = InEncumbrance;
			OnInventoryChanged.Broadcast();
		}
	}

	// ADR 0017 P9b2: the descriptor for one StatId, or null. Used for the summary's WeaponDamage
	// delta so the raw field is never read outside the descriptor table.
	static const FAcComparableStatDesc* FindComparableStat(EAcComparableStat StatId);
	/**
	 * An appraisal of Iid is kept: the item is the player's, the open vendor's goods (#2321), or in the
	 * open external container (#2325).
	 */
	bool KeepsItemDetail(int64 Iid) const;
	/** Drop the appraisals no longer kept (KeepsItemDetail), except (v163) a portal's. */
	void PruneItemDetails();
	/**
	 * The vendor list entry StageVendorItem(Iid, bSell, Quantity) would stage and the quantity it would
	 * stage (OutStagedQuantity); null when it would stage nothing. The one test staging and
	 * CanStageVendorItem share.
	 */
	const FAcUiVendorItem* FindStageableVendorItem(int64 Iid, bool bSell, int64 Quantity,
		int64& OutStagedQuantity) const;
	bool StageVendorItemInternal(int64 Iid, bool bSell, int64 Quantity);
	void UpdateNativeVendorStage(const struct FAcNativeVendorStageView& Stage, bool bBroadcast);
	/**
	 * #2445: lay the server's own refusals (AC_UI_VENDOR_ITEM_REJECTED_*) over the sell candidates the
	 * bridge accepted, from the appraisals and the pack contents as they are now, and take a refused item
	 * off the sell list. Reversible: a pack emptied is accepted again. True when a candidate changed.
	 */
	bool ApplyServerSellRefusals();
	UPROPERTY(Transient) bool bValid = false;
	UPROPERTY(Transient) bool bComplete = false;
	UPROPERTY(Transient) int64 SnapshotFlags = 0;
	UPROPERTY(Transient) int64 BridgeEpoch = 0;
	UPROPERTY(Transient) int64 PlayerEpoch = 0;
	UPROPERTY(Transient) int64 PlayerIid = 0;
	UPROPERTY(Transient) int64 Generation = 0;
	// Bumped by local annotation edits only; see GetLocalRevision().
	uint64 LocalRevision = 0;
	uint64 SnapshotApplyCount = 0;
	UPROPERTY(Transient) int32 CurrentBurden = 0;
	UPROPERTY(Transient) int32 MaximumBurden = 0;
	UPROPERTY(Transient) int32 EncumbranceState = 0;
	UPROPERTY(Transient) int32 MainPackFreeSlots = 0;
	UPROPERTY(Transient) int32 ContainerFreeSlots = 0;
	UPROPERTY(Transient) int32 ItemCapacity = 0;
	UPROPERTY(Transient) int32 ContainerCapacity = 0;
	UPROPERTY(Transient) int32 DirectCount = 0;
	UPROPERTY(Transient) int32 EquippedCount = 0;
	UPROPERTY(Transient) int32 RecursiveCount = 0;
	UPROPERTY(Transient) bool bHeritageKnown = false;
	UPROPERTY(Transient) int32 HeritageGroup = 0;
	UPROPERTY(Transient) bool bAetheriaKnown = false;
	UPROPERTY(Transient) int32 AetheriaBitfield = 0;
	UPROPERTY(Transient) bool bGenderKnown = false;
	UPROPERTY(Transient) int32 Gender = 0;
	UPROPERTY(Transient) EAcPlayerKillerStatus PlayerKillerStatus = EAcPlayerKillerStatus::Unknown;
	UPROPERTY(Transient) TArray<FAcUiInventoryItem> Items;
	UPROPERTY(Transient) FAcUiExternalContainer ExternalContainer;
	UPROPERTY(Transient) TArray<FAcUiInventoryItem> ExternalItems;
	UPROPERTY(Transient) FAcUiVendor Vendor;
	UPROPERTY(Transient) TArray<FAcUiVendorItem> VendorItems;
	UPROPERTY(Transient) TArray<FAcUiVendorStageEntry> VendorStage;
	bool bUsesNativeVendorStage = false;
	FAcUiTrade Trade;
	FSimpleMulticastDelegate TradeChanged;
	UPROPERTY(Transient) TArray<FAcUiInventoryOperationResult> RecentResults;
	UPROPERTY(Transient) TMap<int64, FAcUiInventoryDetail> DetailsByIid;
	uint64 DetailRevision = 0;
	/**
	 * #2321: the vendor's goods that left its list during the session (a purchase may keep its iid),
	 * whose appraisals stay until the next inventory snapshot says whether the player owns them.
	 */
	TSet<int64> GoodsAwaitingOwnership;
	/**
	 * #2445: the iids that held items in the inventory tree, rebuilt from each complete snapshot and only
	 * added to by an incomplete one (which may leave a pack's contents out). ApplyServerSellRefusals.
	 */
	TSet<int64> HoldingIids;
	UPROPERTY(Transient) int64 PendingRequestId = 0;
	UPROPERTY(Transient) int32 PendingAction = 0;
	UPROPERTY(Transient) int64 PendingSourceIid = 0;
	int64 PendingTargetIid = 0;
	UPROPERTY(Transient) TArray<int64> PendingItemIids;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> ActionOwner;
	TMap<uint32, int32> IndexByIid;
	TMap<uint32, int32> ExternalIndexByIid;
	TSet<uint32> FavoriteIids;
	TSet<uint32> ProtectedIids;
	TMap<uint32, int32> ManualSlots;
};
