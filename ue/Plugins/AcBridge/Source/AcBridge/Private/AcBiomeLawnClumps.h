#pragma once

#include "AcBiomeDressingArtifact.h"
#include "UObject/SoftObjectPath.h"

class FAcBiomeGroundFields;
class UStaticMesh;

/**
 * Lawn clumps (ADR 0049): broad, low tufts of fine-grass blades that read as a carpet with a
 * fraction of the instances. A region's `<kit>.clump_share` field draws that share of the
 * meadow's or the lawn's grass with one of these meshes instead of the species' own; the
 * placement, its kit admission and its shape fields are unchanged.
 */
namespace AcBiomeLawnClumps
{
inline constexpr int32 Variants = 3;

/** The kit's `clump_share` channel when it draws clumps (the meadow, the lawn), else empty. */
FString ShareChannel(const FString& KitKey);
/** Whether any kit's clump channel is declared, so a steered block should load the meshes. */
bool DeclaresAnyShare(const FAcBiomeGroundFields& Fields);
/** Whether a grass placement of this species may draw as a clump. */
bool IsClumpSpecies(const FString& SpeciesKey);
/** The variant (0..Variants-1) a placement with this key draws at `Share`, or INDEX_NONE. */
int32 Choose(const FAcBiomeDigest& PlacementKey, double Share);
FSoftObjectPath MeshPath(int32 Variant);
/** The loaded clump mesh, or null when it is not resident (the caller keeps the species mesh). */
UStaticMesh* Mesh(int32 Variant);
}
