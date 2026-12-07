#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcBridgeReaderTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Util/AcConsoleVariableOverride.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerEnvCellRetirementTest,
	"Mattekar.Streaming.WorldStreamer.EnvCellRetirement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerEnvCellRetirementTest::RunTest(const FString&)
{
	// The near-window boundary below is High's 7-block window (0xA2 at the edge, 0xA1 past it).
	FAcConsoleVariableOverride Radius;
	Radius.Apply(TEXT("ac.TerrainRadius"), TEXT("7"));
	ON_SCOPE_EXIT { Radius.Restore(); };
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("world"), World) || !TestNotNull(TEXT("query mesh"), Mesh)) { return false; }
	const auto AddCell = [&](uint32 Cell)
	{
		UStaticMeshComponent* Shell = nullptr;
		for (int32 Part = 0; Part < 2; ++Part)
		{
			AActor* Actor = World->SpawnActor<AActor>();
			UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
			Actor->SetRootComponent(Component);
			Component->SetStaticMesh(Mesh);
			Component->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Actor->AddInstanceComponent(Component);
			Component->RegisterComponent();
			Streamer->EnvCellActors.FindOrAdd(Cell).Add(Actor);
			if (Part == 0)
			{
				Shell = Component;
				Streamer->ShellSpawnTransforms.Add(Actor, FTransform::Identity);
			}
		}
		Streamer->EnvCellSetupMeshGenerations.Add(Cell, 7);
		Streamer->EnvCellContextualMeshGenerations.Add(Cell, 9);
		return Shell;
	};
	UStaticMeshComponent* First = AddCell(0xBA8A0100);
	UStaticMeshComponent* Second = AddCell(0xBA8A0101);
	UStaticMeshComponent* Kept = AddCell(0xA9B40100);
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	Frame->header.player_object_id = 1;
	Frame->header.object_count = 1;
	Frame->objects[0].object_id = 1;
	Frame->objects[0].cell_id = 0xA9B40100;
	TestFalse(TEXT("first arrival cannot rebase with distant interior collision, even with no scenery tail"),
		Streamer->PrepareForWorldOriginShift(*Frame));
	TestFalse(TEXT("an expired slice advances one whole distant cell and leaves the tail"),
		Streamer->RetireEnvCellsOutside({0xA9B40100}, 0xA9B4, 1.0));
	TestEqual(TEXT("one distant cell and the desired cell remain realized"), Streamer->EnvCellActors.Num(), 2);
	UStaticMeshComponent* Retired = First->IsRegistered() ? Second : First;
	UStaticMeshComponent* Deferred = First->IsRegistered() ? First : Second;
	const uint32 DeferredCell = First->IsRegistered() ? 0xBA8A0100 : 0xBA8A0101;
	TestFalse(TEXT("retired collision leaves the physics scene immediately"), Retired->IsPhysicsStateCreated());
	TestTrue(TEXT("retired shell is hidden before destruction"), Retired->GetOwner()->IsHidden());
	TestFalse(TEXT("destruction is deferred"), Retired->GetOwner()->IsActorBeingDestroyed());
	TestEqual(TEXT("retired shell transform is removed with its cell"), Streamer->ShellSpawnTransforms.Num(), 2);
	TestEqual(TEXT("generation records retire with the whole cell"), Streamer->EnvCellSetupMeshGenerations.Num(), 2);
	TestEqual(TEXT("context generations retire with the whole cell"), Streamer->EnvCellContextualMeshGenerations.Num(), 2);
	TestFalse(TEXT("origin shift waits while an interior tail is still registered"),
		Streamer->PrepareForWorldOriginShift(*Frame));
	TestTrue(TEXT("rapid return keeps the untouched cell realized"),
		Streamer->RetireEnvCellsOutside({DeferredCell, 0xA9B40100}, 0xBA8A, 1.0));
	TestTrue(TEXT("rapid return retains collision"), Deferred->IsPhysicsStateCreated());
	TestEqual(TEXT("rapid return retains both shell and furniture"), Streamer->EnvCellActors[DeferredCell].Num(), 2);
	TestEqual(TEXT("rapid return retains applied generation"), Streamer->EnvCellSetupMeshGenerations[DeferredCell], uint64(7));
	TestTrue(TEXT("unbounded retirement finishes the distant tail"),
		Streamer->RetireEnvCellsOutside({0xA9B40100}, 0xA9B4, 0.0));
	TestTrue(TEXT("the desired destination remains registered"), Kept->IsRegistered());
	TestTrue(TEXT("origin shift proceeds once all distant interior collision is detached"),
		Streamer->PrepareForWorldOriginShift(*Frame));
	TestEqual(TEXT("all parts of both distant cells drain exactly once"),
		AcWorldStreamerPrivate::DrainRetiredStreamActors(Streamer->RetiredActors, 0.0), 4);
	UStaticMeshComponent* Edge = AddCell(0xA2B40100);
	UStaticMeshComponent* Outside = AddCell(0xA1B40100);
	UStaticMeshComponent* OtherOutside = AddCell(0xA1B40101);
	TestFalse(TEXT("nearby PVS cleanup does not wait for a distant slice"),
		Streamer->RetireEnvCellsOutside({}, 0xA9B4, 1.0));
	TestFalse(TEXT("leaving an interior removes its collision immediately"), Kept->IsPhysicsStateCreated());
	TestFalse(TEXT("the inclusive near-window boundary removes immediately"), Edge->IsRegistered());
	TestTrue(TEXT("at least one distant cell waits, regardless of map iteration order"),
		Outside->IsRegistered() || OtherOutside->IsRegistered());
	TestTrue(TEXT("without a player location all obsolete cells remove immediately"),
		Streamer->RetireEnvCellsOutside({}, 0, 1.0));
	TestTrue(TEXT("all cell ownership is cleared"), Streamer->EnvCellActors.IsEmpty());
	AcWorldStreamerPrivate::DrainRetiredStreamActors(Streamer->RetiredActors, 0.0);
	World->DestroyWorld(false);
	return true;
}
#endif
