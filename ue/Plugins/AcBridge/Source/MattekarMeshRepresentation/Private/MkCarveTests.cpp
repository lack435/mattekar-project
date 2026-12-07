#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarMeshRepresentation.h"

#include "DistanceFieldAtlas.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkCarveBoxesTest,
	"Mattekar.MeshRepresentation.CarveBoxes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A closed box, each face wound outward by the engine's (V1-V2)x(V0-V2) convention.
static void AddClosedBox(const FVector3f& Min, const FVector3f& Max, TArray<FVector3f>& Positions, TArray<uint32>& Indices)
{
	const FVector3f Centre = (Min + Max) * 0.5f;
	auto AddTriangle = [&](const FVector3f& A, const FVector3f& B, const FVector3f& C)
	{
		const FVector3f Normal = FVector3f::CrossProduct(B - C, A - C);
		const bool bOutward = FVector3f::DotProduct(Normal, (A + B + C) / 3.0f - Centre) > 0.0f;
		const uint32 Base = Positions.Num();
		Positions.Append({A, B, C});
		Indices.Append(bOutward ? TArray<uint32>{Base, Base + 1, Base + 2} : TArray<uint32>{Base, Base + 2, Base + 1});
	};
	auto Corner = [&](int32 X, int32 Y, int32 Z)
	{
		return FVector3f(X ? Max.X : Min.X, Y ? Max.Y : Min.Y, Z ? Max.Z : Min.Z);
	};
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			FVector3f Quad[4];
			for (int32 Index = 0; Index < 4; ++Index)
			{
				int32 Bits[3];
				Bits[Axis] = Side;
				Bits[(Axis + 1) % 3] = Index == 1 || Index == 2;
				Bits[(Axis + 2) % 3] = Index >= 2;
				Quad[Index] = Corner(Bits[0], Bits[1], Bits[2]);
			}
			AddTriangle(Quad[0], Quad[1], Quad[2]);
			AddTriangle(Quad[0], Quad[2], Quad[3]);
		}
	}
}

// The local-space distance at the nearest voxel of the always-loaded (coarsest) mip. An empty
// brick reads as the far encoding: open space.
static float SampleCoarseDistance(const FDistanceFieldVolumeData& Data, const FVector3f& Local)
{
	const FSparseDistanceFieldMip& Mip = Data.Mips[DistanceField::NumMips - 1];
	const FBox3f Bounds = Data.LocalSpaceMeshBounds;
	const FVector3f Texel = Bounds.GetSize() / FVector3f(Mip.IndirectionDimensions * DistanceField::UniqueDataBrickSize -
		FIntVector(2 * DistanceField::MeshDistanceFieldObjectBorder));
	const FBox3f Volume = Bounds.ExpandBy(Texel);
	const FVector3f BrickSize = Volume.GetSize() / FVector3f(Mip.IndirectionDimensions);
	const FVector3f VoxelSize = BrickSize / static_cast<float>(DistanceField::UniqueDataBrickSize);
	const FVector3f Relative = Local - Volume.Min;
	const FIntVector Brick(
		FMath::Clamp(FMath::FloorToInt(Relative.X / BrickSize.X), 0, Mip.IndirectionDimensions.X - 1),
		FMath::Clamp(FMath::FloorToInt(Relative.Y / BrickSize.Y), 0, Mip.IndirectionDimensions.Y - 1),
		FMath::Clamp(FMath::FloorToInt(Relative.Z / BrickSize.Z), 0, Mip.IndirectionDimensions.Z - 1));
	const FVector3f InBrick = (Relative - FVector3f(Brick) * BrickSize) / VoxelSize;
	const FIntVector Voxel(
		FMath::Clamp(FMath::RoundToInt(InBrick.X), 0, DistanceField::BrickSize - 1),
		FMath::Clamp(FMath::RoundToInt(InBrick.Y), 0, DistanceField::BrickSize - 1),
		FMath::Clamp(FMath::RoundToInt(InBrick.Z), 0, DistanceField::BrickSize - 1));
	const int32 TableEntries = Mip.IndirectionDimensions.X * Mip.IndirectionDimensions.Y * Mip.IndirectionDimensions.Z;
	const uint32* Table = reinterpret_cast<const uint32*>(Data.AlwaysLoadedMip.GetData());
	const uint32 Entry = Table[(Brick.Z * Mip.IndirectionDimensions.Y + Brick.Y) * Mip.IndirectionDimensions.X + Brick.X];
	const float LocalToVolumeScale = 1.0f / Bounds.GetExtent().GetMax();
	const float Far = (Mip.DistanceFieldToVolumeScaleBias.X + Mip.DistanceFieldToVolumeScaleBias.Y) / LocalToVolumeScale;
	if (Entry == DistanceField::InvalidBrickIndex)
	{
		return Far;
	}
	constexpr int32 BrickBytes = DistanceField::BrickSize * DistanceField::BrickSize * DistanceField::BrickSize;
	const uint8 Quantized = Data.AlwaysLoadedMip[TableEntries * sizeof(uint32) + Entry * BrickBytes +
		(Voxel.Z * DistanceField::BrickSize + Voxel.Y) * DistanceField::BrickSize + Voxel.X];
	const float VolumeDistance = Quantized / 255.0f * Mip.DistanceFieldToVolumeScaleBias.X + Mip.DistanceFieldToVolumeScaleBias.Y;
	return VolumeDistance / LocalToVolumeScale;
}

