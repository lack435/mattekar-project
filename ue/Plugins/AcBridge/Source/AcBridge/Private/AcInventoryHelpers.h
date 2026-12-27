#pragma once

#include "AcTextStyle.h"
#include "AcUiInventoryModel.h"
#include "CoreMinimal.h"
#include "Kit/AcUiItemSlot.h"
#include "Templates/Function.h"

class UAcCursorLeasedDragOperation;
class UAcInventoryDomain;
struct FAcInventoryNodeState;
class UDragDropOperation;
class UImage;
class UMaterialInstanceDynamic;
class UTextBlock;
class UTexture2D;
class UWidget;
class UWidgetTree;
class UWorld;

namespace AcInventoryHelpers
{
	/** The bridge's structural item records as the UI's items (the inventory's, the open container's, a trade's). */
	TArray<FAcUiInventoryItem> CopyUiInventoryItems(const TArray<FAcInventoryNodeState>& Nodes);
	/** The player IID with the backpack artwork used by the inventory pack column and self shortcut. */
	FAcUiInventoryItem MakeMainPackItem(const UAcUiInventoryModel& Model);
	/** The single item or main-pack alias a drag offers to an item shortcut. */
	uint32 ShortcutDropObject(const UDragDropOperation* Operation);
	/** Retail's pickup sound for an item lifted into a drag (an item slot's, the paper doll figure's). */
	void PlayPickupCue(UWorld* World);
	/**
	 * Leases the drag cursor to Operation (an owned or loot item's drag) for as long as it runs, as LeaseFamily
	 * ("inventory_drag"); nothing when the world has no cursor subsystem.
	 */
	void LeaseDragCursor(UWorld* World, UAcCursorLeasedDragOperation& Operation, FName LeaseFamily);
	FString InventoryOperationErrorText(int32 Error);
	/**
	 * The actions whose results the Inventory window's footer reports (equip, stow, move, combine, split,
	 * give, drop, and a drop on a paper-doll slot). Using an item (USE, USE_SOURCE_ON_TARGET) says its
	 * result centre-screen instead (F6b; ADR 0046 s4). The loot window, the vendor and crafting report
	 * their own; the game's own notices (no request, no action) are no one's.
	 */
	bool IsInventoryWindowAction(int32 Action);
	/** The footer's line for a refused Inventory action ("Couldn't drop that: ..."); empty for any other action. */
	FText InventoryRefusalText(int32 Action, int32 Error);
	/**
	 * The worn armour or clothing that keeps Iid (a piece of armour or clothing) off: the first other
	 * worn item on one of its locations, as retail's refusal names it. Empty for a weapon or jewellery
	 * (their refusals have other causes) or when nothing of the kind is worn.
	 */
	FString EquipBlockerName(const UAcUiInventoryModel& Model, int64 Iid);
	/**
	 * A gift an NPC only looked at (#9801): the server hands the item back as a refusal with a code of its own, and
	 * says in chat "You allow ... to examine your ...". Nothing failed, so the window says nothing.
	 */
	bool IsGiftExamined(const FAcUiInventoryOperationResult& Result);

