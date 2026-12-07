#if WITH_DEV_AUTOMATION_TESTS
#include "AcOlthoiTunnel.h"
#include "AcOlthoiTunnelProfiles.h"
#include "AcOlthoiTunnelVeins.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/Reverse.h"
#include "Misc/AutomationTest.h"

static void TunnelTestFace(FAcEnvCell& Cell, TArray<FVector> Points, uint16 Slot, const FVector& Inside = FVector(0, -4, 1.8))
{
	FAcEnvCellPatch Patch;
	Patch.Slot = Slot;
	Patch.Normal = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).GetSafeNormal();
	if (FVector::DotProduct(Patch.Normal, Inside - Points[0]) < 0)
	{
		Algo::Reverse(Points);
		Patch.Normal *= -1;
	}
	Patch.Distance = FVector::DotProduct(Patch.Normal, Points[0]);
	const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
	const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
	for (const FVector& Point : Points)
	{
		Patch.Outline.Emplace(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Up));
	}
	Cell.Patches.Add(MoveTemp(Patch));
}

static FAcEnvCell TunnelTestArm(double FirstY = -5, double LastY = -3.0199)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x12345678;
	Cell.AcRot = FQuat::Identity;
	Cell.Surfaces = {0x08000110, 0x08000111, 0x08000112, 0x08000113};
	const TArray<FVector2D> Side{{2.3, 0}, {2.6667, 2.1}, {2.3029, 3.1}, {1.45, 3.75}};
	for (double Sign : {-1.0, 1.0})
	{
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const FVector2D& First = Side[Index];
			const FVector2D& Last = Side[Index + 1];
			TunnelTestFace(Cell, {{Sign * First.X, FirstY, First.Y}, {Sign * First.X, LastY, First.Y},
				{Sign * Last.X, LastY, Last.Y}, {Sign * Last.X, FirstY, Last.Y}}, Index ? 1 : 0);
		}
	}
	TunnelTestFace(Cell, {{-2.3, FirstY, 0}, {2.3, FirstY, 0}, {2.3, LastY, 0}, {-2.3, LastY, 0}}, 2);
	TunnelTestFace(Cell, {{-1.45, FirstY, 3.75}, {1.45, FirstY, 3.75}, {1.45, LastY, 3.75}, {-1.45, LastY, 3.75}}, 3);
	for (double End : {FirstY, LastY})
	{
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.bHasBounds = true;
		Portal.Min = FVector(-2.6667, End, 0);
		Portal.Max = FVector(2.6667, End, 3.75);
	}
	return Cell;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiTunnelProfileTest, "AcBridge.OlthoiTunnel.FinishGeometryAndContinuity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiTunnelProfileTest::RunTest(const FString&)
{
	FAcEnvCell First = TunnelTestArm();
	const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnel::FindProfile(First);
	if (!TestNotNull(TEXT("independently constructed arm matches geometry and actual finishes"), Profile))
	{
		return false;
	}
	TestEqual(TEXT("fit ignores native shape identifiers"), Profile->Name, FName(TEXT("arm_y")));
	FAcEnvCell Changed = First;
	Changed.Surfaces[0] = 0x08000245;
	TestFalse(TEXT("another finish stays native"), AcOlthoiTunnel::IsStyled(Changed));
	Changed = First;
	Changed.Patches[0].Distance += .1f;
	TestFalse(TEXT("changed wall envelope stays native"), AcOlthoiTunnel::IsStyled(Changed));
	Changed = First;
	Changed.Portals[0].Max.Z -= .25;
	TestFalse(TEXT("changed doorway stays native"), AcOlthoiTunnel::IsStyled(Changed));
	Changed = First;
	Changed.Surfaces.Insert(0x08000245, 0);
	for (FAcEnvCellPatch& Patch : Changed.Patches)
	{
		++Patch.Slot;
	}
	TestTrue(TEXT("reordered actual bindings still match"), AcOlthoiTunnel::IsStyled(Changed));
	FAcEnvCell Second = First;
	First.AcPos = FVector(71, -37, 4);
	Second.AcPos = First.AcPos + FVector(0, -1.9801, 0);
	First.Portals[0].OtherCell = 2;
	Second.Portals[1].OtherCell = 1;
	const auto Find = [&First, &Second](uint16 Index) -> const FAcEnvCell*
	{
		return Index == 1 ? &First : Index == 2 ? &Second : nullptr;
	};
	AcOlthoiTunnel::FVeinField FirstField;
	AcOlthoiTunnel::FVeinField SecondField;
	const FVector Offset(12345, 67890, 0);
	const double Length = Profile->Walls[0].Length;
	TestTrue(TEXT("first continuous field"), AcOlthoiTunnel::MakeVeinField(First, Profile->Walls[0], FVector2D(0, Length), Length, Offset, Find, FirstField));
	TestTrue(TEXT("neighbor continuous field"), AcOlthoiTunnel::MakeVeinField(Second, Profile->Walls[0], FVector2D(0, Length), Length, Offset, Find, SecondField));
	if (FirstField.Gestures.Num() == 5 && SecondField.Gestures.Num() == 5)
	{
		TestEqual(TEXT("neighbor fragments share their signed vein gesture"), FirstField.Gestures[1], SecondField.Gestures[0]);
		TestTrue(TEXT("field continues to the neighboring brace"), FirstField.Bounds[2] > Profile->Walls[0].Length);
		TestTrue(TEXT("neighbor field starts before its own port"), SecondField.Bounds[0] < 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiTunnelStraightTest, "AcBridge.OlthoiTunnel.RepeatedStraight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiTunnelStraightTest::RunTest(const FString&)
{
	FAcEnvCell Straight = TunnelTestArm(-5, 5);
	const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnel::FindProfile(Straight);
	if (!TestNotNull(TEXT("ten-metre carrier reuses the arm fit"), Profile))
	{
		return false;
	}
	TestEqual(TEXT("five saved bays cover the span"), Profile->Repetitions, 5);
	TestEqual(TEXT("same saved arm family"), Profile->Name, FName(TEXT("arm_y")));
	const TArray<FTransform> Frames = AcOlthoiTunnel::MeshFrames(*Profile);
	if (!TestEqual(TEXT("one frame per bay"), Frames.Num(), 5))
	{
		return false;
	}
	const FVector Begin(-266.67, 302, 210);
	const FVector End(-266.67, 500, 210);
	TestTrue(TEXT("first bay starts at the opening"), Frames[0].TransformPosition(Begin).Equals(FVector(-266.67, -500, 210), .001));
	TestTrue(TEXT("last bay ends at the opening"), Frames.Last().TransformPosition(End).Equals(FVector(-266.67, 500, 210), .001));
	for (int32 Index = 1; Index < Frames.Num(); ++Index)
	{
		TestTrue(TEXT("adjacent saved port rings coincide"), Frames[Index - 1].TransformPosition(End).Equals(Frames[Index].TransformPosition(Begin), .001));
	}
	const AcOlthoiTunnel::FProfile* Slope = AcOlthoiTunnel::Profiles().FindByPredicate([](const AcOlthoiTunnel::FProfile& Fit)
	{
		return Fit.MeshFamily() == TEXT("slope_y");
	});
	if (!TestNotNull(TEXT("graded arm fit exists"), Slope)) { return false; }
	const TArray<FTransform> SlopedFrames = AcOlthoiTunnel::MeshFrames(*Slope);
	if (!TestEqual(TEXT("graded carrier uses five bays"), SlopedFrames.Num(), 5)) { return false; }
	const FVector LowEnd = End + FVector(0., 0., -120.);
	for (int32 Index = 1; Index < SlopedFrames.Num(); ++Index)
	{
		TestTrue(TEXT("sheared bays meet without a step"), SlopedFrames[Index - 1].TransformPosition(LowEnd).Equals(
			SlopedFrames[Index].TransformPosition(Begin), .001));
	}
	TestTrue(TEXT("upper and lower vein ports sit on their portal rings"), Slope->Walls[0].Ports[0].Equals(
		SlopedFrames[0].TransformPosition(Begin), .001) && Slope->Walls[0].Ports[1].Equals(
		SlopedFrames.Last().TransformPosition(LowEnd), .001));
	FAcEnvCell Neighbor = TunnelTestArm();
	Neighbor.AcPos = FVector(0, -1.98, 0);
	Straight.Portals[0].OtherCell = 2;
	Neighbor.Portals[1].OtherCell = 1;
	const auto Find = [&Straight, &Neighbor](uint16 Index) -> const FAcEnvCell*
	{
		return Index == 1 ? &Straight : Index == 2 ? &Neighbor : nullptr;
	};
	const AcOlthoiTunnel::FWall& Wall = Profile->Walls[0];
	AcOlthoiTunnel::FVeinField FirstField;
	AcOlthoiTunnel::FVeinField SecondField;
	AcOlthoiTunnel::FVeinField LastField;
	AcOlthoiTunnel::FVeinField NeighborField;
	const FVector Offset(12345, 67890, 0);
	TestTrue(TEXT("first bay field"), AcOlthoiTunnel::MakeVeinField(Straight, Wall, FVector2D(0, 200), 198, Offset, Find, FirstField));
	TestTrue(TEXT("second bay field"), AcOlthoiTunnel::MakeVeinField(Straight, Wall, FVector2D(200, 400), 198, Offset, Find, SecondField));
	TestTrue(TEXT("last bay field"), AcOlthoiTunnel::MakeVeinField(Straight, Wall, FVector2D(800, 1000), 198, Offset, Find, LastField));
	const AcOlthoiTunnel::FProfile* Arm = AcOlthoiTunnel::FindProfile(Neighbor);
	if (!Arm || FirstField.Bounds.Num() != 6 || SecondField.Bounds.Num() != 6 || LastField.Bounds.Num() != 6)
	{
		return false;
	}
	TestTrue(TEXT("neighbor field finds repeated corridor brace"), AcOlthoiTunnel::MakeVeinField(Neighbor, Arm->Walls[0], FVector2D(0, 198), 198, Offset, Find, NeighborField));
	if (NeighborField.Gestures.Num() != 5)
	{
		return false;
	}
	TestEqual(TEXT("internal joint shares its gesture"), FirstField.Gestures[1], SecondField.Gestures[0]);
	TestTrue(TEXT("shared brace keeps its metric location"), FMath::IsNearlyEqual(FirstField.Bounds[1], SecondField.Bounds[0] + 198, .001));
	TestEqual(TEXT("native portal joint shares its gesture"), LastField.Gestures[1], NeighborField.Gestures[0]);
	AcOlthoiTunnel::FVeinField Invalid;
	TestFalse(TEXT("invalid slice is refused"), AcOlthoiTunnel::MakeVeinField(Straight, Wall, FVector2D(200, 200), 198, Offset, Find, Invalid));
	Straight.AcPos = FVector(51, -17, 4);
	Straight.AcRot = FQuat(FVector::UpVector, HALF_PI);
	Straight.ShapeKey = 0x87654321;
	TestTrue(TEXT("translated rotated copies with another identity match"), AcOlthoiTunnel::IsStyled(Straight));
	Straight.Surfaces.Insert(0x08000245, 0);
	for (FAcEnvCellPatch& Patch : Straight.Patches)
	{
		++Patch.Slot;
	}
	TestTrue(TEXT("actual finish order is resolved"), AcOlthoiTunnel::IsStyled(Straight));
	Straight.Surfaces[1] = 0x08000245;
	TestFalse(TEXT("another finish retains native presentation"), AcOlthoiTunnel::IsStyled(Straight));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiDiagonalTest, "AcBridge.OlthoiTunnel.DiagonalConnector",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiDiagonalTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.Surfaces = {0x08000110, 0x08000111, 0x08000112, 0x08000113};
	const TArray<FVector2D> Ring{{-2.3029, 0.}, {-2.6667, 2.1}, {-2.3029, 3.1}, {-1.45, 3.75},
		{1.45, 3.75}, {2.3029, 3.1}, {2.6667, 2.1}, {2.3029, 0.}};
	const uint16 Slots[] = {0, 1, 1, 3, 1, 1, 0, 2};
	for (int32 Index = 0; Index < Ring.Num(); ++Index)
	{
		const FVector2D First = Ring[Index], Last = Ring[(Index + 1) % Ring.Num()];
		TunnelTestFace(Cell, {{First.X, 5., First.Y}, {-5., -First.X, First.Y},
			{-5., -Last.X, Last.Y}, {Last.X, 5., Last.Y}}, Slots[Index], FVector(-2.5, 2.5, 1.8));
	}
	for (const FBox& Mouth : {FBox(FVector(-2.6667, 5., 0.), FVector(2.6667, 5., 3.75)),
		FBox(FVector(-5., -2.6667, 0.), FVector(-5., 2.6667, 3.75))})
	{
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.bHasBounds = true;
		Portal.Min = Mouth.Min;
		Portal.Max = Mouth.Max;
	}
	const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnel::FindProfile(Cell);
	if (!TestNotNull(TEXT("perpendicular mouths with a flat diagonal span bind"), Profile)) { return false; }
	TestEqual(TEXT("selects fitted mesh family"), Profile->MeshFamily(), FName(TEXT("diagonal")));
	for (const AcOlthoiTunnel::FWall& Wall : Profile->Walls)
	{
		const bool bLeft = Wall.Name == TEXT("left");
		const double X = bLeft ? -266.67 : 266.67;
		TestTrue(TEXT("veins meet each perpendicular mouth at brace height"),
			Wall.Ports[bLeft ? 0 : 1].Equals(FVector(X, -500., 210.), .01) &&
			Wall.Ports[bLeft ? 1 : 0].Equals(FVector(-500., X, 210.), .01));
		for (int32 Index = 0; Index < Wall.Stations.Num(); ++Index)
		{
			TestTrue(TEXT("material station coincides with fitted brace"), FMath::IsNearlyEqual(
				Wall.Stations[Index], FVector::Dist(Wall.Anchors[Index], Wall.Ports[0]), .01));
		}
	}
	Cell.Surfaces[1] = 0x08000245;
	TestFalse(TEXT("same diagonal in another finish is untouched"), AcOlthoiTunnel::IsStyled(Cell));
	Cell.Surfaces[1] = 0x08000111;
	Cell.Portals.Pop();
	TestFalse(TEXT("both mouths required"), AcOlthoiTunnel::IsStyled(Cell));
	return true;
}
#endif
