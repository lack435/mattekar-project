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
	if (VoxelSize.X <= 0.0f || VoxelSize.Y <= 0.0f || VoxelSize.Z <= 0.0f)
	{
		return;
	}
	const FVector3f Origin = MeshBounds.Min - VoxelSize * static_cast<float>(DistanceField::MeshDistanceFieldObjectBorder);
	// Step at half a voxel along every axis, so tall slopes and vertical corners never skip a Z cell while flat ground
	// ignores a thin Z grid.
	const auto EdgeSteps = [&VoxelSize](const FVector3f& Edge)
	{
		return (Edge / VoxelSize).Size() * 2.0f;
	};
	// The quantized value of the surface. Flat ground reads within half a step of it, by rounding alone.
	const float Surface = -Mip.DistanceFieldToVolumeScaleBias.Y / Mip.DistanceFieldToVolumeScaleBias.X * 255.0f;
	constexpr float Rounding = 0.5f;

	// Neighbouring bricks each store the voxels on their common face, so the raises are kept per voxel of the mip.
	// Allocated lazily as quantized step counts so blocks without creases pay zero memory.
	const auto NodeIndex = [&NodeCounts](const FIntVector& Node)
	{
		return (Node.Z * NodeCounts.Y + Node.Y) * NodeCounts.X + Node.X;
	};
	TArray<uint8> Raises;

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
		if (Raises.IsEmpty())
		{
			Raises.SetNumZeroed(NodeCounts.X * NodeCounts.Y * NodeCounts.Z);
		}
		const uint8 RaiseSteps = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Surface - Value), 1, 255));
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			uint8& Raise = Raises[NodeIndex(Cell + FIntVector(Corner & 1, (Corner >> 1) & 1, Corner >> 2))];
			Raise = FMath::Max(Raise, RaiseSteps);
		}
	};
	for (int32 Triangle = 0; Triangle + 2 < Indices.Num(); Triangle += 3)
	{
		const FVector3f A = Positions[Indices[Triangle]];
		const FVector3f AlongB = Positions[Indices[Triangle + 1]] - A;
		const FVector3f AlongC = Positions[Indices[Triangle + 2]] - A;
		const float MaxEdgeSteps = FMath::Max3(EdgeSteps(AlongB), EdgeSteps(AlongC), EdgeSteps(AlongB - AlongC));
		const int32 Steps = FMath::Max(1, FMath::CeilToInt(MaxEdgeSteps));
		for (int32 StepB = 0; StepB <= Steps; ++StepB)
		{
			for (int32 StepC = 0; StepB + StepC <= Steps; ++StepC)
			{
				Sample(A + (AlongB * static_cast<float>(StepB) + AlongC * static_cast<float>(StepC)) / static_cast<float>(Steps));
			}
		}
	}
	if (Raises.IsEmpty())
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
			if (const uint8 Raise = Raises[NodeIndex(Brick * Unique + Local)]; Raise > 0)
			{
				Values[Voxel] = static_cast<uint8>(FMath::Min<int32>(Values[Voxel] + Raise, 255));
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
		// Concave creases fill in from trilinear interpolation at every detail level, including Mip 0 on steep slopes (#9739, #9898).
		const int64 StreamedBytes = DistanceField.StreamableMips.GetBulkDataSize();
		if (StreamedBytes > 0)
		{
			if (uint8* Streamed = static_cast<uint8*>(DistanceField.StreamableMips.Lock(LOCK_READ_WRITE)))
			{
				for (int32 MipIndex = 0; MipIndex < DistanceField::NumMips - 1; ++MipIndex)
				{
					const FSparseDistanceFieldMip& Mip = DistanceField.Mips[MipIndex];
					if (Mip.BulkSize > 0 && static_cast<int64>(Mip.BulkOffset) + Mip.BulkSize <= StreamedBytes)
					{
						OpenMipCreases(Streamed + Mip.BulkOffset, Mip, DistanceField.LocalSpaceMeshBounds, Positions, Indices);
					}
				}
			}
			DistanceField.StreamableMips.Unlock();
		}
		if (!DistanceField.AlwaysLoadedMip.IsEmpty())
		{
			OpenMipCreases(DistanceField.AlwaysLoadedMip.GetData(), DistanceField.Mips[DistanceField::NumMips - 1],
				DistanceField.LocalSpaceMeshBounds, Positions, Indices);
		}
	}
}
