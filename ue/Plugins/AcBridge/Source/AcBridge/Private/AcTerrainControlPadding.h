#pragma once

#include "Containers/Array.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"

// Copy the center, an edge, or a corner of a control plane into its padded texture.
// Missing neighbours repeat the center's nearest edge, including every texel of a wide gutter.
static void CopyTerrainControlSection(TArray<uint8>& Destination, const TArray<uint8>& Source,
	int32 Resolution, int32 BytesPerTexel, int32 Padding, int32 NeighborX, int32 NeighborY,
	bool bHaveNeighbor)
{
	const int32 Size = Resolution + 2 * Padding;
	const int32 BeginX = NeighborX < 0 ? 0 : (NeighborX > 0 ? Padding + Resolution : Padding);
	const int32 BeginY = NeighborY < 0 ? 0 : (NeighborY > 0 ? Padding + Resolution : Padding);
	const int32 Width = NeighborX == 0 ? Resolution : Padding;
	const int32 Height = NeighborY == 0 ? Resolution : Padding;
	for (int32 Y = BeginY; Y < BeginY + Height; ++Y)
	{
		for (int32 X = BeginX; X < BeginX + Width; ++X)
		{
			const int32 SourceX = FMath::Clamp(X - Padding -
				(bHaveNeighbor ? NeighborX * Resolution : 0), 0, Resolution - 1);
			const int32 SourceY = FMath::Clamp(Y - Padding -
				(bHaveNeighbor ? NeighborY * Resolution : 0), 0, Resolution - 1);
			FMemory::Memcpy(Destination.GetData() + (static_cast<int64>(Y) * Size + X) * BytesPerTexel,
				Source.GetData() + (static_cast<int64>(SourceY) * Resolution + SourceX) * BytesPerTexel,
				BytesPerTexel);
		}
	}
}
