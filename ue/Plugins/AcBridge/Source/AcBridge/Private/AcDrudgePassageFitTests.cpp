#if WITH_DEV_AUTOMATION_TESTS
#include "AcDrudgePassageFit.h"
#include "AcDrudgeArmory.h"
#include "AcWorldStreamerTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgePassageFitTest, "AcBridge.DrudgeCitadel.ConnectedPassageFields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeArmorySillTest, "AcBridge.DrudgeCitadel.ArmoryThreshold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeArmorySillTest::RunTest(const FString&)
{
	FAcEnvCell Mouth{};
	Mouth.ShapeKey = 0x06260000;
	Mouth.Surfaces = {0x08000115, 0x0800016A, 0x08000167, 0x08000034, 0x0800011F};
	Mouth.Portals.AddDefaulted_GetRef().OtherCell = 1;
	FAcEnvCell Beyond{};
	Beyond.ShapeKey = 0x01170002;
	Beyond.Surfaces = {0x08000167, 0x0800016B, 0x08000168, 0x0800016C, 0x080000DF};
	const auto Find = [&Beyond](uint16 Index) -> const FAcEnvCell* { return Index == 1 ? &Beyond : nullptr; };
	TestTrue(TEXT("descending flight receives its fitted sill"), AcDrudgeArmory::Meshes(Mouth, Find).Contains(TEXT("armory_ramp_threshold")));
	Beyond.Surfaces.Reset();
	TestTrue(TEXT("other finish gets the level sill"), AcDrudgeArmory::Meshes(Mouth, Find).Contains(TEXT("armory_threshold")));
	Mouth.Surfaces[0] = 0x08000494;
	TestTrue(TEXT("other chamber palette stays native"), AcDrudgeArmory::Meshes(Mouth, Find).IsEmpty());
	Mouth.ShapeKey = 0x00CA0000;
	Mouth.Surfaces = {0x080003E1};
	TestTrue(TEXT("shared stone cap is a preload candidate"), AcDrudgeArmory::IsCandidate(Mouth));
	TestTrue(TEXT("cap without a hall base falls through to generic dressing"), AcDrudgeArmory::Meshes(Mouth, Find).IsEmpty());
	return true;
}

