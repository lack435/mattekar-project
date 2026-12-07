#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"

struct FAcEnvCell;
struct FProcMeshSection;

namespace AcExcavatedPassageMesh
{
enum class ELowerFit : uint8 { None, Ramp, Landing, Crossing, Elbow, ElbowToConnector, Straight };

/** A fitted mouth and its short connector share a sculpt in BayFrame (identity for the mouth). */
TArray<FProcMeshSection> Build(const FAcEnvCell& Cell, bool bBend, const FTransform* BayFrame = nullptr, bool bDescent = false,
	ELowerFit LowerFit = ELowerFit::None);
TArray<FProcMeshSection> BuildApproach(const FAcEnvCell& Cell, const FTransform& EntranceFrame);
TArray<FProcMeshSection> BuildChamber(const FAcEnvCell& Cell, const FTransform& EntranceFrame);

/** The large chamber's outgoing socket, in its entrance frame. */
FTransform ChamberMouthFrame();

struct FRoofTile
{
	const FAcEnvCell* Cell = nullptr;
	FTransform Frame{FTransform::Identity};
};

double ChamberRoofHeight(const FVector& Native);
TArray<FProcMeshSection> BuildChamberRoots(TConstArrayView<FRoofTile> Tiles, const FTransform& Frame);

/** Encode the same metric rock and tread field on both sides of an admitted portal. */
void ApplyMouthChart(TArray<FProcMeshSection>& Levels, const FTransform& CellToMouth);
} // namespace AcExcavatedPassageMesh