bool FMkCarveBoxesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace MattekarMeshRepresentation;
	// A room in the slab's +X edge, mirrored by earth in its -X edge. The sign vote reads a point as
	// solid only where enough faces lie within its band, so both sit a metre from a side and the top.
	const FVector3f Room(400.0f, 0.0f, -100.0f);
	const FVector3f Earth(-400.0f, 0.0f, -100.0f);
	FCarveBox Box;
	Box.Center = FVector3f(390.0f, 0.0f, -150.0f);
	Box.HalfExtent = FVector3f(90.0f, 150.0f, 110.0f);
	TestTrue(TEXT("Inside a carve box is negative"), CarveBoxSignedDistance(Box, Room) < 0.0f);
	TestTrue(TEXT("Outside a carve box is positive"), CarveBoxSignedDistance(Box, Earth) > 0.0f);
	FCarveBox Turned;
	Turned.Center = FVector3f(0.0f, 0.0f, -100.0f);
	Turned.HalfExtent = FVector3f(300.0f, 50.0f, 140.0f);
	Turned.Rotation = FQuat4f(FVector3f::UpVector, UE_HALF_PI);
	TestTrue(TEXT("A turned box carves along its own axes"),
		CarveBoxSignedDistance(Turned, FVector3f(0.0f, 250.0f, -100.0f)) < 0.0f &&
		CarveBoxSignedDistance(Turned, FVector3f(250.0f, 0.0f, -100.0f)) > 0.0f);

	if (!IsRuntimeDistanceFieldGenerationEnabled())
	{
		AddWarning(TEXT("ac.RuntimeDistanceFields is off: the field checks are skipped"));
		return true;
	}
	// A closed slab, as terrain builds it: solid from 4 m down to its top at 0.
	TArray<FVector3f> Positions;
	TArray<uint32> Indices;
	AddClosedBox(FVector3f(-500.0f, -500.0f, -400.0f), FVector3f(500.0f, 500.0f, 0.0f), Positions, Indices);
	FRuntimeMeshGeometry Slab;
	Slab.Positions = Positions;
	Slab.Indices = Indices;
	// Half resolution keeps the two builds quick; the coarsest mip's voxels stay well inside the margins.
	constexpr float ResolutionScale = 0.5f;
	FDistanceFieldVolumeData Solid;
	if (!TestTrue(TEXT("The slab's field builds"), GenerateStaticMeshDistanceField(Slab, ResolutionScale, Solid).bGenerated))
	{
		return false;
	}
	TestTrue(TEXT("Before carving, the room's place is solid"), SampleCoarseDistance(Solid, Room) < 0.0f);
	TestTrue(TEXT("Before carving, the earth is solid"), SampleCoarseDistance(Solid, Earth) < 0.0f);
	TestTrue(TEXT("Above the slab is open"), SampleCoarseDistance(Solid, FVector3f(0.0f, 0.0f, 60.0f)) > 0.0f);

	// A room inside it: its volume opens, the earth beside it stays solid.
	const TArray<FCarveBox> Boxes = {Box};
	FRuntimeMeshGeometry Carved = Slab;
	Carved.CarveBoxes = Boxes;
	FDistanceFieldVolumeData CarvedField;
	if (!TestTrue(TEXT("The carved field builds"), GenerateStaticMeshDistanceField(Carved, ResolutionScale, CarvedField).bGenerated))
	{
		return false;
	}
	TestTrue(TEXT("The carved room is open"), SampleCoarseDistance(CarvedField, Room) > 0.0f);
	TestTrue(TEXT("Earth away from the room stays solid"), SampleCoarseDistance(CarvedField, Earth) < 0.0f);
	TestTrue(TEXT("Carving never closes open space"), SampleCoarseDistance(CarvedField, FVector3f(0.0f, 0.0f, 60.0f)) > 0.0f);

	// The boxes are a build input: they key a different entry only when present.
	FRuntimeMeshGeometry Empty = Slab;
	Empty.CarveBoxes = TConstArrayView<FCarveBox>();
	TestEqual(TEXT("No boxes hash like the default"),
		ComputeMeshRepresentationHash(Empty, 1.0f), ComputeMeshRepresentationHash(Slab, 1.0f));
	TestNotEqual(TEXT("Carving keys a different entry"),
		ComputeMeshRepresentationHash(Carved, 1.0f), ComputeMeshRepresentationHash(Slab, 1.0f));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
