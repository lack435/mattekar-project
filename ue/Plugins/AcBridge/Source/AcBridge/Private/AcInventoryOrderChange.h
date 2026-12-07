#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"

struct FAcInventoryPosition
{
	uint32 ParentId = 0;
	uint32 SlotKind = 0;
	uint32 Ordinal = 0;

	bool IsSameList(const FAcInventoryPosition& Other) const
	{
		return ParentId == Other.ParentId && SlotKind == Other.SlotKind;
	}
};

struct FAcInventoryOrderChange
{
	uint32 ItemId = 0;
	// No destination for an item leaving the pack lists.
	TOptional<FAcInventoryPosition> Destination;
	// A full contents update clears both lists before recording their new entries.
	uint32 ContainerToClear = 0;
};
