#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamerHelpers.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PrimitiveSceneProxy.h"
#include "RenderingThread.h"
#include "Util/AcConsoleVariableOverride.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcSceneryLumenPolicyTest,
	"Mattekar.Streaming.WorldStreamer.SceneryLumenPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSceneryLumenPolicyTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("world"), World) || !TestNotNull(TEXT("mesh"), Cube))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	Cube->WaitForPendingInitOrStreaming();

	for (const int32 GpuInstancing : { 1, 0 })
	{
		const FString Label = GpuInstancing != 0 ? TEXT("GPU ISM") : TEXT("HISM");
		FAcConsoleVariableOverride Mode;
		if (!TestTrue(*FString::Printf(TEXT("%s applies ac.Foliage.GpuInstancing"), *Label),
			Mode.Apply(TEXT("ac.Foliage.GpuInstancing"), FString::FromInt(GpuInstancing))))
		{
			return false;
		}
		ON_SCOPE_EXIT { Mode.Restore(); };
		AActor* Actor = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->SetMobility(EComponentMobility::Static);
		Root->RegisterComponent();

		UInstancedStaticMeshComponent* Component =
			AcWorldStreamerPrivate::CreateSceneryInstancedComponent(
				*Actor, *Root, *Cube, 0x020003EE, 4);
		if (!TestNotNull(*FString::Printf(TEXT("%s creates component"), *Label), Component))
		{
			Actor->Destroy();
			return false;
		}
		const bool bIsHierarchical = Component->IsA<UHierarchicalInstancedStaticMeshComponent>();
		TestEqual(*FString::Printf(TEXT("%s component type matches mode"), *Label),
			bIsHierarchical, GpuInstancing == 0);
		Component->bCastShadowAsTwoSided = true;
		Component->AddInstance(FTransform::Identity, false);
		if (UHierarchicalInstancedStaticMeshComponent* Hierarchical =
			Cast<UHierarchicalInstancedStaticMeshComponent>(Component))
		{
			Hierarchical->BuildTreeIfOutdated(/*Async=*/false, /*ForceUpdate=*/true);
		}
		Component->RegisterComponent();

		TestFalse(*FString::Printf(TEXT("%s leaves distance field"), *Label),
			Component->bAffectDistanceFieldLighting);
		TestFalse(*FString::Printf(TEXT("%s leaves Lumen scene"), *Label),
			Component->bAffectDynamicIndirectLighting);
		TestTrue(*FString::Printf(TEXT("%s keeps direct shadows"), *Label),
			Component->CastShadow && Component->bCastShadowAsTwoSided);
		// UActorComponent::ExecuteRegisterEvents skips render-state creation under -nullrhi.
		if (FApp::CanEverRender())
		{
			World->SendAllEndOfFrameUpdates();
			FlushRenderingCommands();
			const FPrimitiveSceneProxy* Proxy = Component->GetSceneProxy();
			if (TestNotNull(*FString::Printf(TEXT("%s creates a scene proxy"), *Label), Proxy))
			{
				TestFalse(*FString::Printf(TEXT("%s proxy is excluded from Lumen"), *Label),
					Proxy->IsVisibleInLumenScene());
				TestFalse(*FString::Printf(TEXT("%s proxy leaves distance field"), *Label),
					Proxy->AffectsDistanceFieldLighting());
				TestFalse(*FString::Printf(TEXT("%s proxy leaves dynamic indirect lighting"), *Label),
					Proxy->AffectsDynamicIndirectLighting());
			}
		}
		Actor->Destroy();
	}
	return true;
}
#endif
