#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcBridgeReaderTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "CoreGlobals.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerOriginRetirementTest,
	"Mattekar.Streaming.WorldStreamer.OriginRetirement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerOriginRetirementTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("world"), World) || !TestNotNull(TEXT("query mesh"), Mesh)) { return false; }
	const auto AddScenery = [&](uint32 Landblock)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Component);
		Component->SetStaticMesh(Mesh);
		Component->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Actor->AddInstanceComponent(Component);
		Component->RegisterComponent();
		Streamer->SceneryActors.Add(Landblock, Actor);
		return Component;
	};
	UStaticMeshComponent* Departing = AddScenery(0xBA8A);
	UStaticMeshComponent* Deferred = AddScenery(0xB98A);
	UStaticMeshComponent* Edge = AddScenery(0xA2B4); // inclusive seven-block radius
	UStaticMeshComponent* Kept = AddScenery(0xA9B4);
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	Frame->header.player_object_id = 1;
	Frame->header.object_count = 1;
	Frame->objects[0].object_id = 1;
	TestTrue(TEXT("outgoing collision initially exists"), Departing->IsPhysicsStateCreated());
	Streamer->PrepareForWorldOriginShift(*Frame);
	TestTrue(TEXT("missing player location retains the existing window"), Departing->IsRegistered());
	Frame->objects[0].cell_id = 0xA9B40019;
	// Expire the slice deterministically: the first actor must make progress,
	// but a second entry point in this same frame must not start another slice.
	Streamer->SceneryRetirementFrame = GFrameCounter;
	Streamer->SceneryRetirementDeadline = 1.0;
	Streamer->bSceneryRetirementAdvanced = false;
	TestFalse(TEXT("origin shift waits while outgoing blocks remain"), Streamer->PrepareForWorldOriginShift(*Frame));
	TestEqual(TEXT("one block retires before the expired deadline yields"), Streamer->SceneryActors.Num(), 3);
	TestFalse(TEXT("streaming shares the origin-preparation slice"), Streamer->RetireSceneryOutside({0xA2B4, 0xA9B4}));
	TestEqual(TEXT("a second call cannot retire another block this frame"), Streamer->SceneryActors.Num(), 3);
	// Return before the tail finishes: the still-owned block stays usable.
	Frame->objects[0].cell_id = Deferred->IsRegistered() ? 0xB98A0014 : 0xBA8A0014;
	UStaticMeshComponent* Returning = Deferred->IsRegistered() ? Deferred : Departing;
	Streamer->PrepareForWorldOriginShift(*Frame);
	TestTrue(TEXT("a rapid return retains the unprocessed block's collision"), Returning->IsPhysicsStateCreated());
	Frame->objects[0].cell_id = 0xA9B40019;
	Streamer->SceneryRetirementFrame = MAX_uint64; // next frame receives a fresh slice
	TestTrue(TEXT("rebase proceeds once all outgoing scenery is detached"), Streamer->PrepareForWorldOriginShift(*Frame));
	TestFalse(TEXT("outgoing scenery is unregistered before rebase"), Departing->IsRegistered());
	TestFalse(TEXT("obsolete query bodies no longer need an origin transform"), Departing->IsPhysicsStateCreated());
	TestTrue(TEXT("outgoing actor is hidden"), Departing->GetOwner()->IsHidden());
	TestTrue(TEXT("streaming window boundary is preserved"), Edge->IsRegistered());
	TestTrue(TEXT("destination collision remains active"), Kept->IsPhysicsStateCreated());
	TestEqual(TEXT("detached scenery no longer owns a residency key"), Streamer->SceneryActors.Num(), 2);
	TestFalse(TEXT("outgoing actor waits for sliced destruction"), Departing->GetOwner()->IsActorBeingDestroyed());
	World->SetNewWorldOrigin(FIntVector(100000, 0, 0));
	TestTrue(TEXT("retained collision survives rebasing"), Kept->IsPhysicsStateCreated());
	TestEqual(TEXT("retirement safely drains an already detached actor"),
		AcWorldStreamerPrivate::DrainRetiredStreamActors(Streamer->RetiredActors, 0.0), 2);
	Streamer->bSceneryRetirementAdvanced = true;
	Streamer->SceneryRetirementDeadline = 1.0;
	UStaticMeshComponent* Distant = AddScenery(0xBA8A);
	TestFalse(TEXT("indoor arrival still slices distant departure scenery"),
		Streamer->RetireSceneryOutside({}, 0xA9B4));
	TestFalse(TEXT("interior entry immediately removes exterior collision"), Kept->IsPhysicsStateCreated());
	TestFalse(TEXT("all nearby entries are visited even after a distant entry exceeds the slice"), Edge->IsRegistered());
	TestTrue(TEXT("distant departure scenery waits for the next slice"), Distant->IsRegistered());
	World->DestroyWorld(false);
	return true;
}
#endif
