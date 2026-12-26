#include "MattekarMeshRepresentation.h"

#include "Containers/Array.h"
#include "DistanceFieldAtlas.h"

namespace
{
	// One detail level of a distance field, read and written as its quantized voxels.
	class FMipVoxels final
	{
	public:
		FMipVoxels(uint8* Data, const FIntVector& InBrickCounts)
			: BrickCounts(InBrickCounts)
			, Table(reinterpret_cast<const uint32*>(Data))
			, Values(Data + sizeof(uint32) * InBrickCounts.X * InBrickCounts.Y * InBrickCounts.Z)
		{
		}

		// The voxels of the brick holding this cell, or null where the field stores none.
		uint8* FindBrick(const FIntVector& Brick) const
		{
			const uint32 Entry = Table[(Brick.Z * BrickCounts.Y + Brick.Y) * BrickCounts.X + Brick.X];
			return Entry == DistanceField::InvalidBrickIndex ? nullptr : Values + static_cast<SIZE_T>(Entry) * VoxelsPerBrick;
		}

		static constexpr int32 VoxelsPerBrick = DistanceField::BrickSize * DistanceField::BrickSize * DistanceField::BrickSize;

		const FIntVector BrickCounts;

	private:
		const uint32* Table = nullptr;
		uint8* Values = nullptr;
	};
}

static void OpenMipCreases(uint8* Data, const FSparseDistanceFieldMip& Mip, const FBox3f& MeshBounds,
	TConstArrayView<FVector3f> Positions, TConstArrayView<uint32> Indices)
{
	constexpr int32 Unique = DistanceField::UniqueDataBrickSize;
	constexpr int32 Side = DistanceField::BrickSize;
	const FIntVector BrickCounts(Mip.IndirectionDimensions);
	const FMipVoxels Voxels(Data, BrickCounts);
	const FIntVector CellCounts = BrickCounts * Unique;
	const FIntVector NodeCounts = CellCounts + FIntVector(1);
	const FVector3f VoxelSize = MeshBounds.GetSize() /
		FVector3f(CellCounts - FIntVector(2 * DistanceField::MeshDistanceFieldObjectBorder));
	const FVector3f Origin = MeshBounds.Min - VoxelSize * static_cast<float>(DistanceField::MeshDistanceFieldObjectBorder);
	const float SampleSpacing = 0.5f * FMath::Min(VoxelSize.X, VoxelSize.Y);
	// The quantized value of the surface. Flat ground reads within half a step of it, by rounding alone.
	const float Surface = -Mip.DistanceFieldToVolumeScaleBias.Y / Mip.DistanceFieldToVolumeScaleBias.X * 255.0f;
	constexpr float Rounding = 0.5f;

	// Neighbouring bricks each store the voxels on their common face, so the raises are kept per voxel of the mip.
	const auto NodeIndex = [&NodeCounts](const FIntVector& Node)
	{
		return (Node.Z * NodeCounts.Y + Node.Y) * NodeCounts.X + Node.X;
	};
	TArray<float> Raises;
	Raises.SetNumZeroed(NodeCounts.X * NodeCounts.Y * NodeCounts.Z);
	bool bAnyRaise = false;

	const auto Sample = [&](const FVector3f& Point)
	{
		const FVector3f Voxel = (Point - Origin) / VoxelSize;
		const FIntVector Cell(FMath::Clamp(FMath::FloorToInt(Voxel.X), 0, CellCounts.X - 1),
			FMath::Clamp(FMath::FloorToInt(Voxel.Y), 0, CellCounts.Y - 1), FMath::Clamp(FMath::FloorToInt(Voxel.Z), 0, CellCounts.Z - 1));
		const FIntVector Brick(Cell.X / Unique, Cell.Y / Unique, Cell.Z / Unique);
		const uint8* Values = Voxels.FindBrick(Brick);
		if (!Values)
		{
			return;
		}
		const FIntVector Local = Cell - Brick * Unique;
		const uint8* Base = Values + (Local.Z * Side + Local.Y) * Side + Local.X;
		const FVector3f Fraction = Voxel - FVector3f(Cell);
		const auto Row = [&Fraction](const uint8* At) { return FMath::Lerp<float>(At[0], At[1], Fraction.X); };
		const float Value = FMath::Lerp(FMath::Lerp(Row(Base), Row(Base + Side), Fraction.Y),
			FMath::Lerp(Row(Base + Side * Side), Row(Base + Side * Side + Side), Fraction.Y), Fraction.Z);
		if (Value >= Surface - Rounding)
		{
			return;
		}
		bAnyRaise = true;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			float& Raise = Raises[NodeIndex(Cell + FIntVector(Corner & 1, (Corner >> 1) & 1, Corner >> 2))];
			Raise = FMath::Max(Raise, Surface - Value);
		}
	};
	for (int32 Triangle = 0; Triangle + 2 < Indices.Num(); Triangle += 3)
	{
		const FVector3f A = Positions[Indices[Triangle]];
		const FVector3f AlongB = Positions[Indices[Triangle + 1]] - A;
		const FVector3f AlongC = Positions[Indices[Triangle + 2]] - A;
		const float LongestEdge = FMath::Max3(AlongB.Size(), AlongC.Size(), (AlongB - AlongC).Size());
		const int32 Steps = FMath::Max(1, FMath::CeilToInt(LongestEdge / SampleSpacing));
		for (int32 StepB = 0; StepB <= Steps; ++StepB)
		{
			for (int32 StepC = 0; StepB + StepC <= Steps; ++StepC)
			{
				Sample(A + (AlongB * static_cast<float>(StepB) + AlongC * static_cast<float>(StepC)) / static_cast<float>(Steps));
			}
		}
	}
	if (!bAnyRaise)
	{
		return;
	}

	for (int32 Index = 0; Index < BrickCounts.X * BrickCounts.Y * BrickCounts.Z; ++Index)
	{
		const FIntVector Brick(Index % BrickCounts.X, Index / BrickCounts.X % BrickCounts.Y, Index / (BrickCounts.X * BrickCounts.Y));
		uint8* Values = Voxels.FindBrick(Brick);
		if (!Values)
		{
			continue;
		}
		for (int32 Voxel = 0; Voxel < FMipVoxels::VoxelsPerBrick; ++Voxel)
		{
			const FIntVector Local(Voxel % Side, Voxel / Side % Side, Voxel / (Side * Side));
			if (const float Raise = Raises[NodeIndex(Brick * Unique + Local)]; Raise > 0.0f)
			{
				Values[Voxel] = static_cast<uint8>(FMath::Min(FMath::RoundToInt(Values[Voxel] + Raise), 255));
			}
		}
	}
}

