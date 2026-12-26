#include "AcRigShadowDomain.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "SceneInterface.h"

CSV_DEFINE_CATEGORY(AcRigShadow, true);

static TAutoConsoleVariable<int32> CVarRigShadowPages(
	TEXT("ac.RigShadowPages"),
	1,
	TEXT("A creature, door or chest that holds still keeps its shadow map pages (#9677): 1 on (default), ")
	TEXT("0 redraws them every frame, as the engine does (for A/B)."),
	ECVF_Default);

// The renderer keeps the last pose beside the new one, so a change is drawn for a little longer than the frame it came in.
static constexpr int32 AcRigShadowRedrawFrames = 3;

static uint32 AcRigShadowMaterials(const USkeletalMeshComponent& Rig)
{
	uint32 Materials = 1;
	for (int32 Slot = 0; Slot < Rig.GetNumMaterials(); ++Slot)
	{
		Materials = HashCombineFast(Materials, GetTypeHash(Rig.GetMaterial(Slot)));
	}
	return Materials;
}

/** Asks the materials, not the component's relevance, which says nothing while their shaders compile. */
static bool AcRigShadowMaterialsMove(const USkeletalMeshComponent& Rig)
{
	for (int32 Slot = 0; Slot < Rig.GetNumMaterials(); ++Slot)
	{
		const UMaterialInterface* Material = Rig.GetMaterial(Slot);
		const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
		if (Material && (Material->IsMasked() || (Base && (Base->HasVertexPositionOffsetConnected() || Base->HasDisplacementConnected()))))
		{
			return true;
		}
	}
	return false;
}

void UAcRigShadowDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	BeforeSend = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddUObject(this, &UAcRigShadowDomain::RedrawChanged);
}

void UAcRigShadowDomain::Deinitialize()
{
	FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(BeforeSend);
	Rigs.Reset();
}

void UAcRigShadowDomain::Keep(USkeletalMeshComponent& Rig)
{
	Rig.ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
	Rigs.AddDefaulted_GetRef().Rig = &Rig;
}

bool UAcRigShadowDomain::NoteChange(FKept& Kept, const USkeletalMeshComponent& Rig)
{
	const uint32 PoseRevision = Rig.GetBoneTransformRevisionNumber();
	const int32 Level = Rig.GetPredictedLODLevel();
	bool bChanged = Kept.Materials == 0 || Kept.PoseRevision != PoseRevision || Kept.Level != Level;
	Kept.PoseRevision = PoseRevision;
	Kept.Level = Level;
	// A moving rig redraws anyway; its materials are read once it stands.
	if (!bChanged || Kept.Materials == 0)
	{
		const uint32 Materials = AcRigShadowMaterials(Rig);
		if (Kept.Materials != Materials)
		{
			Kept.Materials = Materials;
			Kept.bMaterialMoves = AcRigShadowMaterialsMove(Rig);
			bChanged = true;
		}
	}
	if (bChanged)
	{
		Kept.RedrawFrames = AcRigShadowRedrawFrames;
	}
	return Kept.bMaterialMoves || Kept.RedrawFrames-- > 0;
}

void UAcRigShadowDomain::RedrawChanged(UWorld* World)
{
	CSV_SCOPED_TIMING_STAT(AcRigShadow, RedrawChanged);
	const bool bKeepPages = CVarRigShadowPages.GetValueOnGameThread() != 0;
	for (int32 Index = Rigs.Num() - 1; Index >= 0; --Index)
	{
		USkeletalMeshComponent* Rig = Rigs[Index].Rig.Get();
		if (!Rig)
		{
			Rigs.RemoveAtSwap(Index);
			continue;
		}
		FSceneInterface* Scene = Rig->GetScene();
		if (Rig->GetWorld() != World || !Scene || !Rig->GetSceneProxy())
		{
			continue;
		}
		// A pose made while the rig was not drawn may reach the renderer later, once it is (AcNotePoseSend).
		if (NoteChange(Rigs[Index], *Rig) || !bKeepPages || !Rig->bRecentlyRendered)
		{
			// Its own draw distance again: alters nothing, but redraws the object's shadow pages. A pose that also sends a
			// transform redraws them by itself; new materials, or r.SkipRedundantTransformUpdate 1, need this.
			Scene->UpdatePrimitiveDrawDistance(Rig, Rig->MinDrawDistance, Rig->CachedMaxDrawDistance,
				Rig->GetVirtualTextureMainPassMaxDrawDistance());
		}
	}
}
