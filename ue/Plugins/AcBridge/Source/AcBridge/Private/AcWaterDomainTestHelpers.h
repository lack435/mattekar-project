#pragma once

#include "CoreMinimal.h"
#include "AcWaterDomain.h"

class UWorld;
class AActor;
class UMaterialInterface;

namespace AcWaterDomainTestsPrivate
{
	FMattekarWaterPresentationResolution MakeWaterResolution(
		const TCHAR* CandidateIdentity, uint64 CatalogEpoch);
	bool PumpUntilStaged(UAcWaterDomain& Domain, uint32 Landblock);
	bool PumpUntilNoPending(UAcWaterDomain& Domain);
	bool PumpGameThreadUntil(TFunctionRef<bool()> Predicate);
	bool PumpUntilDedicated(UAcWaterDomain& Domain, uint32 Landblock);
	AActor* SpawnWaterTerrainActorForTesting(UWorld* World, UMaterialInterface* TerrainMaterial);
}