	/**
	 * The footer's line for Result, one of the window's refused requests: an equip the server refused
	 * for heritage reads as retail's own sentence (its InventoryServerSaveFailed code in NativeError,
	 * 0x585 / 0x586, #1896); a gift to another player
	 * (bTargetIsPlayer) refused with no code hints at their burden (#9757); a drop on a paper-doll slot the game refused names what is in the way
	 * ("Couldn't equip that: remove your ... first."); anything else reads as InventoryRefusalText.
	 */
	FText InventoryResultRefusalText(const UAcUiInventoryModel& Model, const FAcUiInventoryOperationResult& Result,
		bool bTargetIsPlayer = false);
	/**
	 * The footer's line for a refused use of SourceName on a target (USE_SOURCE_ON_TARGET), in plain words:
	 * the client's own refusal is "Those don't combine." ("You can't use the ... on yourself." on the player);
	 * the server's refusal reads by its WeenieError code (Result.NativeError): a healing kit on someone at full
	 * health "You're already at full health." / "{TargetName} is already at full health.", an incomplete
	 * salvage bag "That salvage isn't a full bag yet.", no code "That had no effect.". Any other failure reads
	 * as InventoryRefusalText. TargetName may be empty (never shown as an id).
	 */
	FText TargetedUseRefusalText(const FAcUiInventoryOperationResult& Result, const FString& SourceName,
		const FString& TargetName, bool bTargetIsPlayer, bool bIncompleteSalvageSource);
	/**
	 * Retail's units meter on an item's slot (UIElement_UIItem::UpdateStructureDisplay): a salvage bag's
	 * units, a kit's uses left, as a fraction of its maximum; below 0 (no meter) when the item has none or
	 * is full.
	 */
	float StructureRatio(const FAcUiInventoryItem& Item);
	UTextBlock* MakeInventoryText(UWidgetTree* Tree, FName Name, const FText& Text,
		int32 Size = 11, const FLinearColor& Color = AcTextStyle::Text(),
		AcTextStyle::EAcTextRole Role = AcTextStyle::EAcTextRole::Body);
	/**
	 * A settings button's glyph, three slider marks (the Inventory's and Crafting's header button): a
	 * hit-test-invisible box named <NamePrefix>SettingsGlyph, for a kit Icon-role button's content.
	 */
	UWidget* MakeSettingsGlyph(UWidgetTree& Tree, const FString& NamePrefix);
	/**
	 * A read-only item's plain tooltip (one the Inventory shows but cannot act on); owned items and the
	 * loot window's (#2325) use the rich one.
	 */
	FString ItemTooltip(const FAcUiInventoryItem& Item, bool bReadOnly = false);
	/** How a loot window's item is taken, last in its rich tooltip (#2325). */
	FText LootSlotActionHint();

	/**
	 * One place on the paper doll (ADR 0017 s12; retail's gmPaperDollUI slots): its name for tooling
	 * (InventoryDoll<Name>), its name for the player, the worn locations it shows (a multi-region item
	 * shows in every place it covers), the location a drop on it asks for, its 36 cell in the band where
	 * retail's paper doll puts it (the head at the top, the feet at the bottom, jewellery down the sides),
	 * and the slot-type underlay an empty place shows (retail's art, from the player's DATs).
	 */
	struct FDollSlot
	{
		const TCHAR* Name = TEXT("");
		FText Label;
		uint32 Shows = 0;
		uint32 Location = 0;
		/** The cell's top-left in the band, in layout units (each cell is 36 square). */
		FIntPoint Cell = FIntPoint(0, 0);
		/** The underlay's DID (a 0x06 icon): what the empty place shows. */
		uint32 UnderlayDid = 0;
		/** The AetheriaBitfield bit that opens it (a sigil slot); 0: always open. */
		uint32 AetheriaBit = 0;
		/** Armour or clothing: a Gear Knight wears only core-plated pieces here (the server's rule). */
		bool bCorePlated = false;
	};
	/**
	 * The doll's 24 places; together they show every worn location. The order is their identity (a doll
	 * slot's payload carries its index), not their layout.
	 */
	const TArray<FDollSlot>& DollSlots();
	/** The band's content size: every place's cell fits inside it. */
	FIntPoint DollBandSize();
	/** Tooling's doll place target "slot=<location>" (decimal or 0x hex, the whole value): the location, else 0. */
	int64 ParseDollTarget(const FString& Target);
	/** The name of the first doll place that shows Locations ("Chest"); empty when none. */
	FText EquipmentSlotLabel(int64 Locations);