namespace MattekarMeshRepresentation
{
	void KeepCreasesOpen(FDistanceFieldVolumeData& DistanceField, TConstArrayView<FVector3f> Positions, TConstArrayView<uint32> Indices)
	{
		if (!ensure(!DistanceField.CompressedStreamableMips.IsValid()))
		{
			return;
		}
		// The full level is as fine as the light needs. The next one is streamed, the coarsest always in memory.
		const FSparseDistanceFieldMip& Middle = DistanceField.Mips[1];
		const int64 StreamedBytes = DistanceField.StreamableMips.GetBulkDataSize();
		if (Middle.BulkSize > 0 && static_cast<int64>(Middle.BulkOffset) + Middle.BulkSize <= StreamedBytes)
		{
			uint8* Streamed = static_cast<uint8*>(DistanceField.StreamableMips.Lock(LOCK_READ_WRITE));
			OpenMipCreases(Streamed + Middle.BulkOffset, Middle, DistanceField.LocalSpaceMeshBounds, Positions, Indices);
			DistanceField.StreamableMips.Unlock();
		}
		if (!DistanceField.AlwaysLoadedMip.IsEmpty())
		{
			OpenMipCreases(DistanceField.AlwaysLoadedMip.GetData(), DistanceField.Mips[DistanceField::NumMips - 1],
				DistanceField.LocalSpaceMeshBounds, Positions, Indices);
		}
	}
}
