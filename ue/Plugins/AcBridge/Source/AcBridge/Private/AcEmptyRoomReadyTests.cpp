#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcDatMesh.h"
#include "AcRuntimeStaticMesh.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <filesystem>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEmptyRoomReadyTest, "Mattekar.Streaming.WorldStreamer.EmptyRoomIsReady",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The open pit of Glenden Wood's dungeon has a room without one triangle; a login there sat in portal space for 40 s.
bool FAcEmptyRoomReadyTest::RunTest(const FString&)
{
	constexpr uint32 Block = 0x01E3;
	constexpr uint32 Room = 0x01E30241;
	constexpr uint32 Shape = 0x006B0000;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	Streamer->Assets = NewObject<UAcAssetLibrary>();
	FAcWorldStreamerState& State = Streamer->State();
	const auto IsReady = [Streamer]() { return Streamer->IsLandblockRealized(Block, true, Room); };

	State.EnvCellsByCell.Add(Room).ShapeKey = Shape;
	TestFalse(TEXT("an empty room still being built waits"), IsReady());
	State.EnvCellActors.Add(Room);
	State.EnvCellSetupMeshGenerations.Add(Room, Streamer->Assets->GetSetupMeshGeneration());
	State.EnvCellContextualMeshGenerations.Add(Room, Streamer->Assets->GetContextualMeshGeneration());
	TestTrue(TEXT("once built it is ready without an actor"), IsReady());
	++State.EnvCellSetupMeshGenerations[Room];
	TestFalse(TEXT("one that is due to be built again waits"), IsReady());
	--State.EnvCellSetupMeshGenerations[Room];

	Streamer->Assets->EnvCellShapeSlots.Add(Shape);
	TestFalse(TEXT("a room that has walls to draw waits for them"), IsReady());
	State.EnvCellActors[Room].Add(World->SpawnActor<AActor>());
	TestTrue(TEXT("and is ready with them"), IsReady());
	State.EnvCellActors[Room].Reset();
	Streamer->Assets->EnvCellShapeSlots.Reset();

	const TSharedPtr<FAcDatMesh>& ServerRoom = State.DatRooms.Add(Room, MakeShared<FAcDatMesh>());
	TestFalse(TEXT("a custom server's room waits while its shape has not arrived"), IsReady());
	ServerRoom->Build(*Streamer, std::filesystem::path{}, FAcRuntimeStaticMeshData{}, Room);
	TestTrue(TEXT("and is ready once the shape turns out empty"), IsReady());

	State.DatRooms.Reset();
	State.EnvCellsByCell.Reset();
	TestFalse(TEXT("a room without data was never read, so it waits"), IsReady());
	return true;
}
#endif
