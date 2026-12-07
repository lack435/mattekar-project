#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"
#include "Math/IntPoint.h"

class IAcOriginalViewRetailWindow;
class UAcBridgeInput;
class UAcHousingDomain;
class UDragDropOperation;
class UWidget;

class FAcRetailSlumlordPage final
{
public:
	void Reset();
	void Sync(IAcOriginalViewRetailWindow& Window, const UAcHousingDomain& Housing, int64 SelectedIid);
	void HandleButton(uint32 ElementId, UAcHousingDomain& Housing);
	void HandleSlotPressed(uint32 ListId, int32 Index, UAcBridgeInput* Input) const;
	int64 FindSlotIid(uint32 ListId, int32 Index) const;
	UDragDropOperation* BeginSlotDrag(UWidget& Surface, uint32 ListId, int32 Index, UAcHousingDomain& Housing) const;
	bool IsOnEligibleList(const IAcOriginalViewRetailWindow& Window, const UAcHousingDomain& Housing,
		const FIntPoint& Pixel) const;
	FText GetQuestion(const UAcHousingDomain& Housing) const;
	void Answer(bool bConfirmed, UAcHousingDomain& Housing);

private:
	void ClearQuestion();

	int64 ShownMarker = 0;
	bool bMaintenance = false;
	TArray<int64> SlotItems;
	uint32 ShownList = 0;
	TArray<int64> AskedItems;
	int64 AskedProfile = 0;
	FText Question;
};
