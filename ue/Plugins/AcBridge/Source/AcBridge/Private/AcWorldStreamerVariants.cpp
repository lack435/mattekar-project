#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerRecords.h"
#include "AcWorldStreamerState.h"
#include "AcFormalGarden.h"
#include "AcPrimitiveDataSlots.h"
#include "AcAssetLibrary.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Util/AcMeshCollision.h"

void UAcWorldStreamer::RefreshGardenTrial()
{
	// A live A/B switch only invalidates blocks that use this kit. The usual
	// generation check waits for their replacement meshes before retirement.
	const bool bWeddingGardenTrial = AcFormalGarden::IsTrialEnabled();
	if (State().bWeddingGardenTrial != bWeddingGardenTrial)
	{
		State().bWeddingGardenTrial = bWeddingGardenTrial;
		State().StreamSteadyKey.bValid = false;
		TArray<uint32> Active;
		State().SceneActors.GetKeys(Active);
		for (const TPair<uint32, FAcPendingSceneBuild>& Pair : State().PendingSceneBuilds)
		{
			Active.Add(Pair.Key);
		}
		for (const uint32 Word : Active)
		{
			const TArray<FAcScenePlacement>* Placements = ResolveScenePlacements(Word);
			if (Placements && Placements->ContainsByPredicate([](const FAcScenePlacement& Piece)
			{
				return AcFormalGarden::HasVariants(Piece.ModelId);
			}))
			{
				State().SceneSetupMeshGenerations.Remove(Word);
				CancelPendingSceneObjects(Word);
			}
		}
	}
}

// Request the same variant during prefetch, incremental readiness checks and spawn.
TOptional<uint32> UAcWorldStreamer::PlacementVariant(uint32 LandblockWord,
	const FAcScenePlacement& Placement, const FAcGardenForms* Forms) const
{
	if (Forms && AcFormalGarden::HasVariants(Placement.ModelId))
	{
		return 1u + Forms->Pieces[0];
	}
	if (!AcWorldStreamerPrivate::IsWoodlandBroadleaf(Placement.ModelId))
	{
		return {};
	}
	return AcWorldStreamerPrivate::ChooseSceneryPlacementVariant(LandblockWord, Placement.ModelId,
		Placement.AcPos, Assets->GetStreamedSetupMeshVariantCount(Placement.ModelId));
}

// Prime the complete set once per row. The middle piece and both arms of a clipped
// hedge must all be available before the parent can be presented.
void UAcWorldStreamer::PrepareGarden(const TArray<FAcScenePlacement>& Placements,
	TArray<FAcGardenForms>* OutForms, bool& bAnyPending)
{
	// Prefetch can start immediately. Choose the row once its base meshes are ready.
	if ((OutForms && bAnyPending) || !AcFormalGarden::IsTrialEnabled()) { return; }
	TArray<uint32, TInlineAllocator<7>> Models;
	for (const FAcScenePlacement& Piece : Placements)
	{
		if (AcFormalGarden::HasVariants(Piece.ModelId) && !IsChangedModel(Piece.ModelId))
		{
			Models.AddUnique(Piece.ModelId);
			if (Piece.ModelId == AcFormalGarden::Corner)
			{
				Models.AddUnique(AcFormalGarden::Hedge);
			}
		}
	}
	for (const uint32 ModelId : Models)
	{
		const uint32 Count = Assets->GetStreamedSetupMeshVariantCount(ModelId);
		if (Count < 2) { continue; }
		if (OutForms)
		{
			AcFormalGarden::ChooseRow(Placements, ModelId, Count - 1u, *OutForms);
		}
		for (uint32 Variant = 1; Variant < Count; ++Variant)
		{
			bool bPending = false;
			ResolvePlacedMesh(ModelId, TOptional<uint32>(Variant), &bPending);
			bAnyPending |= bPending;
		}
	}
}

void UAcWorldStreamer::AttachHedgeSections(UStaticMeshComponent& Root, const FAcScenePlacement& Placement,
	const FAcGardenForms* Forms, uint32 LandblockWord, bool bDatPlacement)
{
	if (!Forms || (Placement.ModelId != AcFormalGarden::Hedge && Placement.ModelId != AcFormalGarden::Corner)
		|| Assets->GetStreamedSetupMeshVariantCount(Placement.ModelId) <= 1u)
	{
		return;
	}
	for (int32 Arm = 0; Arm < 4; ++Arm)
	{
		const uint32 Piece = Forms->Pieces[Arm + 1];
		UStaticMesh* Asset = ResolvePlacedMesh(AcFormalGarden::Hedge,
			TOptional<uint32>(Piece + 1u), nullptr);
		if (!Asset) { continue; }
		UStaticMeshComponent* Section = NewObject<UStaticMeshComponent>(Root.GetOwner());
		Section->SetupAttachment(&Root);
		Section->SetMobility(EComponentMobility::Static);
		Section->SetStaticMesh(Asset);
		Section->SetRelativeTransform(AcFormalGarden::HedgeSection(Placement.ModelId == AcFormalGarden::Corner, Arm));
		Section->bCastShadowAsTwoSided = true;
		AcWorldStreamerPrivate::ConfigureStaticModel(*Section, AcFormalGarden::Hedge);
		if (!bDatPlacement)
		{
			AcWorldStreamerPrivate::SelectStaticAmbient(*Asset, AcFormalGarden::Hedge, *Section, *Section,
				AcWorldStreamerPrivate::StaticPlaceOf(true, false));
			ApplySurfaceWeatherMaterials(Section, LandblockWord);
			// The entire clipped run owns one placement history, including after tier changes.
			JoinPlacementSnow(Root, *Section, false);
			const TArray<float>& Data = Root.GetCustomPrimitiveData().Data;
			if (Data.IsValidIndex(AcPrimitiveDataSlots::WinterAffinity))
			{
				Section->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, Data[AcPrimitiveDataSlots::WinterAffinity]);
			}
		}
		AcUtil::EnableCameraCollision(Section);
		Section->RegisterComponent();
	}
}
