#pragma once

#include "Components/MeshComponent.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"

namespace AcRemasterSourceMaterials
{
	/** True when Candidate is Expected or a material instance (such as a weather MID)
	 *  descending from Expected through its Parent chain (#10578, #10588). */
	inline bool MatchesInstalledMaterial(const UMaterialInterface* Candidate, const UMaterialInterface* Expected)
	{
		if (!Candidate || !Expected)
		{
			return false;
		}
		const UMaterialInterface* Current = Candidate;
		for (int32 Depth = 0; Current && Depth < 16; ++Depth)
		{
			if (Current == Expected)
			{
				return true;
			}
			const UMaterialInstance* Instance = Cast<UMaterialInstance>(Current);
			Current = Instance ? Instance->Parent.Get() : nullptr;
		}
		return false;
	}

	/** Source identity and required bones select a remaster. Material slots are an assembler detail:
	 *  a shared surface can become one slot per part, so whole-source treatments visit every slot. */
	template <typename VisitorType>
	void Visit(UMeshComponent& Source, VisitorType&& Visitor)
	{
		const int32 SlotCount = Source.GetNumMaterials();
		for (int32 Slot = 0; Slot < SlotCount; ++Slot)
		{
			Visitor(Slot);
		}
	}

	/** Every slot carrying one source surface. A native rig gives each part its own copy of a shared
	 *  textured surface, all with the same name, so a name lookup alone finds only the first part's
	 *  (one leaf of a double door). */
	template <typename VisitorType>
	void VisitNamed(const UMeshComponent& Source, FName SlotName, VisitorType&& Visitor)
	{
		const TArray<FName> SlotNames = Source.GetMaterialSlotNames();
		for (int32 Slot = 0; Slot < SlotNames.Num(); ++Slot)
		{
			if (SlotNames[Slot] == SlotName)
			{
				Visitor(Slot);
			}
		}
	}
}