	/**
	 * Retail's drag verdict art, drawn on the slot under a drag (the item slot layout, DAT 0x21000037:
	 * ItemSlot_GenericContainerDragOver's Accept, DropIn and Reject states): Accept the green ring
	 * (0x060011F9), Into the green drop-in arrow (0x060011F7), Reject the red slash (0x060011F8); 0 for any
	 * other verdict, which keeps the kit's own marks. bShortcut is an item shortcut slot's
	 * (ItemSlot_GenericShortcutDragOver): its Accept is the green plus (0x060011FA); Reject is the same slash.
	 */
	uint32 DropVerdictArtDid(EAcUiItemSlotDrop Verdict, bool bShortcut = false);
	/**
	 * #2682: retail's sell-state overlay, drawn over an item on the vendor's sell list (the item slot layout,
	 * DAT 0x21000037: ItemSlot_Icon_SellState, a green corner wedge with a box glyph).
	 */
	inline constexpr uint32 SellStateArtDid = 0x060012D9u;
	/**
	 * Show a drag's Verdict on Mark, an image laid over a drop target that is not a kit item slot (the
	 * Vendor's trade area, an item shortcut): Art (retail's, ResolveDropVerdictArt) when it is there, else
	 * the kit's ring in the verdict's tone. Accept and Reject show; any other verdict collapses it.
	 */
	void ApplyDropVerdictMark(UImage& Mark, EAcUiItemSlotDrop Verdict, UTexture2D* Art);

	/** How far each item behind a drag picture's front one sits further up-left: 40% of its art's size. */
	inline int32 DragPictureStep(int32 ArtSize)
	{
		return FMath::RoundToInt(static_cast<float>(ArtSize) * 0.4f);
	}

	/**
	 * How far the pointer's hotspot sits inside a drag picture's front art, from its bottom-right: 25% of the
	 * art's size, so the cursor's tip is 75% across and 75% down the icon (review S6, 2026-09-30).
	 */
	inline int32 DragPicturePointerInset(int32 ArtSize)
	{
		return FMath::RoundToInt(static_cast<float>(ArtSize) * 0.25f);
	}

	/** A drag's picture (MakeDragPicture) and the parts of it a running drag changes. */
	struct FDragPicture
	{
		UWidget* Root = nullptr;
		UTexture2D* RetailIcon = nullptr;
		/** The first item's art, in front (a drag may show its verdict on it). */
		UAcUiItemSlot* Front = nullptr;
		/** A several-item drag's extra art and its "xN" badge: hidden over the world, where one item goes. */
		TArray<UWidget*> MultiOnly;
		/** The operation's Offset (a fraction of the picture's size) that puts the hotspot the inset into the front art. */
		FVector2D PointerOffset{FVector2D::ZeroVector};
	};

	/**
	 * Original View produces the DAT icon for the retail host. The Remastered decorator uses Items' art at
	 * IconSize layout units (the tile it was picked up from, at least 32), with no backdrop or magical effect;
	 * the first item is in front with
	 * its stack count, up to two more behind it DragPictureStep apart up and to the left, and an "xN" badge
	 * when Carried is more than one. No caption: the target slot's mark says where a drop goes. The front
	 * art's bottom-right is the picture's, with no padding.
	 */
	FDragPicture MakeDragPicture(UObject& Outer, TConstArrayView<FAcUiInventoryItem> Items, int32 Carried,
		TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> Resolve, int32 IconSize);
	/**
	 * Operation shows Picture with the pointer's hotspot DragPicturePointerInset up-left of its front art's
	 * bottom-right: the art sits mostly up-left of the pointer, the tip 75% into it.
	 */
	void AttachDragPicture(UDragDropOperation& Operation, const FDragPicture& Picture);

