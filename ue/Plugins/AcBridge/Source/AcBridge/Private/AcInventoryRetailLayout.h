#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

struct FAcItemCooldownsState;
struct FAcOriginalViewItemSlot;
struct FAcUiInventoryItem;

/** Element ids of retail's Inventory window (layout 0x21000023; re/wire/ui-items.md) that Mattekar fills. */
namespace AcInventoryRetail
{
	inline constexpr uint32 LayoutId = 0x21000023u;
	inline constexpr uint32 RootKey = 0x100001CCu;
	inline constexpr uint32 TitleText = 0x100001D3u;
	inline constexpr uint32 CloseButton = 0x100001D2u;
	inline constexpr uint32 ContentsText = 0x100001C5u;
	inline constexpr uint32 BurdenText = 0x100001D8u;
	inline constexpr uint32 BurdenMeter = 0x100001D9u;
	inline constexpr uint32 GridList = 0x100001C6u;
	inline constexpr uint32 MainPackList = 0x100001C9u;
	inline constexpr uint32 SidePackList = 0x100001CAu;
	/** The paper doll's Slots toggle: its armour places instead of its figure. */
	inline constexpr uint32 SlotsButton = 0x100005BEu;
	/** The paper doll's figure (a 3D viewport) and the button over it that takes its clicks and drops. */
	inline constexpr uint32 DollViewport = 0x100001D5u;
	inline constexpr uint32 DollButton = 0x100001D6u;
	inline constexpr uint32 DollDragMark = 0x1000046Du;

	enum class EDollDropAction : uint8
	{
		Wear,
		Wield,
		Activate,
	};
	/** One of the paper doll's single-slot lists (gmPaperDollUI) and the native doll place it shows. */
	struct FDollList
	{
		uint32 ListId = 0;
		/** The place's tooling name in AcInventoryHelpers::DollSlots. */
		const TCHAR* Place = TEXT("");
		const TCHAR* DropItems = TEXT("");
		EDollDropAction DropAction = EDollDropAction::Wear;
		/** One of the armour places, shown only while the Slots toggle is on. */
		bool bArmour = false;
		bool bSingleDrop = false;
	};
	TConstArrayView<FDollList> DollLists();
	/** The DollSlots index a doll list shows, or INDEX_NONE for any other element. */
	int32 FindDollIndex(uint32 ListId);
	/** A paper-doll place describes what can be put there, or how to remove its equipped item. */
	FString MakeDollTooltip(const FDollList& List, const FAcUiInventoryItem* Item);
	/**
	 * An item's retail item-list slot: its icon layers, item type, effects and structure, ringed when selected, its
	 * tooltip (MakeItemTooltip) with the stack's plural name where it is known, and its cooldown overlay
	 * (GetCooldownStage) where Cooldowns is given.
	 */
	FAcOriginalViewItemSlot MakeItemSlot(const FAcUiInventoryItem& Item, int64 SelectedIid,
		const FString& PluralName = FString(), const FAcItemCooldownsState* Cooldowns = nullptr);
	/**
	 * The cooldown overlay stage of an item of group CooldownId (UIElement_UIItem::UpdateCooldownDisplay,
	 * re/wire/ui-item-cooldowns.md): truncated remaining / duration x 10 + 1 while the group runs, else 0.
	 */
	int32 GetCooldownStage(const FAcItemCooldownsState& Cooldowns, int64 CooldownId);
	/**
	 * An item slot's tooltip (UIElement_UIItem::UpdateTooltip; re/wire/ui-tooltips.md): "%d %s" of the stack size and its
	 * plural name for a stack of more than one (the name where the plural is not known), else the name.
	 */
	FString MakeItemTooltip(const FString& Name, int64 StackSize, const FString& PluralName);
}
