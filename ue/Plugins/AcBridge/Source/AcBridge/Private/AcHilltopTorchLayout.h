#pragma once

#include "AcAncientSanctuary.h"
#include "Math/Box.h"
#include "Math/Transform.h"

namespace AcHilltopTorchLayout
{
inline FBox RoomBounds()
{
	return FBox(FVector(-608.4, -2276, -634.5), FVector(608.4, -493.85, -80));
}

inline FTransform Mount(int32 Index)
{
	const bool bEast = (Index & 1) != 0;
	if (!AcAncientSanctuary::IsTrialEnabled())
	{
		return FTransform(FRotator(0, bEast ? 90 : -90, 0), FVector(bEast ? 606 : -606,
			Index < 2 ? -1000 : -1800, -424.5));
	}
	// Mount on plain wall bays symmetrical about the centre roundel (-1385), clear of
	// the five high roundels (-585, -985, -1385, -1785, -2185), with backplate flush at +-608.
	return FTransform(FRotator(0, bEast ? 90 : -90, 0), FVector(bEast ? 608 : -608,
		Index < 2 ? -785 : -1985, -424.5));
}

inline FBox Clearance(int32 Index)
{
	const FVector Origin = Mount(Index).GetTranslation();
	const double Direction = Origin.X < 0 ? 1 : -1;
	return FBox(Origin + FVector(FMath::Min(0.0, Direction * 60), -35, -15),
		Origin + FVector(FMath::Max(0.0, Direction * 60), 35, 100));
}

inline uint8 Unblocked(uint8 Mask, const FBox& Obstacle)
{
	for (int32 Index = 0; Index < 4; ++Index)
	{
		if (Clearance(Index).Intersect(Obstacle)) { Mask &= ~(1 << Index); }
	}
	return Mask;
}

// Two consecutive clear samples enable a mount; one occupied sample withdraws it.
inline uint8 StableMask(uint8 Clear, uint8& PreviousClear)
{
	const uint8 Result = Clear & PreviousClear;
	PreviousClear = Clear;
	return Result;
}
}
