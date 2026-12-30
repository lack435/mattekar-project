#include "AcCaptureStreaming.h"

#include "AcBridgeLog.h"
#include "AcCharacterLod.h"
#include "AcScreenshot.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/StreamableRenderAsset.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "PipelineStateCache.h"
#include "RenderingThread.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#endif

/**
 * How long the textures stay forced resident after each call: the capture, its background pass and readbacks, and an
 * A/B's second picture after its settle all land inside it. The streamer lets them go on its own afterwards.
 */
static constexpr float GAcCaptureResidentSeconds = 10.0f;

bool AcStreamInCaptureTextures(TConstArrayView<UPrimitiveComponent*> Components, bool bWait)
{
	TArray<UTexture*> Used;
	for (UPrimitiveComponent* Component : Components)
	{
		if (IsValid(Component))
		{
			Component->GetUsedTextures(Used, GetCurrentMaterialQualityLevelChecked());
		}
	}
#if WITH_EDITOR
	// A texture still compiling has no streaming state yet; it would read as not streamable and be skipped.
	FTextureCompilingManager::Get().FinishCompilation(Used);
#endif
	TArray<UTexture*> Short;
	for (UTexture* Texture : Used)
	{
		if (IsValid(Texture) && Texture->IsStreamable())
		{
			Texture->SetForceMipLevelsToBeResident(GAcCaptureResidentSeconds);
			if (bWait && !Texture->IsFullyStreamedIn())
			{
				// The engine's own per-asset wait: completes any update in flight, asks the streamer for this texture
				// alone (forced, it now wants every mip) and waits for that request. Nothing waits on the rest of the
				// world's streaming.
				Texture->WaitForStreaming();
				if (!Texture->IsFullyStreamedIn())
				{
					Short.Add(Texture);
				}
			}
		}
	}
	if (Short.IsEmpty())
	{
		return true;
	}
	FString Names;
	for (const UTexture* Texture : Short)
	{
		Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + Texture->GetName();
	}
	UE_LOG(LogAcBridge, Warning, TEXT("Capture textures stay below full resolution (capped by LOD bias, the streaming "
		"pool or missing optional mips; the shot may look blurry or flaked): %s"), *Names);
	return false;
}

bool AcStreamInCaptureTextures(const USceneCaptureComponent2D& Capture, bool bWait)
{
	TArray<UPrimitiveComponent*> Components;
	for (const TWeakObjectPtr<UPrimitiveComponent>& Component : Capture.ShowOnlyComponents)
	{
		if (UPrimitiveComponent* Shown = Component.Get())
		{
			Components.Add(Shown);
		}
	}
	return AcStreamInCaptureTextures(Components, bWait);
}

FAcCaptureDetailScope::FAcCaptureDetailScope(TConstArrayView<UPrimitiveComponent*> Components)
{
	if (AcCharacterLod::IsLevelForced())
	{
		return;
	}
	for (UPrimitiveComponent* Component : Components)
	{
		if (USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(Component))
		{
			Held.Add({Skinned, Skinned->GetForcedLOD()});
			// One past the level: 0 lets the engine choose.
			Skinned->SetForcedLOD(1);
		}
	}
	Apply();
}

FAcCaptureDetailScope::~FAcCaptureDetailScope()
{
	for (const FHeld& Entry : Held)
	{
		if (USkinnedMeshComponent* Skinned = Entry.Component.Get())
		{
			Skinned->SetForcedLOD(Entry.ForcedLevel);
		}
	}
	Apply();
}

void FAcCaptureDetailScope::Apply() const
{
	for (const FHeld& Entry : Held)
	{
		if (USkinnedMeshComponent* Skinned = Entry.Component.Get())
		{
			// A follower's level is updated by its leader, which need not be drawn itself.
			USkinnedMeshComponent* Leader = Skinned->LeaderPoseComponent.Get();
			(Leader ? Leader : Skinned)->UpdateLODStatus();
			Skinned->MarkRenderDynamicDataDirty();
		}
	}
}

static bool AreCapturePipelinesPending(TConstArrayView<UPrimitiveComponent*> Components)
{
	if (PipelineStateCache::NumActivePrecacheRequests() > 0)
	{
		return true;
	}
	for (const UPrimitiveComponent* Component : Components)
	{
		if (IsValid(Component) && Component->GetPSOPrecacheComponentData().IsPSOPrecaching())
		{
			return true;
		}
	}
	return false;
}

