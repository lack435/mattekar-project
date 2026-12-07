#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"

class IAcOriginalViewRetailWindow;
class UAcBridgeInput;
class UAcCraftingDomain;
class UAcTargetedUseDomain;
class UDragDropOperation;
class UWidget;

class FAcRetailSalvagePage final
{
public:
	void Reset();
	void Sync(IAcOriginalViewRetailWindow& Window, const UAcCraftingDomain& Crafting, int64 SelectedIid);
	void HandleButton(uint32 ElementId, UAcCraftingDomain& Crafting);
	void HandleSlotPressed(uint32 ListId, int32 Index, UAcBridgeInput* Input) const;
	/**
	 * #7127: a double-click takes the item back off the salvage list, as stock's does. Target mode keeps it (its pick),
	 * as the Remastered salvage window's slots do.
	 */
	void HandleSlotDoubleClicked(uint32 ListId, int32 Index, UAcCraftingDomain& Crafting,
		const UAcTargetedUseDomain* TargetedUse) const;
	int64 FindSlotIid(uint32 ListId, int32 Index) const;
	UDragDropOperation* BeginSlotDrag(UWidget& Surface, uint32 ListId, int32 Index, UAcCraftingDomain& Crafting) const;
	FText GetQuestion(const UAcCraftingDomain& Crafting) const;
	void Answer(bool bConfirmed, UAcCraftingDomain& Crafting);

private:
	void ClearQuestion();

	TArray<int64> SlotItems;
	TArray<int64> AskedItems;
	int64 AskedSession = 0;
	FText Question;
};
