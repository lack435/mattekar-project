#include "Util/AcPlacePipelines.h"

#include "AcBodyPipelines.h"
#include "AcBridgeLog.h"
#include "AcGroundWindow.h"
#include "AcRegionalScenery.h"
#include "Components/DecalComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/LocalLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PipelineStateCache.h"
#include "UObject/UObjectIterator.h"

/** The longest the rest waits for a place that never stands, and for an entry nobody answers. */
static constexpr double LongestPlaceHoldSeconds = 90.0;
static constexpr double LongestEntryHoldSeconds = 10.0;
/** Portal space waits up to two seconds for its own pipelines (AcTeleportGateCharacterScene.cpp), then first draws. */
static constexpr double FirstTunnelSeconds = 2.5;

static bool bOthersHeld = false;

static TAutoConsoleVariable<int32> CVarSceneWaitOnlyForView(TEXT("ac.CharacterScene.WaitOnlyForView"), 1,
	TEXT("1: a place behind character select shows once what its camera may see is ready to draw, and the rest follows out\n")
	TEXT("of view. 0: it waits for everything that stands there."));

namespace
{
	/** The lights of a world that throw shadows. */
	struct FAcShadowLights
	{
		/** The ways the light of its suns and moons goes. */
		TArray<FVector> Suns;
		/** How far that of its lamps goes, in absolute Unreal centimetres; dark ones too, which the camera may turn on. */
		TArray<FSphere> Lamps;
	};
}

static FAcShadowLights FindShadowLights(const UWorld& World)
{
	FAcShadowLights Lights;
	for (TObjectIterator<UDirectionalLightComponent> It; It; ++It)
	{
		if (It->IsRegistered() && It->GetWorld() == &World && It->CastShadows && It->IsVisible())
		{
			Lights.Suns.Add(It->GetForwardVector());
		}
	}
	for (TObjectIterator<ULocalLightComponent> It; It; ++It)
	{
		if (It->IsRegistered() && It->GetWorld() == &World && It->CastShadows)
		{
			Lights.Lamps.Emplace(It->GetComponentLocation() + FVector(World.OriginLocation), It->AttenuationRadius);
		}
	}
	return Lights;
}

/** Whether a scene's picture may show Component. When in doubt it does: before there is a sun, and for what fills no room. */
static bool MayShow(const UWorld& World, const FAcShadowLights& Lights, const USceneComponent& Component)
{
	const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(&Component);
	if (!Primitive || Lights.Suns.IsEmpty() || Primitive->Bounds.SphereRadius < 1.0)
	{
		return true;
	}
	const FBox Box = Primitive->Bounds.GetBox().ShiftBy(FVector(World.OriginLocation));
	return Primitive->CastShadow ? AcGroundWindow::MayShow(Box, Lights.Suns, Lights.Lamps) : AcGroundWindow::MayShow(Box, {});
}

/**
 * Whether what a world waits for has to be asked for again: for a moment nothing compiles that FAcOtherPipelinesHold lets
 * through. The engine forgets every material's request when it recreates the render state, as some console variables make it
 * (graphics settings, FSR). One it was still collecting then is never raised above what the hold holds back (#9989).
 */
static bool ShouldAskAgain(bool bWaiting, double NowSeconds)
{
	constexpr double QuietSeconds = 0.5;
	static double SinceSeconds = 0.0;
	if (!bOthersHeld || !bWaiting || PipelineStateCache::NumActivePrecacheRequests() > 0)
	{
		SinceSeconds = 0.0;
		return false;
	}
	SinceSeconds = SinceSeconds == 0.0 ? NowSeconds : SinceSeconds;
	if (NowSeconds - SinceSeconds < QuietSeconds)
	{
		return false;
	}
	SinceSeconds = NowSeconds;
	return true;
}

static void AskAgain(UPrimitiveComponent& Component)
{
	Component.PrecachePSOs();
}

static void AskAgain(UDecalComponent& Component)
{
	// The one public way.
	Component.SetDecalMaterial(Component.GetDecalMaterial());
}

/** Not lights: only one with a material of its own asks for anything, and the engine lets nobody else repeat it. */
template <typename ComponentType, typename ShownType>
static void AskAgainForComponents(const UWorld& World, const ShownType& IsShown)
{
	for (TObjectIterator<ComponentType> It; It; ++It)
	{
		ComponentType& Component = **It;
		const FPSOPrecacheComponentData& Pipelines = Component.GetPSOPrecacheComponentData();
		if (Pipelines.IsPSOPrecaching() && Pipelines.IsPSOPrecacheCalled() && Component.IsRegistered() && Component.GetWorld() == &World
			&& IsShown(Component))
		{
			// The next look raises them.
			AskAgain(Component);
		}
	}
}

