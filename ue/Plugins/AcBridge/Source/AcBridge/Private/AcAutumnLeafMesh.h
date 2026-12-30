#pragma once

#include "AcDriftGround.h"
#include "Containers/Array.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FAcTerrainGroundCoverage;
class FAcTownWearArtifact;
struct FProcMeshSection;

namespace AcAutumnLeafMesh
{
	inline const FName ComponentTag(TEXT("MattekarAutumnLeaves"));

	struct FCrownSeason
	{
		float Timing = 0.0f;
		float Copper = 0.52f;

		static FCrownSeason ForTree(FName Asset);
		bool UsesInstanceVariation() const;
		float LeafSupply(FVector2f Absolute, float HeightCm, float Variation) const;
	};

	struct FCrown
	{
		FVector2f Root{ForceInit};
		float Radius = 0.0f;
		FVector2f Downhill{ForceInit};
		float Supply = 1.0f;

		bool CanReachCell() const;
	};

	struct FSample
	{
		float Path = 0.0f;
		float Shelter = 0.0f;
		bool bLand = false;
		bool bTurf = false;
	};

	// The worker owns a copy of the nearby roots and the weather grid.
	struct FPatch : FAcDriftGround
	{
		FSample Samples[ControlSide + 1][ControlSide + 1]{};
		TArray<FCrown> Trees;
		bool bOrchard = false;
		TArray<FTransform> OrchardTrees;
		TSharedPtr<const FAcTerrainGroundCoverage> GroundCuts;
		TSharedPtr<const FAcTownWearArtifact> Wear;
		float WearStrength = 0.0f;
		uint32 Word = 0;
	};

	// Only the drift cards that survive the mesh budget can sound underfoot or scatter on spell impact.
	struct FContact
	{
		FVector3f Centre{ForceInit};
		float Radius = 0.0f;
		float Reveal = 0.0f;
		float Turn = 0.5f;
	};

	/**
	 * The patch's drift cards. bBedsOnly keeps just the compressed leaf beds, the same beds the full build places, for
	 * the far ring of the window where the loose leaves, details and fruit have already faded (#8636).
	 */
	TArray<FContact> Build(const FPatch& Patch, FProcMeshSection& OutMesh, bool bBedsOnly = false);
	float ScuffLevel(TConstArrayView<FContact> Contacts, FVector3f Feet, float Visible);
	float LitterLevel(TConstArrayView<FContact> Contacts, FVector3f Center, float RadiusCm, float Visible,
		float& OutTurn);
}