bool AcWaitForCapturePipelines(TConstArrayView<UPrimitiveComponent*> Components, double TimeoutSeconds)
{
	if (!FApp::CanEverRender() || !PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return true;
	}
	TArray<UWorld*> Worlds;
	for (UPrimitiveComponent* Component : Components)
	{
		if (IsValid(Component))
		{
			if (UWorld* World = Component->GetWorld())
			{
				if (World->IsGameWorld())
				{
					// Never run a blocking sleep/pump loop on a live game or PIE world's game thread.
					return true;
				}
				Worlds.AddUnique(World);
			}
		}
	}
	// Let any newly registered or material-edited components issue their PrecachePSOs requests first.
	for (UWorld* World : Worlds)
	{
		World->SendAllEndOfFrameUpdates();
	}
	for (UPrimitiveComponent* Component : Components)
	{
		if (IsValid(Component) && Component->GetPSOPrecacheComponentData().IsPSOPrecacheCalled() &&
			Component->GetPSOPrecacheComponentData().IsPSOPrecaching())
		{
			Component->CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority::Highest);
		}
	}
	const double Deadline = FPlatformTime::Seconds() + FMath::Max(0.0, TimeoutSeconds);
	while (AreCapturePipelinesPending(Components) && FPlatformTime::Seconds() < Deadline)
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FPlatformProcess::Sleep(0.005f);
	}
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	for (UPrimitiveComponent* Component : Components)
	{
		if (IsValid(Component) && Component->IsRegistered() && Component->IsVisible() && !Component->GetSceneProxy())
		{
			Component->MarkRenderStateDirty();
		}
	}
	for (UWorld* World : Worlds)
	{
		World->SendAllEndOfFrameUpdates();
	}
	FlushRenderingCommands();
	if (AreCapturePipelinesPending(Components))
	{
		const int32 PendingCount = AcScreenshot::CountPendingPipelines();
		UE_LOG(LogAcBridge, Warning, TEXT("Capture waited %.1f s with %s"),
			TimeoutSeconds, PendingCount > 0 ? *AcScreenshot::DescribePendingPipelines(PendingCount)
			: TEXT("component pipelines still precaching"));
		return false;
	}
	return true;
}

bool AcWaitForCapturePipelines(const USceneCaptureComponent2D& Capture, double TimeoutSeconds)
{
	TArray<UPrimitiveComponent*> Components;
	for (const TWeakObjectPtr<UPrimitiveComponent>& Component : Capture.ShowOnlyComponents)
	{
		if (UPrimitiveComponent* Shown = Component.Get())
		{
			Components.Add(Shown);
		}
	}
	return AcWaitForCapturePipelines(Components, TimeoutSeconds);
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCaptureStreamingTest,
	"Mattekar.Capture.StreamsInTextures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

// A prop whose atlas the streamer holds at a low mip (as when the game camera sees it from afar) is at full
// resolution once a capture has asked for it (#4323).
bool FAcCaptureStreamingTest::RunTest(const FString&)
{
	static const TCHAR* MeshPath = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_honey_jar_honey_jar");
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, MeshPath);
	if (!TestNotNull(TEXT("the honey jar mesh loads"), Mesh))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator, Parameters);
	UStaticMeshComponent* Component = Actor ? Actor->GetStaticMeshComponent() : nullptr;
	if (!TestNotNull(TEXT("the jar is placed"), Component))
	{
		return false;
	}
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(Mesh);
	TArray<UTexture*> Used;
	Component->GetUsedTextures(Used, GetCurrentMaterialQualityLevelChecked());
	FTextureCompilingManager::Get().FinishCompilation(Used);
	UTexture* Atlas = nullptr;
	for (UTexture* Texture : Used)
	{
		if (Texture && Texture->IsStreamable() && Texture->GetName().EndsWith(TEXT("_base")))
		{
			Atlas = Texture;
		}
	}
	if (!TestNotNull(TEXT("the jar draws a streamed base-colour atlas"), Atlas))
	{
		return false;
	}
	// Drop it to the lowest mips the streamer allows, as a distant view would.
	Atlas->WaitForPendingInitOrStreaming();
	const FStreamableRenderResourceState& State = Atlas->GetStreamableResourceState();
	if (State.NumResidentLODs > State.NumNonStreamingLODs && Atlas->StreamOut(State.NumNonStreamingLODs))
	{
		Atlas->WaitForPendingInitOrStreaming();
	}
	TestFalse(TEXT("the atlas starts below full resolution"), Atlas->IsFullyStreamedIn());

	const TArray<UPrimitiveComponent*> Shown = {Component};
	TestTrue(TEXT("the capture's textures stream in"), AcStreamInCaptureTextures(Shown));
	TestTrue(TEXT("the atlas is at full resolution"), Atlas->IsFullyStreamedIn());
	return true;
}
#endif
