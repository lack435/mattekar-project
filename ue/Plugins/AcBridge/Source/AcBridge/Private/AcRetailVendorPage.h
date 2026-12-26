#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"

class IAcOriginalViewRetailWindow;
class UAcBridgeInput;
class UAcInventoryDomain;
class UAcUiInventoryModel;
class UDragDropOperation;
class UWidget;

/**
 * #5403: retail's vendor page (gmVendorUI) on the environment panel (re/wire/ui-vendor.md), drawn from the open vendor
 * session the inventory holds: the Items, Buying and Selling tabs, the type menu's choice, the goods, the buy and sell
 * lists with their totals and purse, and the buttons' ghosting. Its buttons act through the inventory's vendor staging
 * and commit as retail's do. UAcRetailEnvPanelDomain owns it.
 */
class FAcRetailVendorPage final
{
public:
	enum class ETab : uint8
	{
		Items,
		Buying,
		Selling,
	};

	/** Fills the page from the session; a new vendor opens on Items with the first type. */
	void Sync(IAcOriginalViewRetailWindow& Window, const UAcUiInventoryModel& Model,
		const UAcInventoryDomain& Inventory, int64 SelectedIid);
	/** Forgets the session shown (the page hides). */
	void Reset();

	void HandleButton(uint32 ElementId, UAcInventoryDomain& Inventory);
	/** A press on no button or slot opens or dismisses the type menu. */
	void HandlePress(const IAcOriginalViewRetailWindow& Window, const FIntPoint& Pixel);
	void HandleSlotPressed(uint32 ListId, int32 Index, UAcBridgeInput* Input);
	int64 FindSlotIid(uint32 ListId, int32 Index) const;
	void HandleSlotDoubleClicked(uint32 ListId, int32 Index, UAcInventoryDomain& Inventory);
	UDragDropOperation* BeginSellDrag(UWidget& Surface, int32 Index, UAcInventoryDomain& Inventory) const;
	/** The type menu's pop-up chose the entry at Index. */
	void ChooseType(int32 Index);
	/** A drag over the page opens Selling (UpdateDragOver). */
	void ShowSellingForDrag();
	/** An item dropped on the vendor in the world opens it on Selling (SHOP_MODE_SELL), not on Items. */
	void OpenOnSelling();
	/** Close asked with something on a list: "You have not completed all transactions..." waits for an answer. */
	bool IsCloseAsked() const { return bCloseAsked; }
	/** The question's answer: Yes closes the vendor, No keeps it. */
	void AnswerClose(bool bLeave, UAcInventoryDomain& Inventory);
	/**
	 * The good to select now, once: the first of the goods list after a new vendor or a type choice
	 * (UpdateItemsList's select-first); 0 for none.
	 */
	int64 TakePendingSelection();

	/** The type menu's pop-up is open, with these entries, the chosen one at GetTypeIndex. */
	bool IsMenuOpen() const { return bMenuOpen; }
	void CloseMenu() { bMenuOpen = false; }
	const TArray<FString>& GetTypeNames() const { return TypeNames; }
	int32 GetTypeIndex() const { return TypeIndex; }

private:
	/** The selection, when it is in that list. */
	bool IsSelectedIn(uint32 ListId) const;
	void BuyNow(int64 Iid, UAcInventoryDomain& Inventory) const;

	ETab Tab = ETab::Items;
	bool bOpenOnSelling = false;
	/** The vendor the page shows; another one opens on Items. */
	int64 ShownVendor = 0;
	int64 ShownVendorSession = 0;
	int32 TypeIndex = 0;
	bool bMenuOpen = false;
	bool bSelectFirst = false;
	bool bCloseAsked = false;
	int64 PendingSelection = 0;
	TArray<FString> TypeNames;
	int64 Selected = 0;
	/** The items each list's slots hold, in slot order. */
	TMap<uint32, TArray<int64>> SlotItems;
	/** Each good's current toolbar split, bounded by its remaining display stack. */
	TMap<int64, int64> PurchaseQuantities;
	/** The staged lines as last shown: buys and sells. */
	TArray<int64> BuyLines;
	/** Each buy line's quantity as last shown. */
	TMap<int64, int64> BuyQuantities;
	TArray<int64> SellLines;
};
