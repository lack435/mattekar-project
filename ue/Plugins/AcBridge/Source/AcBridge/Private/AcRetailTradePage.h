#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"

class IAcOriginalViewRetailWindow;
class UAcBridgeInput;
class UAcInventoryDomain;
class UAcTradeDomain;
class UAcUiInventoryModel;

/**
 * #5403: retail's secure trade page (gmSecureTradeUI) on the environment panel (re/wire/ui-trade.md), drawn from the
 * open trade the trade domain holds: the partner's name, both item strips with their "Total Items: N", the partner's
 * acceptance indicator and the Trade button (on while you accept, ghosted while both lists are empty). Its buttons and
 * a drop on your strip act through UAcTradeDomain as retail's do. UAcRetailEnvPanelDomain owns it.
 */
class FAcRetailTradePage final
{
public:
	void Sync(IAcOriginalViewRetailWindow& Window, const UAcUiInventoryModel& Model,
		const UAcInventoryDomain& Inventory, int64 SelectedIid);
	void Reset();

	void HandleButton(uint32 ElementId, UAcTradeDomain& Trade) const;
	void HandleSlotPressed(uint32 ListId, int32 Index, UAcBridgeInput* Input) const;
	int64 FindSlotIid(uint32 ListId, int32 Index) const;
	/** Whether a drop at Pixel lands on your strip, the only place retail takes one. */
	bool IsOnSelfList(const IAcOriginalViewRetailWindow& Window, const FIntPoint& Pixel) const;

private:
	/** Your acceptance as last shown: the Trade button's click takes it back or gives it. */
	bool bAccepted = false;
	/** The items each strip's slots hold, in slot order. */
	TMap<uint32, TArray<int64>> SlotItems;
};
