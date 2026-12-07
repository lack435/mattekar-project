#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "ac_bridge_protocol.h"

namespace AcChestFinish
{
	/** The Forbidden Chest's own Setup, on copies of the chest's parts. */
	inline constexpr uint32 ForbiddenChestSetup = 0x0200109D;

	/** Authored finishes selected by Setup, server class and retail texture remaps. */
	FName Find(const AcObject& Object, const AcBridgeFrame& Frame, FName Previous = NAME_None);
	/** Resolve Setup-specific art on the first pass, even before a recolour frame arrives. */
	FName Reconcile(const AcObject& Object, const AcBridgeFrame* Frame, bool bRecolored, FName Previous);
	/** Mesh in the native body or lid frame for this finish. */
	FString MeshPath(FName Finish, bool bLid);
	/** Whether a finish draws the stained oak (the stained pieces' planks, the Forbidden Chest's lining), which
	 *  reserves custom primitive data 18 to tell its lid from its body in the hinge frame. */
	bool HasStainedSlots(FName Finish);
	/** The materials a finish swaps into its pieces' slots, by slot name; empty when the pieces draw as authored. */
	TArray<TPair<FName, FString>> SlotMaterials(FName Finish);
}
