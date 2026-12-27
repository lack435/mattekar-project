#include "AcDarkChamber.h"

#include "AcDungeonGeneration.h"
#include "AcEnvCellPatch.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChamberFixturesTest, "Mattekar.WorldStream.EarthTunnel.Chamber.WallFixtures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChamberFixturesTest::RunTest(const FString&)
{
	using namespace AcDarkChamber;
	AcDungeonGeneration::FBlockSnapshot Block;
	FAcEnvCell Cell;
	Cell.AcPos = FVector(70., -70., 0.);
	Cell.AcRot = FRotator(0., -90., 0.).Quaternion();
	FAcEnvCellPatch& Wall = Cell.Patches.AddDefaulted_GetRef();
	Wall.Slot = Cell.Surfaces.Add(OchreWall);
	Wall.Normal = FVector::XAxisVector;
	Wall.Distance = -5.;
	Wall.Outline = {{-5., 6.}, {-5., 0.}, {-1.67, 0.}, {-1.67, 3.}};
	const auto Place = [&](uint32 Model, const FVector& Local)
	{
		FAcScenePlacement& Static = Cell.Statics.AddDefaulted_GetRef();
		Static.ModelId = Model;
		Static.AcPos = Cell.AcPos + Cell.AcRot.RotateVector(Local);
	};
	Place(0x0200026E, {-4.82, -2.1, 1.76});
	Place(0x020001BD, {-4.89, -4.9, 3.1});
	Place(0x0200026E, {-4.82, 0., 1.76}); // In the opening.
	Place(0x020001BD, {-2., -2., 2.}); // Away from the wall.
	Place(0x02000360, {-4.9, -3., 1.}); // Bare light.
	FAcEnvCellPortal& Edge = Cell.Portals.AddDefaulted_GetRef();
	Edge.bHasBounds = true;
	Edge.OtherCell = 0x101;
	Edge.Min = FVector(-5., -5., 0.);
	Edge.Max = FVector(5., -5., 6.);
	FAcEnvCell Neighbor;
	Neighbor.AcPos = Cell.AcPos + FVector(-10., 0., 0.);
	Block.Cells.Emplace(0x100, Cell);
	Block.Cells.Emplace(0x101, Neighbor);
	Block.Index();
	TMap<uint32, FTile> Tiles;
	FTile& North = Tiles.Add(0x100);
	North.Frame = FTransform(Cell.AcRot.Inverse(), FVector(0., -1000., 0.));
	North.OpenSides = 2;
	Tiles.Add(0x101).Frame.SetTranslation(FVector(-1000., -1000., 0.));
	FitWallFixtures(Block, Tiles);
	const FTile& Fitted = Tiles.FindChecked(0x100);
	const FTile& Next = Tiles.FindChecked(0x101);
	if (!TestEqual(TEXT("Only the wall torch and lantern have backing"), Fitted.WallFixtures.Num(), 2) ||
		!TestEqual(TEXT("Only the lantern overlaps the return"), Next.WallFixtures.Num(), 1)) { return false; }
	TestTrue(TEXT("Rotated return sees the same mount"),
		Next.WallFixtures[0].Plate.Equals(Fitted.WallFixtures[1].Plate, .01) &&
		Next.WallFixtures[0].Normal.Equals(Fitted.WallFixtures[1].Normal, .001));
	const TArray<FProcMeshSection> Levels = Build(Cell, Fitted);
	if (!TestFalse(TEXT("Built the torch wall"), Levels.IsEmpty())) { return false; }
	for (const FProcMeshSection& Level : Levels)
	{
		TestTrue(TEXT("Keep the bracket on the retail wall"),
			Level.ProcVertexBuffer.ContainsByPredicate([](const FProcMeshVertex& Vertex)
			{
				const FVector& Point = Vertex.Position;
				return FMath::Abs(Point.Y - 210.) < 26. && FMath::Abs(Point.Z - 176.) < 30. &&
					FMath::Abs(Point.X + 500.) < .1;
			}));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChamberThinWallTest, "Mattekar.WorldStream.EarthTunnel.Chamber.ThinWalls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChamberThinWallTest::RunTest(const FString&)
{
	using namespace AcDarkChamber;
	const auto MakeRoomCell = []()
	{
		FAcEnvCell Cell;
		Cell.AcPos = FVector(10., 0., 0.);
		Cell.AcRot = FQuat::Identity;
		const int32 WallSlot = Cell.Surfaces.Add(OchreUpperWall);
		// West wall at X = -5 m (world X = 5 m), normal +X.
		FAcEnvCellPatch& West = Cell.Patches.AddDefaulted_GetRef();
		West.Slot = WallSlot;
		West.Normal = FVector::XAxisVector;
		West.Distance = -5.;
		West.Outline = {{-5., 0.}, {5., 0.}, {5., 6.}, {-5., 6.}};
		// Unshared perpendicular north wall at Y = 5 m (render Y = -500 cm), normal -Y.
		FAcEnvCellPatch& North = Cell.Patches.AddDefaulted_GetRef();
		North.Slot = WallSlot;
		North.Normal = -FVector::YAxisVector;
		North.Distance = -5.;
		North.Outline = {{-5., 0.}, {5., 0.}, {5., 6.}, {-5., 6.}};
		return Cell;
	};
	const auto MakeOppositeCell = [](double ThicknessM)
	{
		FAcEnvCell Opp;
		Opp.AcPos = FVector(-ThicknessM, 0., 0.);
		Opp.AcRot = FQuat::Identity;
		FAcEnvCellPatch& East = Opp.Patches.AddDefaulted_GetRef();
		East.Slot = Opp.Surfaces.Add(OchreUpperWall);
		East.Normal = -FVector::XAxisVector;
		East.Distance = -5.;
		East.Outline = {{-5., 0.}, {5., 0.}, {5., 6.}, {-5., 6.}};
		return Opp;
	};
	const auto MakeFlatTile = []()
	{
		FTile Tile;
		Tile.Gallery = EGallery::OchreFlatRoom;
		Tile.FlatCrown = 1600.;
		Tile.BayCrown = 1600.;
		Tile.Frame = FTransform(FVector(0., 0., 600.));
		Tile.Panels.Add(FPanel{FVector::ZeroVector});
		Tile.Panels.Add(FPanel{FVector(-500., 0., 600.), FVector::XAxisVector, 600., false});
		Tile.Panels.Add(FPanel{FVector(0., -500., 600.), FVector::YAxisVector, 600., false});
		return Tile;
	};

	// 1. Baseline without opposing cell dips negative behind X = -500 cm.
	const FAcEnvCell Room = MakeRoomCell();
	const FTile UnsharedTile = MakeFlatTile();
	const TArray<FProcMeshSection> UnsharedMesh = Build(Room, UnsharedTile);
	double UnsharedMinX = UE_BIG_NUMBER;
	for (const FProcMeshVertex& V : UnsharedMesh[0].ProcVertexBuffer)
	{
		if (V.Position.Y > -450.) { UnsharedMinX = FMath::Min(UnsharedMinX, V.Position.X); }
	}
	TestTrue(TEXT("Unshared flat room dips behind its native plane"), UnsharedMinX < -504.);

	// 2. Zero-thickness shared wall stays >= +1.5 cm inside the room with non-flat normals.
	AcDungeonGeneration::FBlockSnapshot SharedBlock;
	SharedBlock.Cells.Emplace(0x100, Room);
	SharedBlock.Cells.Emplace(0x101, MakeOppositeCell(0.));
	SharedBlock.Index();
	TMap<uint32, FTile> SharedTiles;
	SharedTiles.Add(0x100, MakeFlatTile());
	FitThinWalls(SharedBlock, SharedTiles);
	const FTile& SharedTile = SharedTiles.FindChecked(0x100);
	if (!TestEqual(TEXT("Detected one zero-thickness thin wall"), SharedTile.ThinWalls.Num(), 1)) { return false; }
	TestTrue(TEXT("Zero thickness recorded"), FMath::IsNearlyZero(SharedTile.ThinWalls[0].Thickness, .1));

	const TArray<FProcMeshSection> SharedMesh = Build(Room, SharedTile);
	double SharedMinX = UE_BIG_NUMBER;
	double MaxFlatNormalTilt = 0.;
	double UnsharedNorthMaxDiff = 0.;
	for (int32 Index = 0; Index < SharedMesh[0].ProcVertexBuffer.Num(); ++Index)
	{
		const FProcMeshVertex& V = SharedMesh[0].ProcVertexBuffer[Index];
		const FProcMeshVertex& U = UnsharedMesh[0].ProcVertexBuffer[Index];
		// Interior west-wall vertices (away from the north corner)
		if (U.Position.Y > -400. && V.Position.Z >= 15.)
		{
			SharedMinX = FMath::Min(SharedMinX, V.Position.X);
			if (U.Position.X < -505.)
			{
				MaxFlatNormalTilt = FMath::Max(MaxFlatNormalTilt, FMath::Sqrt(V.Normal.Y * V.Normal.Y + V.Normal.Z * V.Normal.Z));
			}
		}
		// Unshared north wall far from the shared west wall stays unchanged.
		if (U.Position.X > -250.)
		{
			UnsharedNorthMaxDiff = FMath::Max(UnsharedNorthMaxDiff, FVector::Dist(V.Position, U.Position));
		}
	}
	TestTrue(TEXT("Shared west wall stays at least 1.5 cm in front of plane"), SharedMinX >= -498.5);
	TestTrue(TEXT("Lifted dips retain non-flat rocky normals"), MaxFlatNormalTilt > .05);
	TestTrue(TEXT("Far unshared wall is bit-for-bit unchanged"), UnsharedNorthMaxDiff < .001);

	// 3. Corner edge between shared west wall and unshared north wall stays watertight.
	TArray<FVector> CornerVerts;
	for (const FProcMeshVertex& V : SharedMesh[0].ProcVertexBuffer)
	{
		if (FMath::Abs(V.Position.Z - 300.) < 1. && V.Position.X < -470. && V.Position.Y < -470.)
		{
			CornerVerts.Add(V.Position);
		}
	}
	// Both patches emit vertices at the exact shared corner (-500, -500, 300); find the coincident pair.
	bool bMatchedCornerPair = false;
	for (int32 I = 0; I < CornerVerts.Num(); ++I)
	{
		for (int32 J = I + 1; J < CornerVerts.Num(); ++J)
		{
			if (CornerVerts[I].Equals(CornerVerts[J], .01)) { bMatchedCornerPair = true; }
		}
	}
	TestTrue(TEXT("Shared/unshared corner vertices stay welded"), bMatchedCornerPair);

	// 4. Thick 45 cm partition barely moves on a FlatRoom wall (< 0.5 cm).
	AcDungeonGeneration::FBlockSnapshot ThickBlock;
	ThickBlock.Cells.Emplace(0x100, Room);
	ThickBlock.Cells.Emplace(0x101, MakeOppositeCell(.45));
	ThickBlock.Index();
	TMap<uint32, FTile> ThickTiles;
	ThickTiles.Add(0x100, MakeFlatTile());
	FitThinWalls(ThickBlock, ThickTiles);
	const TArray<FProcMeshSection> ThickMesh = Build(Room, ThickTiles.FindChecked(0x100));
	double ThickMaxDiff = 0.;
	for (int32 Index = 0; Index < ThickMesh[0].ProcVertexBuffer.Num(); ++Index)
	{
		ThickMaxDiff = FMath::Max(ThickMaxDiff, FVector::Dist(ThickMesh[0].ProcVertexBuffer[Index].Position,
			UnsharedMesh[0].ProcVertexBuffer[Index].Position));
	}
	TestTrue(TEXT("Thick 45 cm partition barely shifts flat room relief"), ThickMaxDiff < .5);

	// 5. Wall torch on our side of a zero-thickness shared wall still seats flush at 0 cm.
	FAcEnvCell TorchRoom = Room;
	FAcScenePlacement& Torch = TorchRoom.Statics.AddDefaulted_GetRef();
	Torch.ModelId = 0x0200026E;
	Torch.AcPos = TorchRoom.AcPos + FVector(-4.82, 0., 2.0);
	AcDungeonGeneration::FBlockSnapshot TorchBlock;
	TorchBlock.Cells.Emplace(0x100, TorchRoom);
	TorchBlock.Cells.Emplace(0x101, MakeOppositeCell(0.));
	TorchBlock.Index();
	TMap<uint32, FTile> TorchTiles;
	TorchTiles.Add(0x100, MakeFlatTile());
	FitWallFixtures(TorchBlock, TorchTiles);
	FitThinWalls(TorchBlock, TorchTiles);
	const TArray<FProcMeshSection> TorchMesh = Build(TorchRoom, TorchTiles.FindChecked(0x100));
	TestTrue(TEXT("Wall torch on shared wall seats on retail plane without recessing"),
		TorchMesh[0].ProcVertexBuffer.ContainsByPredicate([](const FProcMeshVertex& V)
		{
			return FMath::Abs(V.Position.Y) < 20. && FMath::Abs(V.Position.Z - 200.) < 20. &&
				FMath::Abs(V.Position.X + 500.) < .1;
		}));

	// 6. BankedRoom deep upper relief stays in front of a zero-thickness shared wall.
	FTile BankTile;
	BankTile.Gallery = EGallery::OchreBankedRoom;
	BankTile.Frame = FTransform::Identity;
	AcDungeonGeneration::FBlockSnapshot BankBlock;
	BankBlock.Cells.Emplace(0x100, Room);
	BankBlock.Cells.Emplace(0x101, MakeOppositeCell(0.));
	BankBlock.Index();
	TMap<uint32, FTile> BankTiles;
	BankTiles.Add(0x100, BankTile);
	FitThinWalls(BankBlock, BankTiles);
	const TArray<FProcMeshSection> BankMesh = Build(Room, BankTiles.FindChecked(0x100));
	double BankMinX = UE_BIG_NUMBER;
	for (const FProcMeshVertex& V : BankMesh[0].ProcVertexBuffer)
	{
		if (V.Position.Y > -400. && V.Position.Z >= 300.)
		{
			BankMinX = FMath::Min(BankMinX, V.Position.X);
		}
	}
	TestTrue(TEXT("Banked room upper wall stays in front of shared plane"), BankMinX >= -498.5);

	// 7. Sloped banked wall under a LowerLid (CapDrop) keeps clearance after postprocessing.
	const FVector SlopedNormal = FVector(1., 0., -.25).GetSafeNormal();
	const FVector SlopedAlong = AcEnvCellPatch::Along(SlopedNormal);
	const FVector SlopedUp = FVector::CrossProduct(SlopedNormal, SlopedAlong);
	FAcEnvCell SlopedRoom;
	SlopedRoom.AcPos = FVector(10., 0., 0.);
	SlopedRoom.AcRot = FQuat::Identity;
	FAcEnvCellPatch& SlopedWall = SlopedRoom.Patches.AddDefaulted_GetRef();
	SlopedWall.Slot = SlopedRoom.Surfaces.Add(OchreWall);
	SlopedWall.Normal = SlopedNormal;
	SlopedWall.Distance = -5.;
	SlopedWall.Outline = {{-4., 1.}, {4., 1.}, {4., 5.5}, {-4., 5.5}};
	FAcEnvCell SlopedOpp;
	SlopedOpp.AcPos = FVector(10., 0., 0.);
	SlopedOpp.AcRot = FQuat::Identity;
	FAcEnvCellPatch& SlopedBack = SlopedOpp.Patches.AddDefaulted_GetRef();
	SlopedBack.Slot = SlopedOpp.Surfaces.Add(OchreWall);
	SlopedBack.Normal = -SlopedNormal;
	SlopedBack.Distance = 5.;
	// Mirror Outline into opposing patch's (Along, Up) basis so the two patches coincide.
	const FVector OppAlong = AcEnvCellPatch::Along(SlopedBack.Normal);
	const FVector OppUp = FVector::CrossProduct(SlopedBack.Normal, OppAlong);
	for (const FVector2D& UV : SlopedWall.Outline)
	{
		const FVector Local = SlopedWall.Normal * SlopedWall.Distance + SlopedAlong * UV.X + SlopedUp * UV.Y;
		SlopedBack.Outline.Add(FVector2D(FVector::DotProduct(Local, OppAlong), FVector::DotProduct(Local, OppUp)));
	}
	FTile SlopedTile;
	SlopedTile.Gallery = EGallery::OchreBankedRoom;
	SlopedTile.Frame = FTransform::Identity;
	// LowerLid right at the upper half of the sloped wall triggers CapDrop (downward -Z).
	SlopedTile.LowerLids.Add(FVector(0., 0., 500.));
	AcDungeonGeneration::FBlockSnapshot SlopedBlock;
	SlopedBlock.Cells.Emplace(0x100, SlopedRoom);
	SlopedBlock.Cells.Emplace(0x101, SlopedOpp);
	SlopedBlock.Index();
	TMap<uint32, FTile> SlopedTiles;
	SlopedTiles.Add(0x100, SlopedTile);
	FitThinWalls(SlopedBlock, SlopedTiles);
	if (!TestEqual(TEXT("Detected sloped thin wall"), SlopedTiles.FindChecked(0x100).ThinWalls.Num(), 1)) { return false; }
	const TArray<FProcMeshSection> SlopedMesh = Build(SlopedRoom, SlopedTiles.FindChecked(0x100));
	const FVector RenderSlopedNormal = SlopedNormal * FVector(1., -1., 1.);
	double SlopedMinDepth = UE_BIG_NUMBER;
	for (const FProcMeshVertex& V : SlopedMesh[0].ProcVertexBuffer)
	{
		const double Depth = FVector::DotProduct(V.Position, RenderSlopedNormal) - (-500.);
		SlopedMinDepth = FMath::Min(SlopedMinDepth, Depth);
	}
	TestTrue(TEXT("Sloped banked wall under LowerLid stays >= 1.5 cm in front of partition"), SlopedMinDepth >= 1.5);

	// 8. Session cache key distinguishes unshared, zero-thickness shared, and thick partitions,
	//    and is invariant to opposite-cell order when multiple thin walls share a plane.
	const auto KeyOf = [](const FTile& Tile)
	{
		AcDungeonGeneration::FKeyWriter Writer;
		WriteThinWallsKey(Writer, Tile);
		return Writer.Finish();
	};
	TestNotEqual(TEXT("Shared wall changes session key"), KeyOf(UnsharedTile), KeyOf(SharedTile));
	TestNotEqual(TEXT("Partition thickness changes session key"), KeyOf(SharedTile), KeyOf(ThickTiles.FindChecked(0x100)));

	FAcEnvCell HalfA = MakeOppositeCell(0.);
	HalfA.Patches[0].Outline = {{-5., 0.}, {0., 0.}, {0., 6.}, {-5., 6.}};
	FAcEnvCell HalfB = MakeOppositeCell(0.);
	HalfB.Patches[0].Outline = {{0., 0.}, {5., 0.}, {5., 4.}, {0., 4.}};
	AcDungeonGeneration::FBlockSnapshot OrderAB, OrderBA;
	OrderAB.Cells.Emplace(0x100, Room);
	OrderAB.Cells.Emplace(0x101, HalfA);
	OrderAB.Cells.Emplace(0x102, HalfB);
	OrderAB.Index();
	OrderBA.Cells.Emplace(0x100, Room);
	OrderBA.Cells.Emplace(0x101, HalfB);
	OrderBA.Cells.Emplace(0x102, HalfA);
	OrderBA.Index();
	TMap<uint32, FTile> TilesAB, TilesBA;
	TilesAB.Add(0x100, MakeFlatTile());
	TilesBA.Add(0x100, MakeFlatTile());
	FitThinWalls(OrderAB, TilesAB);
	FitThinWalls(OrderBA, TilesBA);
	TestEqual(TEXT("Multi-span thin wall key is order-independent"),
		KeyOf(TilesAB.FindChecked(0x100)), KeyOf(TilesBA.FindChecked(0x100)));

	// Near-duplicate opposing patches differing by 3 mm (within old 1 cm tolerance) keep order-independent keys.
	FAcEnvCell NearA = MakeOppositeCell(0.);
	NearA.Patches[0].Outline = {{-5., 0.}, {5., 0.}, {5., 6.}, {-5., 6.}};
	FAcEnvCell NearB = MakeOppositeCell(0.02);
	NearB.Patches[0].Outline = {{-4.997, 0.}, {5., 0.}, {5., 6.}, {-4.997, 6.}};
	AcDungeonGeneration::FBlockSnapshot NearAB, NearBA;
	NearAB.Cells.Emplace(0x100, Room);
	NearAB.Cells.Emplace(0x101, NearA);
	NearAB.Cells.Emplace(0x102, NearB);
	NearAB.Index();
	NearBA.Cells.Emplace(0x100, Room);
	NearBA.Cells.Emplace(0x101, NearB);
	NearBA.Cells.Emplace(0x102, NearA);
	NearBA.Index();
	TMap<uint32, FTile> NearTilesAB, NearTilesBA;
	NearTilesAB.Add(0x100, MakeFlatTile());
	NearTilesBA.Add(0x100, MakeFlatTile());
	FitThinWalls(NearAB, NearTilesAB);
	FitThinWalls(NearBA, NearTilesBA);
	TestEqual(TEXT("Near-duplicate thin wall key is order-independent"),
		KeyOf(NearTilesAB.FindChecked(0x100)), KeyOf(NearTilesBA.FindChecked(0x100)));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
