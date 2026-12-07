#pragma once

#include "AcBiomeDressingArtifact.h"
#include "Containers/StaticArray.h"

/**
 * Short-grass variants (ADR 0049 `coverage.<variant>_share`). The compact coverage's short grass
 * draws in world-absolute stands of the dense, spreading and bent grass meshes. A stand is a cell
 * of a warped 8 m lattice; its hash picks the variant by the shares at the placement, so a share
 * is the expected fraction of the grass drawn in that variant's stands. Presentation only: the
 * placement's admission, transform, quality rank and wear are those of `species/short-grass`.
 */
namespace AcBiomeCoverageVariants
{
inline constexpr int32 Variants = 3;

/** The variant's species key: its mesh is the profile's binding for that key. */
const TCHAR* SpeciesKey(int32 Variant);
/** The variant's `coverage.<variant>_share` field, in shares of 256. */
const TCHAR* ShareChannel(int32 Variant);
/** The variant (0..Variants-1) of the stand holding this placement at these AC-absolute
 *  centimetres, or INDEX_NONE for the plain short grass. Shares are fractions; a total above 1
 *  leaves no plain grass. */
int32 Choose(const FAcBiomeDigest& PlacementKey, double Xcm, double Ycm,
	const TStaticArray<double, Variants>& Shares);
}
