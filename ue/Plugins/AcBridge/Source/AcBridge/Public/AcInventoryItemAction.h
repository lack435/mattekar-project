#pragma once

#include "CoreMinimal.h"

/** An owned item's action, as the Inventory's item menu offers it (UAcInventoryWidget::ExecuteItemAction). */
enum class EAcInventoryItemAction : uint8
{
	Details,
	Use,
	EquipStow,
	Move,
	Split,
	Merge,
	Give,
	Drop,
	DropQuantity,
	Favorite,
	Protected,
	/** #4010: write or change the item's inscription (offered only for an item that takes one). */
	Inscribe,
};
