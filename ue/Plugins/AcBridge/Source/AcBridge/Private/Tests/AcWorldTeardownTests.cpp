#if WITH_DEV_AUTOMATION_TESTS

#include "AcAuthoredPropComponent.h"
#include "AcObjectMirror.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldTeardownHelpers.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldTeardownSkipsRedundantDestroyTest,
	"Mattekar.Streaming.WorldTeardown.SkipsRedundantDestroyOnlyWhenWorldTearingDown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldTeardownSkipsRedundantDestroyTest::RunTest(const FString&)
{
	// Case 1: Live bridge loss (World->bIsTearingDown == false) MUST still destroy actors.
	{
		UWorld* LiveWorld = UWorld::CreateWorld(EWorldType::Game, false);
		if (!TestNotNull(TEXT("live world created"), LiveWorld)) { return false; }
		UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
		UAcObjectMirror* Mirror = NewObject<UAcObjectMirror>();
		AActor* Terrain = LiveWorld->SpawnActor<AActor>();
		AActor* Scene = LiveWorld->SpawnActor<AActor>();
		AActor* Scenery = LiveWorld->SpawnActor<AActor>();
		AActor* EnvCell = LiveWorld->SpawnActor<AActor>();
		AActor* Retired = LiveWorld->SpawnActor<AActor>();
		AActor* Mirrored = LiveWorld->SpawnActor<AActor>();
		USceneComponent* Comp = NewObject<USceneComponent>(Terrain);
		Terrain->SetRootComponent(Comp);
		Comp->RegisterComponent();

		Streamer->TerrainActors.Add(0xA9B4, Terrain);
		Streamer->SceneActors.Add(0xA9B4, {Scene});
		Streamer->SceneryActors.Add(0xA9B4, Scenery);
		Streamer->EnvCellActors.Add(0xA9B40100, {EnvCell});
		Streamer->RetiredActors.Enqueue(Retired);
		Mirror->Actors.Add(0x80000001u, Mirrored);

		Streamer->OnBridgeLost();
		Mirror->OnBridgeLost();
		Mirror->FinalizeActorRetires(0, true);
		TestEqual(TEXT("live OnBridgeLost clears TerrainActors"), Streamer->GetTerrainActorCount(), 0);
		TestEqual(TEXT("live OnBridgeLost clears SceneActors"), Streamer->GetSceneActorCount(), 0);
		TestEqual(TEXT("live OnBridgeLost clears SceneryActors"), Streamer->SceneryActors.Num(), 0);
		TestEqual(TEXT("live OnBridgeLost clears EnvCellActors"), Streamer->EnvCellActors.Num(), 0);
		TestEqual(TEXT("live OnBridgeLost clears mirrored Actors"), Mirror->Actors.Num(), 0);
		TestTrue(TEXT("live OnBridgeLost destroys terrain actor"), Terrain->IsActorBeingDestroyed());
		TestTrue(TEXT("live OnBridgeLost destroys scene actor"), Scene->IsActorBeingDestroyed());
		TestTrue(TEXT("live OnBridgeLost destroys scenery actor"), Scenery->IsActorBeingDestroyed());
		TestTrue(TEXT("live OnBridgeLost destroys envcell actor"), EnvCell->IsActorBeingDestroyed());
		TestTrue(TEXT("live OnBridgeLost destroys retired actor"), Retired->IsActorBeingDestroyed());
		TestTrue(TEXT("live OnBridgeLost destroys mirrored actor"), Mirrored->IsActorBeingDestroyed());
		LiveWorld->DestroyWorld(false);
	}

	// Case 2: World teardown (World->bIsTearingDown == true) clears registries and skips
	// redundant Actor->Destroy(), while still destroying AcBridge-owned components before GC.
	{
		UWorld* TeardownWorld = UWorld::CreateWorld(EWorldType::Game, false);
		if (!TestNotNull(TEXT("teardown world created"), TeardownWorld)) { return false; }
		UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
		UAcObjectMirror* Mirror = NewObject<UAcObjectMirror>();
		AActor* Terrain = TeardownWorld->SpawnActor<AActor>();
		AActor* Scene = TeardownWorld->SpawnActor<AActor>();
		AActor* Scenery = TeardownWorld->SpawnActor<AActor>();
		AActor* EnvCell = TeardownWorld->SpawnActor<AActor>();
		AActor* Retired = TeardownWorld->SpawnActor<AActor>();
		AActor* Mirrored = TeardownWorld->SpawnActor<AActor>();
		USceneComponent* EngineComp = NewObject<USceneComponent>(Terrain);
		Terrain->SetRootComponent(EngineComp);
		EngineComp->RegisterComponent();
		UAcAuthoredPropComponent* PluginComp = NewObject<UAcAuthoredPropComponent>(Scene);
		Scene->AddInstanceComponent(PluginComp);
		PluginComp->RegisterComponent();

		Streamer->TerrainActors.Add(0xA9B4, Terrain);
		Streamer->SceneActors.Add(0xA9B4, {Scene});
		Streamer->SceneryActors.Add(0xA9B4, Scenery);
		Streamer->EnvCellActors.Add(0xA9B40100, {EnvCell});
		Streamer->RetiredActors.Enqueue(Retired);
		Mirror->Actors.Add(0x80000001u, Mirrored);

		TeardownWorld->BeginTearingDown();
		TestTrue(TEXT("BeginTearingDown sets bIsTearingDown"), AcWorldTeardown::IsWorldTearingDown(TeardownWorld));

		Streamer->OnBridgeLost();
		Mirror->OnBridgeLost();
		Mirror->FinalizeActorRetires(0, true);
		TestEqual(TEXT("teardown OnBridgeLost clears TerrainActors"), Streamer->GetTerrainActorCount(), 0);
		TestEqual(TEXT("teardown OnBridgeLost clears SceneActors"), Streamer->GetSceneActorCount(), 0);
		TestEqual(TEXT("teardown OnBridgeLost clears SceneryActors"), Streamer->SceneryActors.Num(), 0);
		TestEqual(TEXT("teardown OnBridgeLost clears EnvCellActors"), Streamer->EnvCellActors.Num(), 0);
		TestEqual(TEXT("teardown OnBridgeLost clears mirrored Actors"), Mirror->Actors.Num(), 0);
		TestFalse(TEXT("teardown OnBridgeLost skips terrain Actor->Destroy"), Terrain->IsActorBeingDestroyed());
		TestFalse(TEXT("teardown OnBridgeLost skips scene Actor->Destroy"), Scene->IsActorBeingDestroyed());
		TestFalse(TEXT("teardown OnBridgeLost skips scenery Actor->Destroy"), Scenery->IsActorBeingDestroyed());
		TestFalse(TEXT("teardown OnBridgeLost skips envcell Actor->Destroy"), EnvCell->IsActorBeingDestroyed());
		TestFalse(TEXT("teardown OnBridgeLost skips retired Actor->Destroy"), Retired->IsActorBeingDestroyed());
		TestFalse(TEXT("teardown OnBridgeLost skips mirrored Actor->Destroy"), Mirrored->IsActorBeingDestroyed());
		TestFalse(TEXT("teardown leaves engine component for GC"), EngineComp->IsBeingDestroyed());
		TestTrue(TEXT("teardown destroys AcBridge component while World is live"),
			!IsValid(PluginComp) || PluginComp->IsBeingDestroyed());
		TeardownWorld->DestroyWorld(false);
	}
	return true;
}

#endif