/** Meshes, lights and decals each keep their requests the same way, but share no class that has it. */
template <typename ComponentType, typename ShownType>
static void BoostComponents(const UWorld& World, bool bRestToo, const ShownType& IsShown, AcUtil::FScenePipelines& Compiling,
	const USceneComponent** OutCompiling)
{
	for (TObjectIterator<ComponentType> It; It; ++It)
	{
		ComponentType& Component = **It;
		FPSOPrecacheComponentData& Pipelines = Component.GetPSOPrecacheComponentData();
		if (Pipelines.IsPSOPrecaching() && Component.IsRegistered() && Component.GetWorld() == &World)
		{
			const bool bShown = IsShown(Component);
			++(bShown ? Compiling.Shown : Compiling.Rest);
			if (OutCompiling && bShown)
			{
				*OutCompiling = &Component;
			}
			if ((bShown || bRestToo) && Pipelines.IsPSOPrecacheCalled())
			{
				Pipelines.CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority::Highest);
			}
		}
	}
}

/** With bOnlyShown, what a scene's picture may not show counts as the rest. */
static AcUtil::FScenePipelines Boost(const UWorld& World, bool bOnlyShown, bool bRestToo, const USceneComponent** OutCompiling)
{
	// The engine leaves out of its count what is held back, and some of that may be World's, asked for a moment ago.
	if (!bOthersHeld && PipelineStateCache::NumActivePrecacheRequests() == 0)
	{
		return {};
	}
	const FAcShadowLights Lights = bOnlyShown ? FindShadowLights(World) : FAcShadowLights();
	const auto IsShown = [&World, &Lights, bOnlyShown](const USceneComponent& Component)
	{
		return !bOnlyShown || MayShow(World, Lights, Component);
	};
	AcUtil::FScenePipelines Compiling;
	BoostComponents<UPrimitiveComponent>(World, bRestToo, IsShown, Compiling, OutCompiling);
	BoostComponents<ULightComponent>(World, bRestToo, IsShown, Compiling, OutCompiling);
	BoostComponents<UDecalComponent>(World, bRestToo, IsShown, Compiling, OutCompiling);
	Compiling.Shown += AcBodyPipelines::CountCompiling();
	if (bRestToo || !bOnlyShown)
	{
		(bOnlyShown ? Compiling.Rest : Compiling.Shown) += AcBodyPipelines::CountCompilingMasters();
	}
	if (UAcRegionalScenerySubsystem* Scenery = World.GetSubsystem<UAcRegionalScenerySubsystem>())
	{
		Compiling.Shown += Scenery->CountFirstViewPipelines() + Scenery->CountReliefPipelines();
	}
	if (ShouldAskAgain(Compiling.Shown > 0, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcBridge, Log, TEXT("%u pipelines waited for and none compiles: asking again"), Compiling.Shown);
		AskAgainForComponents<UPrimitiveComponent>(World, IsShown);
		AskAgainForComponents<UDecalComponent>(World, IsShown);
		AcBodyPipelines::AskAgainForWorn();
	}
	return Compiling;
}

uint32 AcUtil::BoostWorldPipelines(const UWorld& World, const USceneComponent** OutCompiling)
{
	return Boost(World, /*bOnlyShown=*/false, /*bRestToo=*/true, OutCompiling).Shown;
}

AcUtil::FScenePipelines AcUtil::BoostScenePipelines(const UWorld& World, bool bRestToo, const USceneComponent** OutCompiling)
{
	FScenePipelines Compiling = Boost(World, CVarSceneWaitOnlyForView.GetValueOnGameThread() != 0, bRestToo, OutCompiling);
	if (UAcRegionalScenerySubsystem* Scenery = World.GetSubsystem<UAcRegionalScenerySubsystem>())
	{
		Compiling.Shown = FMath::Max(Compiling.Shown, static_cast<uint32>(Scenery->CountFirstViewPipelines()));
	}
	return Compiling;
}

FString AcUtil::DescribeCompiling(const USceneComponent* Component)
{
	const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Component);
	const UMaterialInterface* Material = Primitive && Primitive->GetNumMaterials() > 0 ? Primitive->GetMaterial(0) : nullptr;
	if (const UMaterialInstanceDynamic* Dynamic = Cast<UMaterialInstanceDynamic>(Material))
	{
		Material = Dynamic->Parent;
	}
	return Material ? Material->GetName() : Component ? Component->GetClass()->GetName() : TEXT("no component");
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
	if (!bPlace)
	{
		ShadowSettling.Restore();
	}
	else if (!ShadowSettling.IsActive())
	{
		// Fewer frames than a place stays quiet for before it shows (FAcCharacterScenePipelines).
		ShadowSettling.Apply(TEXT("r.Shadow.Virtual.Cache.FramesStaticThreshold"), TEXT("1"));
	}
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
	ShadowSettling.Restore();
	if (Threshold.IsActive())
	{
		Threshold.Restore();
		bOthersHeld = false;
		// The queue looks at what it held only when something new comes in or something ends: this one is kept for that.
		AcBodyPipelines::RequestJoints();
	}
}
