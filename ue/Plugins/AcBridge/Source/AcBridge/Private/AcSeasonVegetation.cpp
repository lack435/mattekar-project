#include "Util/AcSeasonVegetation.h"

#include "AcPrimitiveDataSlots.h"
#include "AcSeasonDomain.h"
#include "AcWorldStreamer.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

void AcSeasonVegetation::FitGardenLotus(UStaticMeshComponent& Mesh, uint32 LandblockWord,
	uint32 PlacementId, const FVector& LocalMeters)
{
	const double Lift = GardenLotusLiftCm(LandblockWord, PlacementId, LocalMeters);
	if (Lift == 0.0 || !Mesh.GetStaticMesh() || Mesh.GetStaticMesh()->GetFName() != TEXT("SM_PinkLotus"))
	{
		return;
	}
	// Preserve the placement root. Only the visual child follows the authored water plane.
	AActor* Actor = Mesh.GetOwner();
	const FTransform Placement = Mesh.GetComponentTransform();
	USceneComponent* Anchor = NewObject<USceneComponent>(Actor);
	Anchor->SetMobility(EComponentMobility::Static);
	Actor->SetRootComponent(Anchor);
	Actor->SetActorTransform(Placement);
	Anchor->RegisterComponent();
	Mesh.SetupAttachment(Anchor);
	Mesh.SetRelativeTransform(FTransform(FVector(0.0, 0.0, Lift)));
}

void AcSeasonVegetation::FitLargeTwinTrunk(UStaticMeshComponent& Mesh, uint32 ModelId)
{
	// Only the shared 0251 mesh needs scaling. A native fallback already has the
	// larger dimensions. Keep the placement root and 0325's own collision cylinders.
	if (ModelId == LargeTwinTrunk)
	{
		if (const UStaticMesh* Asset = Mesh.GetStaticMesh();
			Asset && Asset->GetFName() == TEXT("temperate-twin-trunk-broadleaf"))
		{
			Mesh.SetWorldScale3D(Mesh.GetComponentScale() * 1.5);
		}
	}
}

// #8578: a watered deciduous tree keeps the seasons of its oasis, not of the dry country around it, which the Winter
// shelter treats as protected. The landblocks that keep their own climate outright (the tropical islands, the
// desert basin, the volcanic study) still keep these trees in leaf, except the Sho apple orchards, which have
// always followed their oasis.
bool AcSeasonVegetation::IsOasisDeciduous(const UAcWorldStreamer& Streamer, uint32 Word, uint32 Model,
	const FVector& Root)
{
	if (!IsWinterBroadleaf(Model))
	{
		return false;
	}
	if (Model != ShoAppleTree && UAcSeasonDomain::IsClimateProtectedLandblock(Word))
	{
		return false;
	}
	return Streamer.IsOasisRoot(Word, Root);
}

// An oasis tree sheds its crown even where the watered grass carries only a trace of snow: the apple orchards,
// and every other bare-crown broadleaf on an oasis, such as the twin broadleaf in Uziz. Leave sand and paving at
// their sampled cover.
float AcSeasonVegetation::OasisWinterCover(const UAcWorldStreamer& Streamer, uint32 Word, uint32 Model,
	const FVector& Root, float Cover)
{
	if (Cover >= BareTreeRootCoverThreshold || !IsOasisDeciduous(Streamer, Word, Model, Root))
	{
		return Cover;
	}
	return BareTreeRootCoverThreshold;
}

// Each scenery component belongs to one landblock. Use its climate veto, not the
// snow load under a tree (which can vanish on a towpath or an orchard's paving).
// An oasis tree in a sheltered block turns as it sheds.
void AcSeasonVegetation::BindAutumnCrown(UStaticMeshComponent& Mesh, const UAcWorldStreamer& Streamer,
	uint32 LandblockWord, uint32 ModelId, bool bOasisRoot)
{
	// Select the wetland finish even in protected climates. The fork still follows normal crown admission.
	if (ModelId == OliveWeepingTree || ModelId == GoldenSwampTree)
	{
		Mesh.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::SpringPalette, 1.0f);
	}
	// Shrubs, flowers and bank plants change colour but never feed the canopy leaf-drift emitter.
	if (IsFloweringMound(ModelId) || IsGiantFlower(ModelId) || IsBankPlant(ModelId) || IsEarlyWildflower(ModelId))
	{
		Mesh.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::SpringPalette, Streamer.IsWinterClimateProtected(LandblockWord) ? 0.0f : 1.0f);
		return;
	}
	// The round saplings in each fir stand share the autumn palette.
	// Keep the composite out of bare winter mesh selection.
	const bool bMixedStand = ModelId == 0x02001C39 || ModelId == 0x02001C3A;
	const bool bCrown = IsWinterBroadleaf(ModelId) || bMixedStand;
	if (!bCrown && !IsWaterLily(ModelId))
	{
		return;
	}
	if ((bCrown && bOasisRoot) || !Streamer.IsWinterClimateProtected(LandblockWord))
	{
		Mesh.SetCustomPrimitiveDataFloat(bCrown ? AcPrimitiveDataSlots::AutumnCrown : AcPrimitiveDataSlots::WaterLilyAutumn, 1.0f);
	}
}