	/** The item menu's Inspect entry, which an owned item's tooltip names too (one localisation key). */
	FText InspectLabel();
	/** The damage types in an appraisal's damage-type mask, named ("Slashing and fire"); empty when none. */
	FText DamageTypeLabel(int64 DamageTypeMask);
	/** The same damage types one word each, in the game's order and lower case ("slashing", "fire"). */
	TArray<FText> DamageTypeNames(int64 DamageTypeMask);
	uint32 ItemTypeBackdropDid(int64 ItemType);
	uint32 UiEffectDid(int64 UiEffects);
	/**
	 * An item's art for a kit item slot (UAcUiItemSlot), in retail's layers: its item type's backdrop,
	 * its magical effect (flat: a slot that traces it round the base art sets EffectMaterial itself),
	 * its underlay, base and overlay, each resolved by Resolve (its DID, and whether it must be there);
	 * bMissingBase when the base art does not resolve, and bLoadingBase too while Loader (the domain Resolve
	 * asks) says it may still land.
	 */
	FAcUiItemArt ItemArt(const FAcUiInventoryItem& Item, TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> Resolve,
		const UAcInventoryDomain* Loader = nullptr);
	/** A drag picture's art for Item (MakeDragPicture): retail's drag icon is the icon and its overlays alone. */
	FAcUiItemArt DragPictureArt(const FAcUiInventoryItem& Item, TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> Resolve,
		const UAcInventoryDomain* Loader = nullptr);
	/**
	 * #3504: a world object's drag picture art: DragPictureArt, or its item type's tile (retail's backdrop) alone
	 * when the bridge named no icon with it.
	 */
	FAcUiItemArt WorldObjectDragArt(const FAcUiInventoryItem& Object,
		TFunctionRef<UTexture2D*(int64 Did, bool bRequired)> Resolve, const UAcInventoryDomain* Loader = nullptr);
	/**
	 * ADR 0027 P3: trace Art's magical effect round its base art (the rim material, M_ItemEffectRim),
	 * as retail composites the effect through the base art's outline, instead of a flat layer. InOutRim
	 * is the caller's instance of the rim (made in Outer on first use, then reused). Nothing changes
	 * without an effect and a base, or when the material is not there (the flat effect shows).
	 */
	void ApplyEffectRim(FAcUiItemArt& Art, UObject& Outer, TObjectPtr<UMaterialInstanceDynamic>& InOutRim);
	/** The rim material (M_ItemEffectRim; BaseArt, EffectColor), loaded once; null when it is not there. */
	UMaterialInterface* EffectRimMaterial();

	/** The Pyreal's WCID: what every sale pays, at any vendor. */
	inline constexpr int64 PyrealWcid = 273;
	/**
	 * What a vendor's money is called, lower case after Amount of it: "pyreal" or "pyreals" by Amount for
	 * pyreals (a sale's payment anywhere, bPyreals), else the currency the vendor names, as the server
	 * sends it (#1992).
	 */
	FText VendorCurrencyUnit(const FAcUiVendor& Vendor, bool bPyreals, int64 Amount);
	/**
	 * The question a vendor commit asks before it goes (UAcUiInventoryModel::GetVendorConfirmationReasons
	 * says whether it asks): at most two sentences, the sale first ("Sell your equipped Iron Shashqa?",
	 * "Sell Mana Stone? It's protected.", "Sell 3 items you're wearing or marked favorite or protected?"),
	 * then the payment ("Pay this vendor in Trade Notes (3)?", "Spend 300,000 pyreals on your buy list?").
	 */
	FText VendorConfirmationQuestion(const FAcUiVendor& Vendor, TConstArrayView<FAcUiVendorStageEntry> Stage,
		int64 BuyTotal);
	/** The commit gives something up the player marked or wears: its confirmation is Destructive. */
	bool VendorSaleGivesUpMarked(TConstArrayView<FAcUiVendorStageEntry> Stage);
	/**
	 * What went wrong with a vendor commit's step, for the player (no codes): State and Error are the
	 * step's result (AC_INVENTORY_OPERATION_*, AC_INVENTORY_ERROR_*); bSellStep says which step it was,
	 * bSaleDone that the sale before a purchase went through. A refused sale names Refused, the lines
	 * the vendor would not buy: "The vendor won't buy your Arrow. Nothing was sold."
	 */
	FText VendorRefusalText(int32 State, int32 Error, bool bSellStep, bool bSaleDone,
		TConstArrayView<FAcUiVendorStageEntry> Refused);
	/**
	 * What a vendor commit's step did, as one sentence for the whole list: "Sold the Dagger for 40
	 * pyreals." for one item, "Sold 12 items for 3,420 pyreals." for several (a purchase: "Bought ...",
	 * in the vendor's currency). Never names just the first of several.
	 */
	FText VendorTradeSummary(const FAcUiVendor& Vendor, TConstArrayView<FAcUiVendorStageEntry> Lines, bool bSell);
	/**
	 * A sale the server only partly took, naming Unsold: "Sold 9 of 10 items for 2,800 pyreals. The vendor
	 * won't buy: Arrow." ("Arrow and 2 more" past two names).
	 */
	FText VendorPartialSaleText(int32 Sold, int32 Staged, int64 Amount, TConstArrayView<FAcUiVendorStageEntry> Unsold);
}
