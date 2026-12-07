#if WITH_DEV_AUTOMATION_TESTS
#include "AcOlthoiTunnel.h"
#include "AcOlthoiTunnelProfiles.h"
#include "AcOlthoiTunnelVeins.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/Reverse.h"
#include "Misc/AutomationTest.h"

static void TransitionTestFace(FAcEnvCell& Cell, TArray<FVector> Points, const FQuat& Rotation)
{
	for (FVector& Point : Points) { Point = Rotation.RotateVector(Point) * FVector(.01, -.01, .01); }
	const FVector Inside = Rotation.RotateVector(FVector(0, 400, 100)) * FVector(.01, -.01, .01);
	FAcEnvCellPatch Patch;
	Patch.Normal = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).GetSafeNormal();
	if (FVector::DotProduct(Patch.Normal, Inside - Points[0]) < 0)
	{
		Algo::Reverse(Points);
		Patch.Normal *= -1;
	}
	Patch.Slot = Patch.Normal.Z > .999 ? 2 : Patch.Normal.Z > 0 ? 0 : 1;
	Patch.Distance = FVector::DotProduct(Patch.Normal, Points[0]);
	const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
	const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
	for (const FVector& Point : Points) { Patch.Outline.Emplace(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Up)); }
	Cell.Patches.Add(MoveTemp(Patch));
}

static FAcEnvCell TransitionTestCell(int32 Quarter)
{
	FAcEnvCell Cell;
	Cell.Surfaces = {0x08000110, 0x08000111, 0x08000112};
	const FQuat Rotation(FVector::UpVector, Quarter * HALF_PI);
	TransitionTestFace(Cell, {{-230, 0, 0}, {230, 0, 0}, {230, 500, 0}, {-230, 500, 0}}, Rotation);
	for (double Sign : {-1., 1.})
	{
		TransitionTestFace(Cell, {{Sign * 230, 0, 0}, {Sign * 230, 500, 0}, {Sign * 266.667, 500, 210}, {Sign * 266.667, 350, 210}}, Rotation);
		TransitionTestFace(Cell, {{Sign * 266.667, 350, 210}, {Sign * 266.667, 500, 210}, {Sign * 233.928, 500, 300}}, Rotation);
	}
	for (double Minimum : {0., 500.})
	{
		FBox Bounds(EForceInit::ForceInit);
		for (double X : {-266.67, 266.67})
		{
			for (double Y : {Minimum, 500.})
			{
				for (double Z : {0., 300.}) { Bounds += Rotation.RotateVector(FVector(X, Y, Z)) * FVector(.01, -.01, .01); }
			}
		}
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.bHasBounds = true;
		Portal.Min = Bounds.Min;
		Portal.Max = Bounds.Max;
	}
	return Cell;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiTunnelTransitionsTest, "AcBridge.OlthoiTunnel.RoomTransitions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiTunnelTransitionsTest::RunTest(const FString&)
{
	for (int32 Quarter = 0; Quarter < 4; ++Quarter)
	{
		FAcEnvCell Cell = TransitionTestCell(Quarter);
		const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnel::FindProfile(Cell);
		if (!TestNotNull(TEXT("independent rising open shell matches"), Profile)) { return false; }
		TestEqual(TEXT("two fitted wall fields"), Profile->Walls.Num(), 2);
		Cell.AcPos = FVector(71, -23, 8);
		Cell.AcRot = FQuat(FVector::UpVector, HALF_PI);
		Cell.ShapeKey = 0x12345678;
		Cell.Surfaces.Insert(0x08000034, 0);
		for (FAcEnvCellPatch& Patch : Cell.Patches) { ++Patch.Slot; }
		TestTrue(TEXT("placement identity and slot order do not select style"), AcOlthoiTunnel::IsStyled(Cell));
		for (const AcOlthoiTunnel::FWall& Wall : Profile->Walls)
		{
			AcOlthoiTunnel::FVeinField Field;
			TestTrue(TEXT("one continuous field spans all fitted bays"), AcOlthoiTunnel::MakeVeinField(Cell, Wall, FVector2D(0, 500), 500,
				FVector::ZeroVector, [](uint16) -> const FAcEnvCell* { return nullptr; }, Field));
			TestEqual(TEXT("three internal brace stations"), Wall.Stations.Num(), 3);
			TestEqual(TEXT("bounded shader field"), Field.Bounds.Num(), 6);
			TestTrue(TEXT("field covers both mouths"), Field.Bounds[0] < 0 && Field.Bounds[4] > 500);
		}
	}
	FAcEnvCell Cell = TransitionTestCell(0);
	Cell.Surfaces[0] = 0x080004C7;
	TestTrue(TEXT("gallery chitin fits the same lower walls"), AcOlthoiTunnel::IsStyled(Cell));
	Swap(Cell.Surfaces[0], Cell.Surfaces[1]);
	TestFalse(TEXT("gallery chitin on the upper bank stays native"), AcOlthoiTunnel::IsStyled(Cell));
	Cell = TransitionTestCell(0);
	Cell.Surfaces[0] = 0x08000245;
	TestFalse(TEXT("another wall finish stays native"), AcOlthoiTunnel::IsStyled(Cell));
	Cell = TransitionTestCell(0);
	Cell.Patches.RemoveAt(1);
	TestFalse(TEXT("an incomplete side stays native"), AcOlthoiTunnel::IsStyled(Cell));
	Cell = TransitionTestCell(0);
	Cell.Portals[1] = Cell.Portals[0];
	TestFalse(TEXT("both actual openings are required"), AcOlthoiTunnel::IsStyled(Cell));
	Cell = TransitionTestCell(0);
	const FAcEnvCellPortal ExtraOpening = Cell.Portals[0];
	Cell.Portals.Add(ExtraOpening);
	TestFalse(TEXT("an extra opening stays native"), AcOlthoiTunnel::IsStyled(Cell));
	return true;
}
#endif
