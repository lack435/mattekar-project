#if WITH_DEV_AUTOMATION_TESTS

#include "AcWinterRoofSnowMesh.h"
#include "AcWinterStone.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"

// #9504: a wall leaning at 58 degrees with a ledge and an arch standing out of it, both with their tops at 200 cm.
static TArray<AcWinterRoofSnowMesh::FTriangle> LeaningWall(bool bStone)
{
	TArray<AcWinterRoofSnowMesh::FTriangle> Wall;
	auto Quad = [&Wall, bStone](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
	{
		Wall.Add({A, B, C, true, bStone});
		Wall.Add({A, C, D, true, bStone});
	};
	Quad({-400, -250, 0}, {400, -250, 0}, {400, 0, 400}, {-400, 0, 400});
	// The ledge goes down to the ground. The arch is open below 150 cm.
	for (const FVector2f& Piece : {FVector2f(120, 0), FVector2f(-300, 150)})
	{
		const float Left = Piece.X;
		const float Right = Left + 180.0f;
		Quad({Left, -300, 200}, {Right, -300, 200}, {Right, -125, 200}, {Left, -125, 200});
		Quad({Left, -300, Piece.Y}, {Right, -300, Piece.Y}, {Right, -300, 200}, {Left, -300, 200});
		Quad({Left, -300, Piece.Y}, {Right, -300, Piece.Y}, {Right, -156, Piece.Y}, {Left, -156, Piece.Y});
	}
	return Wall;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterLeaningStoneTest, "Mattekar.Seasons.WinterRoofSnow.LeaningStone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterLeaningStoneTest::RunTest(const FString&)
{
	const AcWinterRoofSnowMesh::FSettings Settings;
	FProcMeshSection Stone;
	FProcMeshSection Roof;
	if (!TestTrue(TEXT("the stone's ledges hold snow"), AcWinterRoofSnowMesh::Build(LeaningWall(true), Settings, Stone)) ||
		!TestTrue(TEXT("the roof holds snow"), AcWinterRoofSnowMesh::Build(LeaningWall(false), Settings, Roof)))
	{
		return false;
	}
	bool bLedge = false;
	bool bArch = false;
	bool bOnWall = false;
	bool bHangs = false;
	bool bBrokenEdge = false;
	for (const FProcMeshVertex& Vertex : Stone.ProcVertexBuffer)
	{
		const FVector& At = Vertex.Position;
		const bool bOverLedge = At.X > 110.0 && At.X < 310.0;
		const bool bOverArch = At.X > -310.0 && At.X < -110.0;
		const bool bOnTop = At.Y < -115.0 && At.Z > 205.0;
		bLedge |= bOverLedge && bOnTop;
		bArch |= bOverArch && bOnTop;
		bOnWall |= !(bOverLedge || bOverArch) || At.Y > -100.0;
		bHangs |= At.Z < 195.0;
		bBrokenEdge |= Vertex.Color.B > 0 && Vertex.Color.B <= AcWinterRoofSnowMesh::ThinColor;
	}
	TestTrue(TEXT("the ledge keeps its snow"), bLedge);
	TestTrue(TEXT("the arch keeps snow on top"), bArch);
	TestFalse(TEXT("the leaning wall stays bare"), bOnWall);
	TestFalse(TEXT("nothing hangs under the ledge or the arch"), bHangs);
	TestTrue(TEXT("the snow breaks up towards its edge"), bBrokenEdge);

	bool bPitch = false;
	bool bThins = false;
	for (const FProcMeshVertex& Vertex : Roof.ProcVertexBuffer)
	{
		const float RoofZ = 400.0f + 1.6f * static_cast<float>(Vertex.Position.Y);
		bPitch |= FMath::Abs(Vertex.Position.X) < 60.0 && Vertex.Position.Z > RoofZ + 4.0f;
		bThins |= Vertex.Color.B != 0 && Vertex.Color.B != 255;
	}
	TestTrue(TEXT("a roof at the same pitch keeps its slab"), bPitch);
	TestFalse(TEXT("a roof's snow never breaks up as stone's does"), bThins);
	return true;
}

// Stone paving and a wooden roof that meet at one height are one surface. The roof's part keeps its own snow.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterStoneMeetsRoofTest, "Mattekar.Seasons.WinterRoofSnow.StoneMeetsRoof",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterStoneMeetsRoofTest::RunTest(const FString&)
{
	auto Build = [](bool bStone, FProcMeshSection& Out)
	{
		TArray<AcWinterRoofSnowMesh::FTriangle> Tops;
		auto Quad = [&Tops](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D, bool bQuadStone)
		{
			Tops.Add({A, B, C, true, bQuadStone});
			Tops.Add({A, C, D, true, bQuadStone});
		};
		Quad({-400, -200, 300}, {0, -200, 300}, {0, 200, 300}, {-400, 200, 300}, bStone);
		Quad({0, -200, 300}, {400, -200, 300}, {400, 200, 300}, {0, 200, 300}, false);
		// Enough leaning stone, standing apart, for the building to count as one.
		Quad({-900, -200, 0}, {-600, -200, 0}, {-600, 50, 400}, {-900, 50, 400}, bStone);
		return AcWinterRoofSnowMesh::Build(Tops, AcWinterRoofSnowMesh::FSettings{}, Out);
	};
	FProcMeshSection Mixed;
	FProcMeshSection Roof;
	if (!TestTrue(TEXT("the mixed top holds snow"), Build(true, Mixed)) || !TestTrue(TEXT("the roof holds snow"), Build(false, Roof)))
	{
		return false;
	}
	auto RoofPart = [](const FProcMeshSection& Section)
	{
		TArray<FVector> Points;
		for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
		{
			if (Vertex.Position.X > 100.0) { Points.Add(Vertex.Position); }
		}
		Points.Sort([](const FVector& A, const FVector& B)
		{
			return A.X != B.X ? A.X < B.X : (A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z);
		});
		return Points;
	};
	const TArray<FVector> Kept = RoofPart(Mixed);
	const TArray<FVector> Before = RoofPart(Roof);
	TestTrue(TEXT("the roof's part has snow"), Before.Num() > 0);
	TestTrue(TEXT("the roof's part is the same as without the stone"), Kept == Before);

	bool bRoofThins = false;
	bool bStoneThins = false;
	for (int32 Index = 0; Index + 2 < Mixed.ProcIndexBuffer.Num(); Index += 3)
	{
		bool bOnRoof = false;
		bool bThins = false;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const FProcMeshVertex& Vertex = Mixed.ProcVertexBuffer[Mixed.ProcIndexBuffer[Index + Corner]];
			bOnRoof |= Vertex.Position.X > 0.1;
			bThins |= Vertex.Color.B > 0 && Vertex.Color.B <= AcWinterRoofSnowMesh::ThinColor;
		}
		bRoofThins |= bOnRoof && bThins;
		bStoneThins |= !bOnRoof && bThins;
	}
	TestTrue(TEXT("the stone's part breaks up at its edge"), bStoneThins);
	TestFalse(TEXT("none of that reaches the roof's part at the join"), bRoofThins);

	bool bHangs = false;
	for (const FProcMeshVertex& Vertex : Mixed.ProcVertexBuffer)
	{
		bHangs |= Vertex.Position.X > -450.0 && Vertex.Position.X < -100.0 && Vertex.Position.Z < 295.0;
	}
	TestFalse(TEXT("nothing hangs from the stone's part"), bHangs);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterStoneSlotTest, "Mattekar.Seasons.WinterRoofSnow.StoneSlot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterStoneSlotTest::RunTest(const FString&)
{
	TestTrue(TEXT("Lugian blockwork is stone"), AcWinterStone::IsStoneSlot(TEXTVIEW("surface_0x08000B5B")));
	TestFalse(TEXT("a shingle roof is not"), AcWinterStone::IsStoneSlot(TEXTVIEW("surface_0x080007CB")));
	TestFalse(TEXT("an authored slot is not"), AcWinterStone::IsStoneSlot(TEXTVIEW("fort_0")));
	return true;
}

#endif
