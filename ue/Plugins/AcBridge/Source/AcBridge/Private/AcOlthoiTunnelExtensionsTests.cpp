#if WITH_DEV_AUTOMATION_TESTS
#include "AcOlthoiTunnel.h"
#include "AcOlthoiTunnelProfiles.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/Reverse.h"
#include "Misc/AutomationTest.h"

static void ExtensionTestFace(FAcEnvCell& Cell, TArray<FVector> Points, const FVector& Inside)
{
	for (FVector& Point : Points) { Point *= FVector(.01, -.01, .01); }
	FAcEnvCellPatch Patch;
	Patch.Normal = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).GetSafeNormal();
	if (FVector::DotProduct(Patch.Normal, Inside * FVector(.01, -.01, .01) - Points[0]) < 0)
	{
		Algo::Reverse(Points);
		Patch.Normal *= -1;
	}
	Patch.Slot = Patch.Normal.Z > .999 ? 2 : Patch.Normal.Z < -.999 ? 3 : Patch.Normal.Z > 0 ? 1 : 0;
	Patch.Distance = FVector::DotProduct(Patch.Normal, Points[0]);
	const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
	const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
	for (const FVector& Point : Points) { Patch.Outline.Emplace(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Up)); }
	Cell.Patches.Add(MoveTemp(Patch));
}

static FAcEnvCell ExtensionTestCrossing()
{
	FAcEnvCell Cell;
	Cell.Surfaces = {0x08000111, 0x08000110, 0x08000112, 0x08000113};
	const FVector Inside(0, 0, 190);
	const TArray<FVector2D> Section{{230, 0}, {266.667, 210}, {230.286, 310}, {145, 375}};
	for (int32 Quarter = 0; Quarter < 4; ++Quarter)
	{
		const FQuat Rotation(FVector::UpVector, Quarter * HALF_PI);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const FVector2D& First = Section[Index];
			const FVector2D& Second = Section[Index + 1];
			ExtensionTestFace(Cell, {Rotation.RotateVector(FVector(-433.5, First.X, First.Y)), Rotation.RotateVector(FVector(-First.X, 433.5, First.Y)),
				Rotation.RotateVector(FVector(-Second.X, 433.5, Second.Y)), Rotation.RotateVector(FVector(-433.5, Second.X, Second.Y))}, Inside);
		}
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.bHasBounds = true;
		const FVector Center = Rotation.RotateVector(FVector(0, -4.335, 1.875));
		const FVector Half = Quarter % 2 ? FVector(0, 2.6667, 1.875) : FVector(2.6667, 0, 1.875);
		Portal.Min = Center - Half;
		Portal.Max = Center + Half;
	}
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const double Width = Side ? 145 : 230;
		const double Height = Side ? 375 : 0;
		ExtensionTestFace(Cell, {{-433.5, -Width, Height}, {-Width, -433.5, Height}, {Width, -433.5, Height}, {433.5, -Width, Height},
			{433.5, Width, Height}, {Width, 433.5, Height}, {-Width, 433.5, Height}, {-433.5, Width, Height}}, Inside);
	}
	return Cell;
}

static FAcEnvCell ExtensionTestArm(bool bClosed)
{
	FAcEnvCell Cell;
	Cell.Surfaces = {0x08000111, 0x08000110, 0x08000112, 0x08000113};
	const FVector Inside(0, 400, 190);
	const double Start = bClosed ? 261.99 : 266.67;
	const double Foot = bClosed ? 230. : 230.29;
	const TArray<FVector2D> Section{{-Foot, 0}, {-266.667, 210}, {-230.29, 310}, {-145, 375}, {145, 375}, {230.29, 310}, {266.667, 210}, {Foot, 0}};
	for (int32 Index = 0; Index < Section.Num(); ++Index)
	{
		const FVector2D& First = Section[Index];
		const FVector2D& Second = Section[(Index + 1) % Section.Num()];
		if (bClosed)
		{
			ExtensionTestFace(Cell, {{0, 100, 200}, {First.X, Start, First.Y}, {Second.X, Start, Second.Y}}, Inside);
		}
		ExtensionTestFace(Cell, {{First.X, Start, First.Y}, {First.X, 500, First.Y}, {Second.X, 500, Second.Y}, {Second.X, Start, Second.Y}}, Inside);
	}
	FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
	Portal.bHasBounds = true;
	Portal.Min = FVector(-2.6667, -5, 0);
	Portal.Max = FVector(2.6667, -5, 3.75);
	if (!bClosed)
	{
		FAcEnvCellPortal Inner = Portal;
		Inner.Min.Y = Inner.Max.Y = -Start / 100.;
		Cell.Portals.Add(Inner);
	}
	return Cell;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiTunnelExtensionsTest, "AcBridge.OlthoiTunnel.CrossingAndClosedCaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiTunnelExtensionsTest::RunTest(const FString&)
{
	FAcEnvCell Crossing = ExtensionTestCrossing();
	const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnel::FindProfile(Crossing);
	if (!TestNotNull(TEXT("independent four-way carrier matches"), Profile)) { return false; }
	TestEqual(TEXT("four corner walls"), Profile->Walls.Num(), 4);
	TestEqual(TEXT("four actual openings"), Profile->Openings.Num(), 4);
	FAcEnvCell Changed = Crossing;
	Changed.Portals[1] = Changed.Portals[0];
	TestFalse(TEXT("a missing direction is not inferred"), AcOlthoiTunnel::IsStyled(Changed));
	Changed = Crossing;
	Changed.Surfaces[2] = 0x08000246;
	TestFalse(TEXT("another floor finish stays native"), AcOlthoiTunnel::IsStyled(Changed));
	const FAcEnvCell Mouth = ExtensionTestArm(false);
	const AcOlthoiTunnel::FProfile* MouthProfile = AcOlthoiTunnel::FindProfile(Mouth);
	if (!TestNotNull(TEXT("long open arm reaches a compact junction"), MouthProfile)) { return false; }
	TestEqual(TEXT("fitted arm reaches the outer opening"), MouthProfile->Walls[0].Ports[1].Y, 500., .001);
	FAcEnvCell Cap = ExtensionTestArm(true);
	TestTrue(TEXT("a closed cap is independently recognized"), AcOlthoiTunnel::IsStyled(Cap));
	Changed = Cap;
	Changed.Patches.RemoveAt(0);
	TestFalse(TEXT("an incomplete sealed back stays native"), AcOlthoiTunnel::IsStyled(Changed));
	Changed = Cap;
	const FAcEnvCellPortal ExtraOpening = Changed.Portals[0];
	Changed.Portals.Add(ExtraOpening);
	TestFalse(TEXT("a cap cannot acquire a second opening"), AcOlthoiTunnel::IsStyled(Changed));
	Cap.AcPos = FVector(71, -23, 8);
	Cap.AcRot = FQuat(FVector::UpVector, HALF_PI);
	Cap.ShapeKey = 0x12345678;
	Cap.Surfaces.Insert(0x08000034, 0);
	for (FAcEnvCellPatch& Patch : Cap.Patches) { ++Patch.Slot; }
	TestTrue(TEXT("rotated translated cap and reordered bindings reuse the fit"), AcOlthoiTunnel::IsStyled(Cap));
	return true;
}
#endif
