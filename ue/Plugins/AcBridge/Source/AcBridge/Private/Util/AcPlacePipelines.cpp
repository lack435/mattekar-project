#include "Util/AcPlacePipelines.h"

#include "AcBodyPipelines.h"
#include "AcRegionalScenery.h"
#include "Components/DecalComponent.h"
#include "Components/LightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "PipelineStateCache.h"
#include "UObject/UObjectIterator.h"

/** The longest the rest waits for a place that never stands, and for an entry nobody answers. */
static constexpr double LongestPlaceHoldSeconds = 90.0;
static constexpr double LongestEntryHoldSeconds = 10.0;
/** Portal space waits up to two seconds for its own pipelines (AcTeleportGateCharacterScene.cpp), then first draws. */
static constexpr double FirstTunnelSeconds = 2.5;

static bool bOthersHeld = false;

/** Meshes, lights and decals each keep their requests the same way, but share no class that has it. */
template <typename ComponentType>
static uint32 BoostComponents(const UWorld& World)
{
	uint32 Compiling = 0;
	for (TObjectIterator<ComponentType> It; It; ++It)
	{
		ComponentType& Component = **It;
		FPSOPrecacheComponentData& Pipelines = Component.GetPSOPrecacheComponentData();
		if (Pipelines.IsPSOPrecaching() && Component.IsRegistered() && Component.GetWorld() == &World)
		{
			++Compiling;
			if (Pipelines.IsPSOPrecacheCalled())
			{
				Pipelines.CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority::Highest);
			}
		}
	}
	return Compiling;
}

uint32 AcUtil::BoostWorldPipelines(const UWorld& World)
{
	// The engine leaves out of its count what is held back, and some of that may be World's, asked for a moment ago.
	if (!bOthersHeld && PipelineStateCache::NumActivePrecacheRequests() == 0)
	{
		return 0;
	}
	UAcRegionalScenerySubsystem* Scenery = World.GetSubsystem<UAcRegionalScenerySubsystem>();
	return BoostComponents<UPrimitiveComponent>(World) + BoostComponents<ULightComponent>(World) +
		BoostComponents<UDecalComponent>(World) + AcBodyPipelines::CountCompiling() +
		(Scenery ? Scenery->CountFirstViewPipelines() + Scenery->CountReliefPipelines() : 0);
}

uint32 AcUtil::BoostScenePipelines(const UWorld& World)
{
	UAcRegionalScenerySubsystem* Scenery = World.GetSubsystem<UAcRegionalScenerySubsystem>();
	return FMath::Max(BoostWorldPipelines(World), Scenery ? static_cast<uint32>(Scenery->CountFirstViewPipelines()) : 0u);
}

void AcUtil::KeepWorldFromHold(const UWorld& World)
{
	if (bOthersHeld)
	{
		BoostWorldPipelines(World);
	}
}

uint32 AcUtil::CountCompiling(FGraphEventArray& Pipelines)
{
	Pipelines.RemoveAllSwap([](const FGraphEventRef& Pipeline) { return !Pipeline || Pipeline->IsComplete(); });
	return Pipelines.Num();
}

bool FAcOtherPipelinesHold::IsHeld()
{
	return bOthersHeld;
}

void FAcOtherPipelinesHold::Update(bool bPlaceAwaited, bool bEnters, double NowSeconds)
{
	check(IsInGameThread());
	PlaceSeconds = !bPlaceAwaited ? 0.0 : PlaceSeconds == 0.0 ? NowSeconds : PlaceSeconds;
	if (bEnters)
	{
		EnterSeconds = EnterSeconds == 0.0 ? NowSeconds : EnterSeconds;
		EnteredSeconds = NowSeconds;
	}
	else if (NowSeconds - EnteredSeconds > FirstTunnelSeconds)
	{
		EnterSeconds = 0.0;
	}
	const bool bEntry = EnterSeconds > 0.0 && NowSeconds - EnterSeconds < LongestEntryHoldSeconds;
	const bool bPlace = bPlaceAwaited && NowSeconds - PlaceSeconds < LongestPlaceHoldSeconds;
	if (!bEntry && !bPlace)
	{
		Release();
	}
	else if (!Threshold.IsActive() && !bOthersHeld)
	{
		// High and above.
		bOthersHeld = Threshold.Apply(TEXT("r.PSOPrecaching.TaskPriorityThreshold"), TEXT("2"));
	}
}

void FAcOtherPipelinesHold::Release()
{
	if (Threshold.IsActive())
	{
		Threshold.Restore();
		bOthersHeld = false;
		// The queue looks at what it held only when something new comes in or something ends: this one is kept for that.
		AcBodyPipelines::RequestJoints();
	}
}
