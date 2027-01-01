#include "AcAuthoredPropComponent.h"

#include "AcAuthoredPropPolicy.h"
#include "AcContainedWaterComponent.h"
#include "AcContainedWaterProfiles.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"

// The water each vessel role holds: one surface, or one per tier of a tiered fountain.
static TArray<AcContainedWater::FVessel, TInlineAllocator<2>> VesselsOf(AcAuthoredProp::ERole Role)
{
	switch (Role)
	{
	case AcAuthoredProp::ERole::OpenWell: return {AcContainedWater::OpenWell()};
	case AcAuthoredProp::ERole::WallFountain: return {AcContainedWater::WallFountain()};
	case AcAuthoredProp::ERole::TownFountain: return {AcContainedWater::TownFountain()};
	case AcAuthoredProp::ERole::FountainBasin: return {AcContainedWater::FountainBasin()};
	case AcAuthoredProp::ERole::GardenFountain:
		return {AcContainedWater::GardenFountainBasin(), AcContainedWater::GardenFountainBowl()};
	case AcAuthoredProp::ERole::ViamontianFountain: return {AcContainedWater::ViamontianFountain()};
	case AcAuthoredProp::ERole::EmpyreanSquareFountain: return {AcContainedWater::EmpyreanSquareFountain()};
	case AcAuthoredProp::ERole::EmpyreanSquareBasin: return {AcContainedWater::EmpyreanSquareBasin()};
	case AcAuthoredProp::ERole::EmpyreanHexPool: return {AcContainedWater::EmpyreanHexPool()};
	default: return {AcContainedWater::WaterTub()};
	}
}

void UAcAuthoredPropComponent::AddContainedWater()
{
	const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Identity);
	if (!AcAuthoredProp::HoldsWater(Role) || Parts.IsEmpty()) { return; }
	// The vessel's model is the first part: the water stands in its frame and draws while it does.
	// Instanced scenery carries one surface per vessel it places.
	UStaticMeshComponent& Model = *Parts[0];
	TArray<FTransform> Placements;
	if (const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&Model))
	{
		for (int32 Index = 0; Index < Instances->GetInstanceCount(); ++Index)
		{
			Instances->GetInstanceTransform(Index, Placements.AddDefaulted_GetRef(), false);
		}
	}
	else { Placements.Add(FTransform::Identity); }
	for (AcContainedWater::FVessel& Vessel : VesselsOf(Role))
	{
		// A role stands for every setup placed with its model (a twin runs its own copy of the
		// script): the sprites that give way are this copy's own setup's.
		if ((Identity >> 24) == 0x02)
		{
			if (Vessel.Spout.RetailSetup) { Vessel.Spout.RetailSetup = Identity; }
			for (AcContainedWater::FPour& Pour : Vessel.Pours)
			{
				if (Pour.RetailSetup) { Pour.RetailSetup = Identity; }
			}
		}
		for (const FTransform& Placement : Placements)
		{
			if (UAcContainedWaterComponent* Water = UAcContainedWaterComponent::Attach(Model, Placement, Vessel))
			{
				Waters.Add(Water);
			}
		}
	}
}
