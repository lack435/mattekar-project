#pragma once

#include "AcUiInventoryModel.h"
#include "ac_bridge_protocol.h"

// ADR 0040 (F3): whether an owned item's Use enters target mode, in retail's order
// (ItemHolder_UseObject after ItemHolder_DetermineUseResult, acclient Items.cpp): a container opens,
// an unworn wieldable is wielded, a tinkering tool (the UST) opens salvaging; only then does an item
// whose useability has targeted bits (ItemUses_IsUseable_Targeted: the high 16 bits) enter target mode.
// Advisory: the bridge's compatibility check still decides, and a miss only sends a plain Use.

namespace AcTargetedUse
{
	/** ITEM_TYPE's tinkering tool (the UST): retail opens salvaging for it (use result 6). */
	inline constexpr int64 TinkeringToolType = 0x20000000;
	/** ITEM_TYPE's salvage bag (TYPE_TINKERING_MATERIAL). */
	inline constexpr int64 SalvageBagType = 0x40000000;

	/**
	 * A salvage bag short of its full units: the server refuses every recipe it takes part in ("The
	 * material is not complete!"). Retail still lets it pick a target; Mattekar refuses it before target
	 * mode (F3b, a deliberate improvement).
	 */
	inline bool IsIncompleteSalvage(const FAcUiInventoryItem& Item)
	{
		return (Item.ItemType & SalvageBagType) != 0 && Item.MaxStructure > 0 && Item.Structure < Item.MaxStructure;
	}

	inline bool NeedsTarget(const FAcUiInventoryItem& Item)
	{
		if (Item.bContainerSlot || Item.ItemCapacity != 0 || Item.ContainerCapacity != 0)
		{
			return false;
		}
		if (!Item.bWielded && Item.ValidWieldLocations != 0)
		{
			return false;
		}
		if ((Item.ItemType & TinkeringToolType) != 0)
		{
			return false;
		}
		// Useability is the client's unsigned ITEM_USEABLE held in an int32: shift it unsigned.
		return (static_cast<uint32>(Item.Useability) >> 16) != 0u;
	}

	/**
	 * Retail's target-mode cursor (ClientUISystem::UpdateCursorState, mode 3): TargetNone with nothing
	 * under the pointer, TargetUnavailable over a target the client says the source will not take
	 * (QueryResult, an AcTargetQueryResult), else TargetCompatible -- also while the answer is pending
	 * or the question could not be asked (#1946).
	 */
	inline uint32 TargetCursorRole(bool bHasTarget, uint32 QueryResult)
	{
		if (!bHasTarget)
		{
			return AC_CURSOR_ROLE_TARGET_NONE;
		}
		return QueryResult == AC_TARGET_QUERY_INCOMPATIBLE ? AC_CURSOR_ROLE_TARGET_UNAVAILABLE
			: AC_CURSOR_ROLE_TARGET_COMPATIBLE;
	}
}
