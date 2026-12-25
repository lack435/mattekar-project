#include "AcWaterDomainTestHelpers.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "AcWaterDomain.h"
#include "AcWorldStreamer.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcEnvironmentPresentationState.h"
#include "AcSurfaceResponseDomain.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarContentBootstrap.h"
#include "MattekarPlayerSettings.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Async/TaskGraphInterfaces.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"

namespace AcWaterDomainTestsPrivate
{
	FMattekarWaterPresentationResolution MakeWaterResolution(
		const TCHAR* CandidateIdentity, uint64 CatalogEpoch)
	{
		FMattekarWaterPresentationResolution Resolution;
		Resolution.TargetKey = {1, 7, 3, 1, 0, 0, 0, 1};
		Resolution.ProviderCandidateId = CandidateIdentity;
		Resolution.PackId = TEXT("water-domain-test");
		Resolution.Recipe = TEXT("water-domain-test-v1");
		Resolution.RecipeRevision = 1;
		Resolution.CatalogEpoch = CatalogEpoch;
		Resolution.ProviderRole = EMattekarRenditionPackRole::Base;
		Resolution.Requested = FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Classic);
		Resolution.Effective = Resolution.Requested;
		Resolution.Requested.Set(
			EMattekarRenditionFamily::Water, EMattekarRenditionChoiceV1::Restored);
		Resolution.Effective.Set(
			EMattekarRenditionFamily::Water, EMattekarRenditionChoiceV1::Restored);
		Resolution.RouteDefinitionPath = TEXT("/Game/Water/DA_Route.DA_Route");
		Resolution.RouteMaterialPath = TEXT("/Game/Water/M_Surface.M_Surface");
		Resolution.SurfaceResponseMaterialPath = TEXT("/Game/Water/M_Response.M_Response");
		Resolution.Family = EMattekarRenditionFamily::Water;
		Resolution.EffectiveRendition = EMattekarRenditionChoiceV1::Restored;
		return Resolution;
	}

	// Pumps until Done holds, waiting between pumps for the workers themselves: on a busy machine one block has kept
	// its worker for tens of seconds (#9505). A pump installs at least one finished block, so a few settle any test.
	static bool PumpWorkersUntil(UAcWaterDomain& Domain, TFunctionRef<bool()> Done)
	{
		constexpr int32 MaximumPumps = 32;
		for (int32 Pump = 0; Pump < MaximumPumps; ++Pump)
		{
			Domain.PumpStagingForTesting();
			if (Done())
			{
				return true;
			}
			Domain.WaitForStagingWorkersForTesting();
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
		return false;
	}

	bool PumpUntilStaged(UAcWaterDomain& Domain, uint32 Landblock)
	{
		return PumpWorkersUntil(Domain, [&Domain, Landblock]() { return Domain.HasStagedLandblock(Landblock); });
	}

	bool PumpUntilNoPending(UAcWaterDomain& Domain)
	{
		return PumpWorkersUntil(Domain, [&Domain]() { return Domain.GetStagingStats().PendingLandblockCount == 0; });
	}

	bool PumpUntilDedicated(UAcWaterDomain& Domain, uint32 Landblock)
	{
		return PumpWorkersUntil(Domain, [&Domain, Landblock]() { return Domain.HasDedicatedLandblock(Landblock); });
	}

	bool PumpGameThreadUntil(TFunctionRef<bool()> Predicate)
	{
		// Only a callback that never comes takes this long; a busy machine has made one take tens of seconds.
		constexpr double HungSeconds = 300.0;
		const double Deadline = FPlatformTime::Seconds() + HungSeconds;
		while (FPlatformTime::Seconds() < Deadline)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			if (Predicate())
			{
				return true;
			}
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return false;
	}

	AActor* SpawnWaterTerrainActorForTesting(UWorld* World, UMaterialInterface* TerrainMaterial)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		AActor* Actor = World->SpawnActor<AActor>(
			AActor::StaticClass(), FTransform::Identity, Params);
		if (!Actor) { return nullptr; }
		UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Mesh->SetMaterial(0, TerrainMaterial);
		Mesh->RegisterComponent();
		return Actor;
	}
}

#endif
