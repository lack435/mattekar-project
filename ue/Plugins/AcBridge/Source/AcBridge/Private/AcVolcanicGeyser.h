#pragma once

#include "CoreMinimal.h"

class UStaticMeshComponent;

namespace AcVolcanicGeyser
{
	bool IsEligible(uint32 LandblockWord, uint32 SetupId, uint8 WorldArtRendition);
	void Configure(UStaticMeshComponent& Component, uint32 LandblockWord,
		uint32 SetupId, uint8 WorldArtRendition);
	void FitInstances(const UStaticMeshComponent& Component, TArray<FTransform>& Transforms);
}
