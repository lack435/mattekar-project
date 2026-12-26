#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarMeshRepresentation.h"

#include "DistanceFieldAtlas.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkKeepCreasesOpenTest,
	"Mattekar.MeshRepresentation.KeepCreasesOpen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A mip's local-space distance at a point, interpolated between voxels as the renderer reads it. MipData is that mip's own.
static float SampleMipDistance(const FDistanceFieldVolumeData& Data, const FSparseDistanceFieldMip& Mip, const uint8* MipData,
	const FVector3f& Local)
{
	const FVector3f VirtualVoxels = FVector3f(Mip.IndirectionDimensions * DistanceField::UniqueDataBrickSize);
	const FVector3f Texel = Data.LocalSpaceMeshBounds.GetSize() /
		(VirtualVoxels - FVector3f(2 * DistanceField::MeshDistanceFieldObjectBorder));
	const FBox3f Volume = Data.LocalSpaceMeshBounds.ExpandBy(Texel);
	const FVector3f Voxel = (Local - Volume.Min) / (Volume.GetSize() / VirtualVoxels);
	const FIntVector Brick(FMath::FloorToInt(Voxel.X) / DistanceField::UniqueDataBrickSize,
		FMath::FloorToInt(Voxel.Y) / DistanceField::UniqueDataBrickSize, FMath::FloorToInt(Voxel.Z) / DistanceField::UniqueDataBrickSize);
	const float LocalToVolumeScale = 1.0f / Data.LocalSpaceMeshBounds.GetExtent().GetMax();
	const uint32* Table = reinterpret_cast<const uint32*>(MipData);
	const uint32 Entry = Table[(Brick.Z * Mip.IndirectionDimensions.Y + Brick.Y) * Mip.IndirectionDimensions.X + Brick.X];
	if (Entry == DistanceField::InvalidBrickIndex)
	{
		return (Mip.DistanceFieldToVolumeScaleBias.X + Mip.DistanceFieldToVolumeScaleBias.Y) / LocalToVolumeScale;
	}
	const uint8* Values = MipData + sizeof(uint32) * Mip.IndirectionDimensions.X * Mip.IndirectionDimensions.Y *
		Mip.IndirectionDimensions.Z + Entry * DistanceField::BrickSize * DistanceField::BrickSize * DistanceField::BrickSize;
	const FVector3f InBrick = Voxel - FVector3f(Brick * DistanceField::UniqueDataBrickSize);
	const FIntVector Base(FMath::FloorToInt(InBrick.X), FMath::FloorToInt(InBrick.Y), FMath::FloorToInt(InBrick.Z));
	const FVector3f Fraction = InBrick - FVector3f(Base);
	float Quantized = 0.0f;
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const FIntVector Offset(Corner & 1, (Corner >> 1) & 1, Corner >> 2);
		const FIntVector Node = Base + Offset;
		Quantized += Values[(Node.Z * DistanceField::BrickSize + Node.Y) * DistanceField::BrickSize + Node.X] *
			(Offset.X ? Fraction.X : 1.0f - Fraction.X) * (Offset.Y ? Fraction.Y : 1.0f - Fraction.Y) *
			(Offset.Z ? Fraction.Z : 1.0f - Fraction.Z);
	}
	return (Quantized / 255.0f * Mip.DistanceFieldToVolumeScaleBias.X + Mip.DistanceFieldToVolumeScaleBias.Y) / LocalToVolumeScale;
}

bool FMkKeepCreasesOpenTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace MattekarMeshRepresentation;
	if (!IsRuntimeDistanceFieldGenerationEnabled())
	{
		AddWarning(TEXT("ac.RuntimeDistanceFields is off: nothing builds"));
		return true;
	}

	// Ground as a closed slab: down to a crease, up to a ridge at X = 500, down again. The crease is off the voxel grid of
	// both levels, where interpolation fills it in.
	constexpr float CreaseX = -487.5f;
	const FVector2f Profile[4] = {{-1000.0f, 500.0f}, {CreaseX, 0.0f}, {500.0f, 500.0f}, {1000.0f, 0.0f}};
	constexpr float Floor = -400.0f;
	constexpr float HalfWidth = 1000.0f;
	TArray<FVector3f> Positions;
	TArray<uint32> Indices;
	const auto AddQuad = [&](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D, const FVector3f& Outward)
	{
		const uint32 Base = Positions.Num();
		Positions.Append({A, B, C, D});
		if (FVector3f::DotProduct(FVector3f::CrossProduct(B - C, A - C), Outward) > 0.0f)
		{
			Indices.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 3});
		}
		else
		{
			Indices.Append({Base, Base + 2, Base + 1, Base, Base + 3, Base + 2});
		}
	};
	for (int32 Segment = 0; Segment < 3; ++Segment)
	{
		const FVector2f A = Profile[Segment];
		const FVector2f B = Profile[Segment + 1];
		AddQuad({A.X, -HalfWidth, A.Y}, {B.X, -HalfWidth, B.Y}, {B.X, HalfWidth, B.Y}, {A.X, HalfWidth, A.Y}, FVector3f::UpVector);
		AddQuad({A.X, -HalfWidth, Floor}, {B.X, -HalfWidth, Floor}, {B.X, HalfWidth, Floor}, {A.X, HalfWidth, Floor}, FVector3f::DownVector);
		for (const float Side : {-1.0f, 1.0f})
		{
			AddQuad({A.X, Side * HalfWidth, A.Y}, {B.X, Side * HalfWidth, B.Y}, {B.X, Side * HalfWidth, Floor},
				{A.X, Side * HalfWidth, Floor}, {0.0f, Side, 0.0f});
		}
	}
	TArray<FVector3f> SurfacePositions;
	TArray<uint32> SurfaceIndices;
	for (int32 Segment = 0; Segment < 3; ++Segment)
	{
		// Each segment added its top, its floor and two sides, four corners each.
		const uint32 Base = SurfacePositions.Num();
		SurfacePositions.Append(Positions.GetData() + Segment * 16, 4);
		SurfaceIndices.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 3});
	}
	for (const FVector2f& End : {Profile[0], Profile[3]})
	{
		AddQuad({End.X, -HalfWidth, End.Y}, {End.X, HalfWidth, End.Y}, {End.X, HalfWidth, Floor}, {End.X, -HalfWidth, Floor},
			{End.X, 0.0f, 0.0f});
	}

	FRuntimeMeshGeometry Ground;
	Ground.Positions = Positions;
	Ground.Indices = Indices;
	// Coarse enough to build fast; the coarsest voxels are then about a metre across.
	constexpr float ResolutionScale = 0.2f;
	FDistanceFieldVolumeData Filled;
	FDistanceFieldVolumeData Corrected;
	if (!TestTrue(TEXT("Both fields build"), GenerateStaticMeshDistanceField(Ground, ResolutionScale, Filled).bGenerated &&
		GenerateStaticMeshDistanceField(Ground, ResolutionScale, Corrected).bGenerated))
	{
		return false;
	}
	KeepCreasesOpen(Corrected, SurfacePositions, SurfaceIndices);

	const uint8* FilledMips = static_cast<const uint8*>(Filled.StreamableMips.LockReadOnly());
	const uint8* CorrectedMips = static_cast<const uint8*>(Corrected.StreamableMips.LockReadOnly());
	for (const int32 MipIndex : {1, DistanceField::NumMips - 1})
	{
		const FSparseDistanceFieldMip& Mip = Corrected.Mips[MipIndex];
		const bool bStreamed = MipIndex < DistanceField::NumMips - 1;
		const uint8* FilledMip = bStreamed ? FilledMips + Filled.Mips[MipIndex].BulkOffset : Filled.AlwaysLoadedMip.GetData();
		const uint8* CorrectedMip = bStreamed ? CorrectedMips + Mip.BulkOffset : Corrected.AlwaysLoadedMip.GetData();
		// One quantization step of the encoded band.
		const float Step = Mip.DistanceFieldToVolumeScaleBias.X / 255.0f * Corrected.LocalSpaceMeshBounds.GetExtent().GetMax();
		float DeepestFilled = 0.0f;
		float DeepestCorrected = 0.0f;
		for (float Y = -600.0f; Y <= 600.0f; Y += 50.0f)
		{
			const FVector3f Crease(CreaseX, Y, 0.0f);
			DeepestFilled = FMath::Min(DeepestFilled, SampleMipDistance(Filled, Filled.Mips[MipIndex], FilledMip, Crease));
			DeepestCorrected = FMath::Min(DeepestCorrected, SampleMipDistance(Corrected, Mip, CorrectedMip, Crease));
		}
		TestTrue(FString::Printf(TEXT("Mip %d: the plain field fills the crease in (%.1f cm, step %.1f)"), MipIndex, DeepestFilled, Step),
			DeepestFilled < -2.0f * Step);
		TestTrue(FString::Printf(TEXT("Mip %d: the corrected one keeps it open (%.1f cm)"), MipIndex, DeepestCorrected),
			DeepestCorrected > -Step);
		for (const FVector3f& Elsewhere : {FVector3f(6.25f, 0.0f, 250.0f), FVector3f(500.0f, 0.0f, 500.0f),
			FVector3f(750.0f, 0.0f, 250.0f), FVector3f(CreaseX, 0.0f, -300.0f)})
		{
			TestEqual(*FString::Printf(TEXT("Mip %d: slope, ridge and floor keep their values (X %.0f)"), MipIndex, Elsewhere.X),
				SampleMipDistance(Corrected, Mip, CorrectedMip, Elsewhere),
				SampleMipDistance(Filled, Filled.Mips[MipIndex], FilledMip, Elsewhere), 0.01f);
		}
	}
	TestTrue(TEXT("The full detail level is not touched"),
		FMemory::Memcmp(FilledMips + Filled.Mips[0].BulkOffset, CorrectedMips + Corrected.Mips[0].BulkOffset, Filled.Mips[0].BulkSize) == 0);
	Filled.StreamableMips.Unlock();
	Corrected.StreamableMips.Unlock();
	return true;
}

#endif
