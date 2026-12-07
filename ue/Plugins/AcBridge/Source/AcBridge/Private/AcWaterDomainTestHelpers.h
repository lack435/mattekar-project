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
	bool PumpUntilStaged(UAcWaterDomain& Domain, uint32 Landblock, double TimeoutSeconds);
	bool PumpUntilNoPending(UAcWaterDomain& Domain, double TimeoutSeconds);
	bool PumpGameThreadUntil(TFunctionRef<bool()> Predicate, double TimeoutSeconds);
	bool PumpUntilDedicated(UAcWaterDomain& Domain, uint32 Landblock, double TimeoutSeconds);
	AActor* SpawnWaterTerrainActorForTesting(UWorld* World, UMaterialInterface* TerrainMaterial);
}
