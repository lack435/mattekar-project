#if WITH_DEV_AUTOMATION_TESTS
#include "AcRiverstonePassageFit.h"
#include "AcWorldStreamerTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRiverstonePassageTest, "AcBridge.TombRoom.RiverstoneLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRiverstonePassageTest::RunTest(const FString&)
{
	// A translated, rotated copy of the approved connected room and passage.
	const uint32 Shapes[] = {0x01030001, 0x01030000, 0x01030002, 0x01110001, 0x01110000, 0x01110000, 0x01110001, 0x00a50000};
	const TArray<uint32> Chamber = {0x080004ac, 0x080004ac, 0x0800045c, 0x0800016f, 0x08000034, 0x0800045b, 0x080004ac, 0x0800045b, 0x080004ad};
	const TArray<uint32> Passage = {0x080004ea, 0x080004eb, 0x0800016f, 0x0800045b, 0x08000034};
	const TArray<uint32> Story = {0x08000174, 0x0800045c, 0x080000dd};
	const FQuat Rotation = FRotator(0, 33, 0).Quaternion();
	const FVector Origin(41, 63, 17);
	TArray<FAcEnvCell> Cells;
	Cells.SetNum(UE_ARRAY_COUNT(Shapes));
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		FAcEnvCell& Cell = Cells[Index];
		Cell.ShapeKey = Shapes[Index];
		Cell.Surfaces = Index < 3 ? Chamber : Index == 7 ? Story : Passage;
		const FVector Offset(Index >= 5 ? 10 : 0, Index == 7 ? 20 : Index >= 3 ? 10 : 0, 0);
		Cell.AcPos = Origin + Rotation.RotateVector(Offset);
		Cell.AcRot = Rotation * FRotator(0, Index == 7 ? 90 : Index == 3 || Index == 4 ? 180 : 0, 0).Quaternion();
		if (Index > 0) { Cell.Portals.AddDefaulted_GetRef().OtherCell = Index - 1; }
		if (Index < 7) { Cell.Portals.AddDefaulted_GetRef().OtherCell = Index + 1; }
	}
	const auto Find = [&Cells](uint16 Index) -> const FAcEnvCell* { return Cells.IsValidIndex(Index) ? &Cells[Index] : nullptr; };
	TestEqual(TEXT("first elbow"), AcRiverstonePassageFit::Choose(Cells[4], Find), FName(TEXT("FirstElbow")));
	TestEqual(TEXT("same shape at second elbow"), AcRiverstonePassageFit::Choose(Cells[5], Find), FName(TEXT("SecondElbow")));
	TestEqual(TEXT("story mouth finds crown through six edges"), AcRiverstonePassageFit::Choose(Cells[6], Find), FName(TEXT("StoryMouth")));
	Cells[3].AcPos.Z += 1;
	TestEqual(TEXT("a chamber fits in its own frame"), AcRiverstonePassageFit::Choose(Cells[1], Find), FName(TEXT("Chamber")));
	Cells[3].AcPos.Z -= 1;
	Cells[7].Surfaces[0]++;
	TestEqual(TEXT("a different exit finish selects the ordinary elbow"), AcRiverstonePassageFit::Choose(Cells[5], Find), FName(TEXT("FirstElbow")));
	Cells[7].Surfaces = Story;
	Cells[4].Portals.Pop();

	TestEqual(TEXT("a Tomb crown fits independently of the hall"), AcRiverstonePassageFit::Choose(Cells[0], Find), FName(TEXT("Crown")));
	TestEqual(TEXT("story doorway keeps its lintel without the full route"), AcRiverstonePassageFit::Choose(Cells[6], Find), FName(TEXT("StoryMouth")));
	Cells[3].Portals[0].PolygonId = 10;
	Cells[3].Portals[1].PolygonId = 11;
	TestEqual(TEXT("the inner bend alone leaves the chamber jamb recessed"),
		AcRiverstonePassageFit::Choose(Cells[3], Find), FName(TEXT("ChamberMouth")));
	Cells[3].Portals[0].OtherCell = 5;
	TestEqual(TEXT("a corridor beyond the outer opening continues its wall stones"),
		AcRiverstonePassageFit::Choose(Cells[3], Find), FName(TEXT("HallMouth")));
	FAcEnvCell& Ramp = Cells.AddDefaulted_GetRef();
	Ramp.ShapeKey = 0x01150001;
	Ramp.Surfaces = Passage;
	Ramp.Surfaces.Last() = 0x080000df;
	Ramp.Portals.SetNum(2);
	Cells[3].Portals[0].OtherCell = Cells.Num() - 1;
	TestEqual(TEXT("the reverse-turn ramp continues its wall stones at the upper opening"),
		AcRiverstonePassageFit::Choose(Cells[3], Find), FName(TEXT("HallMouth")));
	FAcEnvCell Hall{};
	Hall.ShapeKey = 0x01070000;
	Hall.Surfaces = Passage;
	Hall.Portals.SetNum(2);
	TestEqual(TEXT("individual straight hallway fits"), AcRiverstonePassageFit::Choose(Hall, Find), FName(TEXT("StraightHall")));
	Hall.Portals.Pop();
	TestTrue(TEXT("closed portal changes hallway fit"), AcRiverstonePassageFit::Choose(Hall, Find).IsNone());
	const TCHAR* ThreeDoorRoles[] = {TEXT("ThreeDoorChamber"), TEXT("Crown"), TEXT("Threshold"), TEXT("Threshold"), TEXT("Threshold")};
	FAcEnvCell Bay{};
	Bay.Surfaces = Chamber;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ThreeDoorRoles); ++Index)
	{
		Bay.ShapeKey = 0x01010000 + Index;
		TestEqual(TEXT("three-door chamber and its independently streamed pieces"),
			AcRiverstonePassageFit::Choose(Bay, Find), FName(ThreeDoorRoles[Index]));
	}
	Bay.Surfaces[2]++;
	TestTrue(TEXT("a different wall finish keeps its own presentation"), AcRiverstonePassageFit::Choose(Bay, Find).IsNone());
	Cells[2].Portals[1].PolygonId = 4;
	Cells[3].ShapeKey = 0x010a0000;
	Cells[3].Surfaces.Swap(0, 1);
	Cells[3].Portals[0].OtherCell = 2;
	Cells[3].Portals[0].PolygonId = 23;
	TestEqual(TEXT("reveal continues the straight end of the fork"),
		AcRiverstonePassageFit::Choose(Cells[2], Find), FName(TEXT("ForkThreshold")));
	Cells[3].Portals[0].PolygonId = 22;
	TestEqual(TEXT("fork's opposite opening uses the ordinary reveal"),
		AcRiverstonePassageFit::Choose(Cells[2], Find), FName(TEXT("Threshold")));
	Cells[3].ShapeKey = 0x01100001;
	Cells[3].Portals[0].PolygonId = 10;
	TestEqual(TEXT("the outer end of the T-junction stem takes the chamber surround"),
		AcRiverstonePassageFit::Choose(Cells[2], Find), FName(TEXT("RampThreshold")));
	Cells[3].Portals[0].PolygonId = 11;
	TestEqual(TEXT("the crossbar end of the stem keeps its ordinary reveal"),
		AcRiverstonePassageFit::Choose(Cells[2], Find), FName(TEXT("Threshold")));
	Cells[3].ShapeKey = 0x01080000;
	Cells[3].Surfaces = Passage;
	Cells[3].Surfaces.Last() = 0x080000df;
	Cells[3].Portals[0].PolygonId = 31;
	TestEqual(TEXT("the long ramp head takes the chamber surround"),
		AcRiverstonePassageFit::Choose(Cells[2], Find), FName(TEXT("RampThreshold")));
	Cells[3].Portals[0].PolygonId = 30;
	TestEqual(TEXT("the low ramp end keeps its ordinary reveal"),
		AcRiverstonePassageFit::Choose(Cells[2], Find), FName(TEXT("Threshold")));
	return true;
}
#endif
