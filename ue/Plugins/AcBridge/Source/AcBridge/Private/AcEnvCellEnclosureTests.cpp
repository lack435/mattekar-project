// The dungeon breeze reaches a dungeon, not a building's closed rooms: a cottage basement, a shop's back room, and
// not the dungeon a house's stair leads down into either.

#if WITH_DEV_AUTOMATION_TESTS
#include "AcEnvCellEnclosure.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"

static constexpr uint32 EnclosureBlock = 0xA9B40000u;

static void AddEnclosureCell(TMap<uint32, FAcEnvCell>& Cells, uint16 Index, bool bSeenOutside)
{
	FAcEnvCell& Cell = Cells.Add(EnclosureBlock | Index);
	Cell.bSeenOutsideKnown = true;
	Cell.bSeenOutside = bSeenOutside;
}

// Both ways, as retail's cells name each other.
static void LinkEnclosureCells(TMap<uint32, FAcEnvCell>& Cells, uint16 A, uint16 B)
{
	FAcEnvCellPortal Portal;
	Portal.OtherCell = B;
	Cells[EnclosureBlock | A].Portals.Add(Portal);
	Portal.OtherCell = A;
	Cells[EnclosureBlock | B].Portals.Add(Portal);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvCellEnclosureTest, "Mattekar.Biome.VegetationWind.DungeonDraftCells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEnvCellEnclosureTest::RunTest(const FString&)
{
	using AcEnvCellEnclosure::IsBuildingRoom;
	using AcEnvCellEnclosure::MaxBuildingRoomCells;
	TMap<uint32, FAcEnvCell> Cells;

	// A cottage: two rooms that see outside, a sealed pantry off one, and a two-room basement below the other.
	AddEnclosureCell(Cells, 0x0100, true);
	AddEnclosureCell(Cells, 0x0101, true);
	AddEnclosureCell(Cells, 0x0102, false);
	AddEnclosureCell(Cells, 0x0103, false);
	AddEnclosureCell(Cells, 0x0104, false);
	LinkEnclosureCells(Cells, 0x0100, 0x0101);
	LinkEnclosureCells(Cells, 0x0100, 0x0102);
	LinkEnclosureCells(Cells, 0x0101, 0x0103);
	LinkEnclosureCells(Cells, 0x0103, 0x0104);
	Cells[EnclosureBlock | 0x0100].Portals.Add(FAcEnvCellPortal{0xFFFF});
	TestTrue(TEXT("A sealed pantry off a house belongs to the house"), IsBuildingRoom(Cells, EnclosureBlock | 0x0102));
	TestTrue(TEXT("So does its basement"), IsBuildingRoom(Cells, EnclosureBlock | 0x0103));
	TestTrue(TEXT("Its far room included"), IsBuildingRoom(Cells, EnclosureBlock | 0x0104));
	TestFalse(TEXT("A room that sees outside is no enclosed room"), IsBuildingRoom(Cells, EnclosureBlock | 0x0100));

	// A crypt reached by a stair from a house room: a run of enclosed cells longer than any building's.
	AddEnclosureCell(Cells, 0x0110, true);
	uint16 Previous = 0x0110;
	for (uint16 Index = 0x0111; Index <= 0x0111 + MaxBuildingRoomCells; ++Index)
	{
		AddEnclosureCell(Cells, Index, false);
		LinkEnclosureCells(Cells, Previous, Index);
		Previous = Index;
	}
	TestFalse(TEXT("A crypt under a house is a dungeon at its stair"), IsBuildingRoom(Cells, EnclosureBlock | 0x0111));
	TestFalse(TEXT("And at its depths"), IsBuildingRoom(Cells, EnclosureBlock | Previous));

	// The largest building region still counts; one more cell makes it a dungeon.
	AddEnclosureCell(Cells, 0x0130, true);
	Previous = 0x0130;
	for (uint16 Index = 0x0131; Index < 0x0131 + MaxBuildingRoomCells; ++Index)
	{
		AddEnclosureCell(Cells, Index, false);
		LinkEnclosureCells(Cells, Previous, Index);
		Previous = Index;
	}
	TestTrue(TEXT("A building's closed rooms reach up to the limit"), IsBuildingRoom(Cells, EnclosureBlock | Previous));

	// A dungeon in its own landblock never opens onto a surface room.
	AddEnclosureCell(Cells, 0x0150, false);
	AddEnclosureCell(Cells, 0x0151, false);
	LinkEnclosureCells(Cells, 0x0150, 0x0151);
	TestFalse(TEXT("A dungeon without a surface room is a dungeon"), IsBuildingRoom(Cells, EnclosureBlock | 0x0150));

	// No portal sidecar (an older install) or no classification: the breeze keeps its earlier reach.
	AddEnclosureCell(Cells, 0x0160, false);
	TestFalse(TEXT("A cell with no portals stays a dungeon"), IsBuildingRoom(Cells, EnclosureBlock | 0x0160));
	Cells.Add(EnclosureBlock | 0x0170);
	TestFalse(TEXT("A cell of unknown kind stays a dungeon"), IsBuildingRoom(Cells, EnclosureBlock | 0x0170));
	TestFalse(TEXT("A missing cell is no building room"), IsBuildingRoom(Cells, EnclosureBlock | 0x0199));
	return true;
}

// The clouds are not traced where no sky can show, and only there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvCellSkyOutOfSightTest, "Mattekar.Weather.CloudsWhereSkyShows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEnvCellSkyOutOfSightTest::RunTest(const FString&)
{
	using AcEnvCellEnclosure::IsSkyOutOfSight;
	TMap<uint32, FAcEnvCell> Cells;
	const auto See = [&Cells](uint16 A, uint16 B)
	{
		Cells[EnclosureBlock | A].Visible.Add(B);
		Cells[EnclosureBlock | B].Visible.Add(A);
	};
	// An entrance room, a stair that sees it, a passage that sees the stair, a hall that sees the passage.
	AddEnclosureCell(Cells, 0x0100, true);
	for (uint16 Index = 0x0101; Index <= 0x0103; ++Index)
	{
		AddEnclosureCell(Cells, Index, false);
		See(Index - 1, Index);
	}
	TestFalse(TEXT("A room that sees outside"), IsSkyOutOfSight(Cells, EnclosureBlock | 0x0100));
	TestFalse(TEXT("A closed stair that sees the entrance room"), IsSkyOutOfSight(Cells, EnclosureBlock | 0x0101));
	TestFalse(TEXT("The passage: its camera may stand in the stair"), IsSkyOutOfSight(Cells, EnclosureBlock | 0x0102));
	TestTrue(TEXT("The hall below"), IsSkyOutOfSight(Cells, EnclosureBlock | 0x0103));
	// Not loaded or not classified: the sky may show.
	TestFalse(TEXT("A missing cell"), IsSkyOutOfSight(Cells, EnclosureBlock | 0x0199));
	Cells.Add(EnclosureBlock | 0x0104);
	See(0x0103, 0x0104);
	TestFalse(TEXT("A hall that sees a cell of unknown kind"), IsSkyOutOfSight(Cells, EnclosureBlock | 0x0103));
	return true;
}

// Lit translucent wall art keeps the sun out of buildings, their closed rooms included, and reads the light volume in
// dungeons only (#9168).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonVolumeLightingTest, "Mattekar.SurfaceResponse.DungeonVolumeLighting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonVolumeLightingTest::RunTest(const FString&)
{
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	TMap<uint32, FAcEnvCell>& Cells = Streamer->State().EnvCellsByCell;
	AddEnclosureCell(Cells, 0x0100, true);
	AddEnclosureCell(Cells, 0x0101, false);
	LinkEnclosureCells(Cells, 0x0100, 0x0101);
	AddEnclosureCell(Cells, 0x0150, false);
	AddEnclosureCell(Cells, 0x0151, false);
	LinkEnclosureCells(Cells, 0x0150, 0x0151);
	Cells.Add(EnclosureBlock | 0x0170);

	const TCHAR* const Paths[] = {
		TEXT("/Game/Mattekar/Rendition/WorldArt/WallMurals/mural-guardians-large/StaticMeshes/mural-guardians-large"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/SilkWebs/silk-screen/StaticMeshes/silk-screen")};
	for (const TCHAR* Path : Paths)
	{
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Path);
		if (!TestNotNull(Path, Mesh))
		{
			return false;
		}
		// The dungeon room waits for its finish; the others ask for none.
		Streamer->IsDungeonFinishPending(Mesh, Cells[EnclosureBlock | 0x0150], EnclosureBlock | 0x0150);
		FlushAsyncLoading();
		TestFalse(TEXT("The finish has loaded"),
			Streamer->IsDungeonFinishPending(Mesh, Cells[EnclosureBlock | 0x0150], EnclosureBlock | 0x0150));
		const auto LightingIn = [&](uint16 Index)
		{
			const uint32 CellId = EnclosureBlock | Index;
			UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Streamer);
			Component->SetStaticMesh(Mesh);
			Streamer->ApplyCellStaticMaterials(*Component, Cells[CellId], CellId);
			return Component->GetMaterial(0)->GetMaterial()->TranslucencyLightingMode.GetValue();
		};
		TestEqual(TEXT("A room that sees outside shadows the sun"), LightingIn(0x0100), TLM_SurfacePerPixelLighting);
		TestEqual(TEXT("So does the house's basement"), LightingIn(0x0101), TLM_SurfacePerPixelLighting);
		TestEqual(TEXT("A dungeon reads the light volume"), LightingIn(0x0150), TLM_VolumetricPerVertexDirectional);
		TestEqual(TEXT("A room of unknown kind shadows the sun"), LightingIn(0x0170), TLM_SurfacePerPixelLighting);
	}
	return true;
}

#endif
