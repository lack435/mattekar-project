#pragma once

#include "AcWorldStreamerTypes.h"

namespace AcEnvCellPatch
{
	FVector Along(const FVector& Normal);
	bool Read(const uint8* Data, int64 Size, int64& Cursor, TArray<FAcEnvCellPatch>& OutPatches, FString& OutError);

	/**
	 * The horizontal regions of a shape, derived from its patches by the rule the install used to apply to
	 * its polygons (ACEP v3/v4, before #4449): per slot, in slot order, every face level and facing one
	 * way at one height inside the 10 m tile, forming one complete convex outline. A floor (Kind 1) lies at the
	 * cell's floor; a ceiling (Kind 2) must cover the whole square. Pure and thread-safe.
	 *
	 * One deliberate difference: the install took a face's normal from its first three corners, so a face
	 * whose leading corners are collinear rejected its slot; its patch keeps the true plane, so it counts
	 * here. No installed shape had one (all 3,134 matched the install's regions when it still wrote them).
	 */
	TArray<FAcEnvCellRegion> Regions(const TArray<FAcEnvCellPatch>& Patches);
}
