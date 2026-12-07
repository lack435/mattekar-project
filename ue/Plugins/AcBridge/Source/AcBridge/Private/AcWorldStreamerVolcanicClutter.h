#pragma once

#include "CoreTypes.h"
#include "UObject/NameTypes.h"

class AActor;
class UStaticMesh;
struct FAcVolcanicGroundEnvelope;

namespace AcTerrainMeshRep
{
	struct FTerrainLandblockGeometry;
}

namespace AcVolcanicAshClutter
{
	inline const FName ComponentTag(TEXT("AcVolcanicAshClutter"));
	constexpr int32 MeshCount = 6;

	// Pure eligibility helper (unit-tested in AcVolcanicTerrainPolicyTests.cpp).
	// Returns: -1 = ineligible, 0 = scree patch, 1 = scoria stone cluster, 2 = crust slab.
	int32 SelectClutterKind(uint8 BaseType, uint8 OverlayType, float Share, float RoadWeight,
		float NormalZ, float EllipseDistSq, float KindRoll);

	// Load the 6 low-profile volcanic ash clutter static meshes (gracefully leaves null entries if absent).
	void LoadPrototypes(TArray<TObjectPtr<UStaticMesh>>& OutMeshes);

	// Deterministically populate low-profile ankle-high basalt/scoria clutter HISMs on a volcanic terrain actor.
	void Realize(AActor* Owner, uint32 LandblockWord, int32 LbX, int32 LbY,
		const FAcVolcanicGroundEnvelope& Envelope,
		const AcTerrainMeshRep::FTerrainLandblockGeometry& Geometry,
		const TArray<uint8>& ControlIdx, const TArray<uint8>& ControlWt,
		int32 ControlResolution, int32 BytesPerTexel,
		const TArray<TObjectPtr<UStaticMesh>>& Prototypes, bool bVisible);
}