bool FAcDrudgePassageFitTest::RunTest(const FString&)
{
	TArray<FAcEnvCell> Cells;
	Cells.SetNum(8);
	const auto Find = [&Cells](uint16 Index) -> const FAcEnvCell* { return Cells.IsValidIndex(Index) ? &Cells[Index] : nullptr; };
	const auto Join = [&Cells](int32 From, int32 To)
	{
		FAcEnvCellPortal Portal{};
		Portal.OtherCell = To;
		Cells[From].Portals.Add(Portal);
		Portal.OtherCell = From;
		Cells[To].Portals.Add(Portal);
	};
	// Both bends meet at their first mouth. Inverting the traversal must choose the same continuous field.
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Cells[Index].Surfaces = {0x0800016C, 0x08000167, 0x08000168, 0x0800016B, 0x08000034};
		Cells[Index].ShapeKey = 0x00FF0000 + Index % 3;
		Cells[Index].AcPos.X = Index < 3 ? 0 : 10;
	}
	Join(6, 1); Join(1, 2); Join(2, 0); Join(0, 3); Join(3, 5); Join(5, 4); Join(4, 7);
	TestEqual(TEXT("first bend's last cell"), AcDrudgePassageFit::Choose(Cells[1], Find), FString(TEXT("bend_pair0_2")));
	TestEqual(TEXT("second bend's middle cell"), AcDrudgePassageFit::Choose(Cells[5], Find), FString(TEXT("bend_pair1_1")));
	Swap(Cells[3].ShapeKey, Cells[4].ShapeKey);
	TestEqual(TEXT("end-to-end bends fit at the first mouth"), AcDrudgePassageFit::Choose(Cells[0], Find), FString(TEXT("bend_single0_0")));
	TestEqual(TEXT("the other side fits its last mouth"), AcDrudgePassageFit::Choose(Cells[3], Find), FString(TEXT("bend_single0_2")));
	TestEqual(TEXT("the curved middle gets the matching lining"), AcDrudgePassageFit::Choose(Cells[5], Find), FString(TEXT("bend_single0_1")));
	Swap(Cells[3].ShapeKey, Cells[4].ShapeKey);
	Cells[5].Surfaces[0] = 0x08000999;
	TestTrue(TEXT("incomplete adjacent bend keeps its native shell"), AcDrudgePassageFit::Choose(Cells[1], Find).IsEmpty());

	// Two straight flights share an isolated bend: a crest at its first opening and a foot at its last.
	Cells[0].Portals.RemoveAll([](const FAcEnvCellPortal& Portal) { return Portal.OtherCell == 3; });
	Cells[7].Portals.Reset();
	Join(0, 7);
	Cells[7].AcPos = FVector(-10, 0, 0);
	Cells[7].AcRot = FRotator(0, -90, 0).Quaternion();
	Cells[6].AcPos = FVector(0, -10, 6);
	Cells[6].AcRot = FRotator(0, 180, 0).Quaternion();
	using ERampJoin = AcDrudgePassageFit::ERampJoin;
	TestTrue(TEXT("crest fits the first opening"), AcDrudgePassageFit::RampJoin(Cells[0], Cells[7], true, Find) == ERampJoin::First);
	TestTrue(TEXT("foot fits the other opening"), AcDrudgePassageFit::RampJoin(Cells[1], Cells[6], false, Find) == ERampJoin::Last);
	Cells[6].AcPos.Z += 1;
	TestTrue(TEXT("wrong landing elevation keeps its original pieces"), AcDrudgePassageFit::RampJoin(Cells[1], Cells[6], false, Find) == ERampJoin::None);

	// A fork's cell takes its own lining by environment and cell structure, in the Drudge finish only.
	FAcEnvCell Fork;
	Fork.ShapeKey = 0x01000002;
	Fork.Surfaces = {0x0800016B, 0x08000168, 0x08000167, 0x0800016C, 0x08000034};
	TestEqual(TEXT("the five-cell fork's stem"), AcDrudgePassageFit::Choose(Fork, Find), FString(TEXT("fork_0100_2")));
	Fork.ShapeKey = 0x011A0001;
	Fork.Surfaces = {0x0800016C, 0x08000167, 0x0800016B, 0x08000168, 0x08000034};
	TestEqual(TEXT("the three-cell fork's west arm"), AcDrudgePassageFit::Choose(Fork, Find), FString(TEXT("fork_011a_1")));
	Fork.Surfaces[0] = 0x08000424;
	TestFalse(TEXT("the same fork in another finish stays native"), AcDrudgePassageFit::IsCandidate(Fork));

	Cells.SetNum(4);
	for (FAcEnvCell& Cell : Cells) { Cell = FAcEnvCell{}; }
	Join(0, 1); Join(1, 2); Join(2, 3);
	for (FAcEnvCell& Cell : Cells)
	{
		for (FAcEnvCellPortal& Portal : Cell.Portals) { Portal.bHasBounds = true; }
	}
	Cells[1].ShapeKey = 0x01710001;
	Cells[1].Surfaces = {0x0800016B, 0x08000168, 0x08000167, 0x0800016C, 0x08000034};
	TestEqual(TEXT("opposite diagonal uses the fitted passage"), AcDrudgePassageFit::Choose(Cells[1], Find), FString(TEXT("diagonal_1_0_f")));
	TestTrue(TEXT("its openings face east and south"), AcDrudgePassageFit::NeedsHalfTurn(Cells[1]));
	Cells[2].ShapeKey = 0x00EE0000;
	Cells[2].Surfaces = Cells[1].Surfaces;
	Cells[1].Portals[1].Min.X = Cells[1].Portals[1].Max.X = 5.;
	TestEqual(TEXT("east mouth is west in the donor frame"), AcDrudgePassageFit::Choose(Cells[1], Find), FString(TEXT("diagonal_2_0_r")));
	Cells[1].Surfaces[0] = 0x08000424;
	TestFalse(TEXT("other diagonal palettes keep their own dressing"), AcDrudgePassageFit::IsCandidate(Cells[1]));

	Cells.AddDefaulted();
	Join(3, 4);
	Cells[3].Portals.Last().bHasBounds = true;
	for (const int32 Index : {1, 3})
	{
		Cells[Index].ShapeKey = Cells[2].ShapeKey;
		Cells[Index].Surfaces = Cells[2].Surfaces;
	}
	for (const int32 Index : {1, 2, 3})
	{
		TestEqual(TEXT("each diagonal in a three-cell run receives the standalone lining"),
			AcDrudgePassageFit::Choose(Cells[Index], Find), FString(TEXT("diagonal_1_0_f")));
	}

	FAcEnvCell Arm{};
	Arm.ShapeKey = 0x011A0000;
	Arm.Surfaces = {0x0800016C, 0x08000167, 0x0800016B, 0x08000168, 0x08000034};
	FAcEnvCellPortal& Mouth = Arm.Portals.AddDefaulted_GetRef();
	Mouth.OtherCell = 2;
	Mouth.bHasBounds = true;
	Mouth.Min.X = Mouth.Max.X = 5.;
	TestEqual(TEXT("diagonal at the east fork mouth"), AcDrudgePassageFit::ForkPostQuarter(Arm, Find), 1);
	Arm.ShapeKey = 0x011A0001;
	TestEqual(TEXT("other openings keep their lining"), AcDrudgePassageFit::ForkPostQuarter(Arm, Find), INDEX_NONE);
	Mouth.Min.X = Mouth.Max.X = -5.;
	TestEqual(TEXT("diagonal at the west fork mouth"), AcDrudgePassageFit::ForkPostQuarter(Arm, Find), 3);
	Cells[1] = Arm;
	Cells[3].Surfaces.Reset();
	Cells[2].Portals[0].Min.X = Cells[2].Portals[0].Max.X = -5.;
	TestEqual(TEXT("west arm continues the standalone diagonal's west edge"),
		AcDrudgePassageFit::Choose(Cells[1], Find), FString(TEXT("fork_011a_1_diagonal_floor")));
	Cells[2].Portals[0].Min.X = -1.66667;
	Cells[2].Portals[0].Max.X = 1.66667;
	TestEqual(TEXT("a different cut keeps its own paving"),
		AcDrudgePassageFit::Choose(Cells[1], Find), FString(TEXT("fork_011a_1")));
	Cells[2].Surfaces.Reset();
	TestEqual(TEXT("unfitted diagonal gets no posts"), AcDrudgePassageFit::ForkPostQuarter(Arm, Find), INDEX_NONE);
	Arm.ShapeKey = 0x011A0000;
	Mouth.Min.X = Mouth.Max.X = 5.;
	Cells[2].ShapeKey = 0x01000003;
	Cells[2].Surfaces = {0x0800016B, 0x08000168, 0x08000167, 0x0800016C, 0x08000034};
	Cells[2].AcPos = FVector(10, 0, 0);
	Cells[2].AcRot = FRotator(0, 180, 0).Quaternion();
	TestEqual(TEXT("facing east fork mouths continue the five-cell fork floor"),
		AcDrudgePassageFit::Choose(Arm, Find), FString(TEXT("fork_011a_0_fork_floor")));
	Cells[2].AcRot = FQuat::Identity;
	TestEqual(TEXT("another fork orientation keeps its own floor"),
		AcDrudgePassageFit::Choose(Arm, Find), FString(TEXT("fork_011a_0")));
	Arm.ShapeKey = 0x011A0001;
	Arm.AcRot = FRotator(0, 180, 0).Quaternion();
	Mouth.Min.X = Mouth.Max.X = -5.;
	Cells[2].ShapeKey = 0x01000001;
	TestEqual(TEXT("west fork mouths share the nose wall masonry"),
		AcDrudgePassageFit::Choose(Arm, Find), FString(TEXT("fork_011a_1_fork_wall")));
	Cells[1] = Arm;
	Cells[2].Portals[0].Min.X = Cells[2].Portals[0].Max.X = -5.;
	TestEqual(TEXT("the five-cell exit takes the other side of the same masonry"),
		AcDrudgePassageFit::Choose(Cells[2], Find), FString(TEXT("fork_0100_1_fork_wall")));
	Cells[2].Surfaces.Reset();
	TestEqual(TEXT("a west fork in another finish keeps the original wall"),
		AcDrudgePassageFit::Choose(Arm, Find), FString(TEXT("fork_011a_1")));

	FAcEnvCell Junction{};
	Junction.ShapeKey = 0x010C0000;
	Junction.Surfaces = {0x08000168, 0x0800016B, 0x08000167, 0x0800016C, 0x08000034};
	const TArray<FString> MainHall{TEXT("angled_tee_stone"), TEXT("angled_tee_floor"), TEXT("passage_straight_timber")};
	TestTrue(TEXT("angled junction keeps a through hall with an open side wall"),
		AcDrudgePassageFit::LiningMeshes(Junction, Find) == MainHall);
	Junction.ShapeKey = 0x010C0001;
	const TArray<FString> Spur{TEXT("angled_tee_branch"), TEXT("angled_tee_branch_timber")};
	TestTrue(TEXT("the spur dresses its masonry and timber separately"), AcDrudgePassageFit::LiningMeshes(Junction, Find) == Spur);
	Cells.Reset();
	Cells.SetNum(4);
	Cells[2] = Junction;
	Cells[2].AcPos = FVector(0, 10, 0);
	Cells[2].AcRot = FRotator(0, 90, 0).Quaternion();
	for (int32 Index : {0, 1})
	{
		Cells[Index].ShapeKey = 0x01710000;
		Cells[Index].Surfaces = {0x0800016B, 0x08000168, 0x08000167, 0x0800016C, 0x08000034};
	}
	Join(3, 0); Join(0, 1); Join(1, 2);
	for (FAcEnvCellPortal& Opening : Cells[1].Portals) { Opening.bHasBounds = true; }
	Cells[1].Portals[0].Min.X = Cells[1].Portals[0].Max.X = -5.;
	TestEqual(TEXT("the spur continues the courses at the forward diagonal's north cut"),
		AcDrudgePassageFit::Choose(Cells[2], Find), FString(TEXT("angled_tee_branch_forward")));
	Cells[2].AcPos.Y += 1.;
	TestTrue(TEXT("an offset diagonal does not supply the spur's wall cut"),
		AcDrudgePassageFit::LiningMeshes(Cells[2], Find) == Spur);
	Junction.Surfaces[0] = 0x0800014A;
	TestTrue(TEXT("another palette keeps its own geometry"), AcDrudgePassageFit::LiningMeshes(Junction, Find).IsEmpty());

	FAcEnvCell HalfPassage{};
	HalfPassage.ShapeKey = 0x05980004;
	HalfPassage.Surfaces = {0, 0, 0x08000167, 0, 0, 0, 0x0800016C, 0, 0x0800016B, 0x08000168};
	const TArray<FString> HalfLining{TEXT("half_passage_stone"), TEXT("half_passage_timber")};
	TestTrue(TEXT("the short connector uses the hallway kit"), AcDrudgePassageFit::LiningMeshes(HalfPassage, Find) == HalfLining);
	HalfPassage.Surfaces[8] = 0x08000266;
	TestFalse(TEXT("another connector wall finish keeps its lining"), AcDrudgePassageFit::IsCandidate(HalfPassage));

	FAcEnvCell Entrance{};
	Entrance.Surfaces = {0, 0, 0, 0, 0x08000168, 0x0800016B, 0x0800016C, 0x08000167};
	Entrance.ShapeKey = 0x01DF0001;
	const TArray<FString> SideEntrance{TEXT("chamber_link_side"), TEXT("chamber_link_side_timber")};
	TestTrue(TEXT("the west entrance uses the short passage at its authored rotation"),
		AcDrudgePassageFit::LiningMeshes(Entrance, Find) == SideEntrance && !AcDrudgePassageFit::NeedsHalfTurn(Entrance));
	Entrance.ShapeKey = 0x01DF0002;
	TestTrue(TEXT("the east entrance turns the same cut toward the chamber"),
		AcDrudgePassageFit::LiningMeshes(Entrance, Find) == SideEntrance && AcDrudgePassageFit::NeedsHalfTurn(Entrance));
	Entrance.ShapeKey = 0x01DF0003;
	TestEqual(TEXT("the north entrance has its own steeper cut"), AcDrudgePassageFit::Choose(Entrance, Find), FString(TEXT("chamber_link_north")));
	Entrance.Surfaces[6] = 0x08000148;
	TestFalse(TEXT("another entrance palette keeps its own finish"), AcDrudgePassageFit::IsCandidate(Entrance));
	Entrance.Surfaces = {0x08000167, 0x08000180, 0x0800017E, 0x08000034, 0x08000168, 0x0800016B, 0x0800016C};
	Entrance.ShapeKey = 0x01E30001;
	TestTrue(TEXT("single east entrance turns the side lining toward its sloped cut"),
		AcDrudgePassageFit::LiningMeshes(Entrance, Find) == SideEntrance && AcDrudgePassageFit::NeedsHalfTurn(Entrance));
	Entrance.ShapeKey = 0x01E50001;
	TestTrue(TEXT("single west entrance uses the authored orientation"),
		AcDrudgePassageFit::LiningMeshes(Entrance, Find) == SideEntrance && !AcDrudgePassageFit::NeedsHalfTurn(Entrance));
	Entrance.Surfaces[0] = 0x080002DD;
	TestFalse(TEXT("single entrances check their drawn floor"), AcDrudgePassageFit::IsCandidate(Entrance));

	FAcEnvCell WindowBay{};
	WindowBay.ShapeKey = 0x029F0000;
	WindowBay.Surfaces = {0x08000167, 0x0800016C, 0x08000168, 0x0800016B, 0x08000139, 0x080000DD, 0x0800018E};
	const TArray<FString> WindowLining{TEXT("window_passage_0"), TEXT("window_passage_0_timber")};
	TestTrue(TEXT("the windowed corridor takes passage masonry and oak"), AcDrudgePassageFit::LiningMeshes(WindowBay, Find) == WindowLining);
	WindowBay.ShapeKey = 0x029F0003;
	const TArray<FString> BridgeUnderside{TEXT("window_passage_soffit")};
	TestTrue(TEXT("the deck has a separate stone underside"), AcDrudgePassageFit::LiningMeshes(WindowBay, Find) == BridgeUnderside);
	WindowBay.ShapeKey = 0x029F0004;
	const TArray<FString> BridgeFlank{TEXT("window_gallery_south"), TEXT("window_gallery_south_end")};
	TestTrue(TEXT("the bridge shares gallery masonry and closes its end"), AcDrudgePassageFit::LiningMeshes(WindowBay, Find) == BridgeFlank);
	WindowBay.ShapeKey = 0x029F0006;
	const TArray<FString> NorthReveal{TEXT("window_gallery_north_center")};
	TestTrue(TEXT("the bridge and gallery share a window reveal"), AcDrudgePassageFit::LiningMeshes(WindowBay, Find) == NorthReveal);
	WindowBay.ShapeKey = 0x029F0000;
	WindowBay.Surfaces[0] = 0x08000389;
	TestFalse(TEXT("another windowed passage palette keeps its dressing"), AcDrudgePassageFit::IsCandidate(WindowBay));

	WindowBay.ShapeKey = 0x02A70001;
	WindowBay.Surfaces = {0x08000168, 0x0800016B, 0x080000DD, 0x0800016C, 0x08000167};
	const TArray<FString> GalleryWalkway{TEXT("window_gallery_walkway"), TEXT("window_gallery_soffit"), TEXT("window_passage_0_timber"),
		TEXT("window_passage_1_timber"), TEXT("window_passage_2_timber")};
	TestTrue(TEXT("the level gallery spans three window bays"), AcDrudgePassageFit::LiningMeshes(WindowBay, Find) == GalleryWalkway);
	WindowBay.ShapeKey = 0x02A70002;
	const TArray<FString> GalleryReveal{TEXT("window_gallery_north_center")};
	TestTrue(TEXT("a deep window fits its reveal only"), AcDrudgePassageFit::LiningMeshes(WindowBay, Find) == GalleryReveal);
	WindowBay.Surfaces[1] = 0x08000266;
	TestFalse(TEXT("a gallery with other wall finishes keeps its own lining"), AcDrudgePassageFit::IsCandidate(WindowBay));

	// Five complete bends joined end to end, with a non-bend cell beyond each mouth.
	Cells.Reset();
	Cells.SetNum(17);
	for (int32 Index = 1; Index <= 15; ++Index)
	{
		FAcEnvCell& Part = Cells[Index];
		constexpr uint32 Shapes[] = {0x00FF0000, 0x00FF0002, 0x00FF0001};
		Part.ShapeKey = Shapes[(Index - 1) % 3];
		Part.AcPos.X = 10 * ((Index - 1) / 3);
		Part.Surfaces = {0x0800016C, 0x08000167, 0x08000168, 0x0800016B, 0x08000034};
		Join(Index - 1, Index);
	}
	Join(15, 16);
	TestEqual(TEXT("long run from the first mouth"), AcDrudgePassageFit::Choose(Cells[1], Find), FString(TEXT("bend_single0_0")));
	TestEqual(TEXT("long run from the middle"), AcDrudgePassageFit::Choose(Cells[8], Find), FString(TEXT("bend_single0_1")));
	TestEqual(TEXT("long run from the last mouth"), AcDrudgePassageFit::Choose(Cells[15], Find), FString(TEXT("bend_single0_2")));
	return true;
}
#endif
