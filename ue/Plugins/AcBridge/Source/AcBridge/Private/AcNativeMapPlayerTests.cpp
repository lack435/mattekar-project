#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReader.h"
#include "AcLobbyDomain.h"
#include "AcMapSessionPolicy.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeMapPlayerTest,
	"Mattekar.Map.NativeMapPlayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeMapPlayerTest::RunTest(const FString& Parameters)
{
	// The native session has no bridge snapshot: the map marker and the journal's Record Location read the player's
	// cell from the native frame (#7112).
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	FAcBridgeReader Reader(Lobby);
	FAcMapPlayerState State;
	TestFalse(TEXT("no native world, no map player"), Reader.ReadMapPlayer(State));

	Reader.NativeEpoch = 7;
	Reader.NativeFrame = MakeUnique<AcBridgeFrame>();
	AcFrameHeader& Header = Reader.NativeFrame->header;
	Header.player_object_id = 0x50000001u;
	Header.frame_index = 41;
	Header.object_count = 2;
	Reader.NativeFrame->objects[0].object_id = 0x80000010u;
	Reader.NativeFrame->objects[0].cell_id = 0x12340001u;
	Reader.NativeFrame->objects[1].object_id = 0x50000001u;
	Reader.NativeFrame->objects[1].cell_id = 0xA9B40017u;
	TestTrue(TEXT("outdoors, the native frame gives the map player"), Reader.ReadMapPlayer(State));
	TestTrue(TEXT("the marker shows outdoors"), State.bMarkerValid && State.bCoordinateQueryValid);
	TestEqual(TEXT("east-west is the player's land cell"), State.CoordinateEastWest, 33.5, 1e-9);
	TestEqual(TEXT("north-south is the player's land cell"), State.CoordinateNorthSouth, 42.7, 1e-9);
	TestTrue(TEXT("the map takes the native reading as current"),
		AcMapSessionPolicy::AcceptMarker(State, 7u, 0x50000001u, 41u));
	const uint32 FirstPlayerEpoch = State.PlayerEpoch;
	TestTrue(TEXT("the player epoch is set"), FirstPlayerEpoch != 0u);

	Reader.NativeTeleportStamp = 3;
	Reader.NativeFrame->objects[1].cell_id = 0x01D90105u;
	TestTrue(TEXT("in a dungeon the snapshot still reads"), Reader.ReadMapPlayer(State));
	TestTrue(TEXT("the snapshot is valid inside"), State.bSnapshotValid);
	TestFalse(TEXT("no marker inside, as retail"), State.bMarkerValid || State.bCoordinateQueryValid);
	TestTrue(TEXT("no coordinates inside"), State.CoordinateEastWest == 0.0 && State.CoordinateNorthSouth == 0.0);
	TestTrue(TEXT("a teleport starts a new player generation"),
		AcMapSessionPolicy::IsPlayerGenerationChanged(State, 7u, FirstPlayerEpoch, 0x50000001u));

	Header.object_count = 1;
	TestFalse(TEXT("no player object, no map player"), Reader.ReadMapPlayer(State));
	return true;
}

#endif
