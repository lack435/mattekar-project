#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamer.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerBuildingCellTest,
	"Mattekar.Streaming.WorldStreamer.BuildingCellAtPoint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A cinematic camera is classified by the building cell it stands in, not the player's (#4256): the
// room is the shell mesh's box in the shell's own (rotated, scaled) frame; dungeon and unclassified
// cells and a room's furniture never count.
bool FAcWorldStreamerBuildingCellTest::RunTest(const FString&)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("cube mesh"), Cube) || !TestNotNull(TEXT("world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	const auto SpawnCube = [&](const FTransform& Frame) -> AActor*
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Actor->AddInstanceComponent(Mesh);
		Actor->SetActorTransform(Frame);
		Mesh->SetStaticMesh(Cube);
		Mesh->RegisterComponent();
		return Actor;
	};
	// One cell as the streamer leaves it: the shell (its spawn transform recorded) and, optionally,
	// a piece of furniture. bKnown/bSeenOutside are the cell's EnvCellFlags.
	const auto AddCell = [&](uint32 CellId, const FTransform& ShellFrame, bool bKnown, bool bSeenOutside)
	{
		FAcEnvCell& Cell = Streamer->EnvCellsByCell.Add(CellId);
		Cell.bSeenOutsideKnown = bKnown;
		Cell.bSeenOutside = bSeenOutside;
		AActor* Shell = SpawnCube(ShellFrame);
		Streamer->EnvCellActors.FindOrAdd(CellId).Add(Shell);
		Streamer->RecordShellSpawnTransform(*Shell, ShellFrame);
	};
	// A 4 m x 2 m x 3 m room turned 45 deg (the engine cube is 1 m, centred on its origin).
	const FTransform Room(FRotator(0.0, 45.0, 0.0), FVector(1000.0, 0.0, 0.0), FVector(4.0, 2.0, 3.0));
	AddCell(0xA9B40163, Room, true, true);
	// Furniture in the room's cell list, standing outside it.
	AActor* Furniture = SpawnCube(FTransform(FRotator::ZeroRotator, FVector(1000.0, 1000.0, 0.0), FVector(2.0)));
	Streamer->EnvCellActors[0xA9B40163].Add(Furniture);
	AddCell(0xA9B40164, FTransform(FVector(-1000.0, 0.0, 0.0)), true, false);
	AddCell(0xA9B40165, FTransform(FVector(0.0, -1000.0, 0.0)), false, false);

	TestTrue(TEXT("the room's centre is in a building"), Streamer->IsInBuildingCell(FVector(1000.0, 0.0, 0.0)));
	TestTrue(TEXT("along the room's turned long axis is inside"),
		Streamer->IsInBuildingCell(Room.TransformPosition(FVector(45.0, 0.0, 0.0))));
	TestFalse(TEXT("a corner of its world box outside the turned room is not"),
		Streamer->IsInBuildingCell(Room.TransformPosition(FVector(0.0, 70.0, 0.0))));
	TestFalse(TEXT("above the ceiling is not"), Streamer->IsInBuildingCell(FVector(1000.0, 0.0, 200.0)));
	TestFalse(TEXT("the room's furniture is not the room"), Streamer->IsInBuildingCell(FVector(1000.0, 1000.0, 0.0)));
	TestFalse(TEXT("a dungeon cell is not a building"), Streamer->IsInBuildingCell(FVector(-1000.0, 0.0, 0.0)));
	TestFalse(TEXT("an unclassified cell is not a building"), Streamer->IsInBuildingCell(FVector(0.0, -1000.0, 0.0)));
	TestFalse(TEXT("the street is not"), Streamer->IsInBuildingCell(FVector(0.0, 0.0, 0.0)));
	return true;
}
#endif
