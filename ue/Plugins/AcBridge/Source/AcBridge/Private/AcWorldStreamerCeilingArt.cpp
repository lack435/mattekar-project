#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#include "AcVegetationWind.h"
#include "AcVegetationWindDomain.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "Util/AcFrameMath.h"

// World art hung from a building's ceiling keeps out of the wind (#9010). An open porch is no EnvCell, so a web across its
// corner is an outdoor object and the room rule (AcEnvCellEnclosure) never sees it. The baked sky coverage cannot
// answer either: it counts tree canopies as roofs. This asks the block's building shells alone.

/** How far a hung piece's top may sit below the ceiling, and how far it may poke into it. */
static constexpr double CeilingGapCm = 50.0;
static constexpr double CeilingOverlapCm = 25.0;
/** A piece this close to the terrain stands on it: a fern whose fronds brush an eave still sways. */
static constexpr double GroundClearanceCm = 50.0;

static bool MeetsCeiling(const FBox& Art, UStaticMeshComponent& Shell)
{
	const FVector Centre = Art.GetCenter();
	const FVector Top(Centre.X, Centre.Y, Art.Max.Z + CeilingGapCm);
	const FBox ShellBox = Shell.Bounds.GetBox();
	if (!ShellBox.IsInsideXY(Centre) || Centre.Z > ShellBox.Max.Z || Top.Z < ShellBox.Min.Z)
	{
		return false;
	}
	FHitResult Hit;
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(AcCeilingArt), /*bTraceComplex=*/true);
	return Shell.LineTraceComponent(Hit, Centre, Top, Query) &&
		Hit.ImpactPoint.Z >= Art.Max.Z - CeilingOverlapCm;
}

void UAcWorldStreamer::ShelterCeilingArt(FAcPendingSceneBuild& Pending, uint32 LandblockWord,
	const FAcScenePlacement& Placement, UStaticMeshComponent& Mesh) const
{
	// A legacy manifest has no ids (zero), so its props cannot be told from its buildings.
	if (Placement.PlacementId == 0)
	{
		return;
	}
	// The top two bits of a placement id are its source: 0 is a building, and a block's buildings come first.
	if ((Placement.PlacementId >> 30) == 0)
	{
		Pending.BuildingShells.Add(&Mesh);
		return;
	}
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	const FStaticMeshRenderData* RenderData = Asset ? Asset->GetRenderData() : nullptr;
	if (!VegetationWind || Pending.BuildingShells.IsEmpty() || !RenderData)
	{
		return;
	}
	// A banner fixed to the outside of a building can meet its eaves. Only a room shelters cloth.
	const FString MeshPath = Asset->GetPathName();
	if (!AcVegetationWind::IsWindFamily(MeshPath) || AcVegetationWind::IsHangingCloth(MeshPath))
	{
		return;
	}
	// The mesh's own bounds, before any extension the wind asks for.
	const FBox Art = RenderData->Bounds.GetBox().TransformBy(Mesh.GetComponentTransform());
	const FVector AcCm = FVector(
		((LandblockWord >> 8) & 0xFF) * AcUtil::AcLandblockMeters + Placement.AcPos.X,
		(LandblockWord & 0xFF) * AcUtil::AcLandblockMeters + Placement.AcPos.Y,
		Placement.AcPos.Z) * AcUtil::AcToUe;
	const double BottomCm = AcCm.Z + Art.Min.Z - Mesh.GetComponentLocation().Z;
	float GroundCm = 0.0f;
	if (!GetTerrainHeightAtAcCm(AcCm.X, AcCm.Y, GroundCm) || BottomCm - GroundCm < GroundClearanceCm)
	{
		return;
	}
	for (const TWeakObjectPtr<UStaticMeshComponent>& Shell : Pending.BuildingShells)
	{
		if (Shell.IsValid() && MeetsCeiling(Art, *Shell))
		{
			VegetationWind->AddCeilingArt(Mesh);
			return;
		}
	}
}
