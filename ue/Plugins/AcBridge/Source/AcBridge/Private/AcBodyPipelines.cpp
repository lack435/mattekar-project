#include "AcBodyPipelines.h"

#include "AcAssetLibrary.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "PipelineStateCache.h"
#include "PSOPrecache.h"
#include "PSOPrecacheMaterial.h"
#include "RHIGlobals.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Util/AcMeshPipelines.h"
#include "Util/AcPlacePipelines.h"

namespace
{
	struct FAcBodyMaster
	{
		const TCHAR* Path = nullptr;
		/** Drawn into custom depth as well, to keep only the body's front surface. */
		bool bFrontSurface = false;
	};

	using FAcBodyRequestKey = TPair<TWeakObjectPtr<const UMaterialInterface>, uint32>;

	/** How a material was asked for. */
	struct FAcBodyAsk
	{
		bool bWorn = false;
		FPSOPrecacheVertexFactoryDataList VertexFactories;
		FPSOPrecacheParams Params;
	};

	struct FAcBodyRequests
	{
		/** What bodies wear, and the masters nobody wore when they were asked for. */
		FGraphEventArray Worn;
		FGraphEventArray Masters;
		/** The masters asked for behind what was held back. */
		TArray<FMaterialPSOPrecacheRequestID> Waiting;
		TMap<FAcBodyRequestKey, FAcBodyAsk> Asked;
	};
}

// What a Remastered body or fixture wears, and the fades of Classic and Remastered ones (UAcEffectsDomain::ApplyMeshDissolve).
static const FAcBodyMaster BodyMasters[] =
{
	{TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbr.M_CreaturePilotPbr"), false},
	{TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbrTranslucent.M_CreaturePilotPbrTranslucent"), true},
	{TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurfaceDissolve.M_RuntimeContentSurfaceDissolve"), false},
	{TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurfaceDissolveFront.M_RuntimeContentSurfaceDissolveFront"), true},
	{TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbrDissolve.M_CreaturePilotPbrDissolve"), false},
	{TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbrDissolveFront.M_CreaturePilotPbrDissolveFront"), true},
	// Worn by the parts of town fixtures and portals that a remaster replaces, put on after the body got its mesh (#9454).
	{TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/M_Hidden.M_Hidden"), false},
	{TEXT("/Game/Mattekar/Rendition/Holtburg/LifeStone/M_HiddenSupports.M_HiddenSupports"), false},
	{TEXT("/Game/Mattekar/RuntimeContent/Effects/WorldPortal/M_AcWorldPortalHidden.M_AcWorldPortalHidden"), false},
	// The same for the millstone of a windmill and the light shafts of the sanctuary spire (#9564).
	{TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Windmill/M_Millstone.M_Millstone"), false},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Spire/M_SanctuarySpireShafts.M_SanctuarySpireShafts"), false},
	// Overlays: the sheen of a spell landing on a body (spell_auras_v1.json), and the lit parts of the character preview.
	{TEXT("/Game/Mattekar/RuntimeContent/Effects/SpellAuras/M_AcSpellAttribdownSheen.M_AcSpellAttribdownSheen"), false},
	{TEXT("/Game/Mattekar/RuntimeContent/Effects/SpellAuras/M_AcSpellAttribupSheen.M_AcSpellAttribupSheen"), false},
	{TEXT("/Game/Mattekar/RuntimeContent/Effects/SpellAuras/M_AcSpellShielddownSheen.M_AcSpellShielddownSheen"), false},
	{TEXT("/Game/Mattekar/RuntimeContent/Effects/SpellAuras/M_AcSpellShieldupSheen.M_AcSpellShieldupSheen"), false},
	{TEXT("/Game/Mattekar/UI/M_PreviewHighlight.M_PreviewHighlight"), false},
};

static FAcBodyRequests& GetBodyRequests()
{
	static FAcBodyRequests Requests;
	return Requests;
}

static bool MovesVertices(const UMaterialInterface* Material)
{
	return Material && Material->IsUsingWorldPositionOffset_Concurrent(GMaxRHIShaderPlatform);
}

/** bWorn: the body draws with it now, not only once it fades or lights up. bMovesVertices: whether any material of the
 *  body does, as the engine asks for a whole component. */
static void RequestBodyMaterial(UMaterialInterface* Material, const FPSOPrecacheVertexFactoryDataList& VertexFactories,
	bool bWorn, bool bCustomDepth, bool bMovesVertices)
{
	// Every dynamic instance of a material draws with that material's pipelines.
	while (const UMaterialInstanceDynamic* Dynamic = Cast<UMaterialInstanceDynamic>(Material))
	{
		Material = Dynamic->Parent;
	}
	if (!Material)
	{
		return;
	}
	uint32 Kind = (bCustomDepth ? 1u : 0u) | (bMovesVertices ? 2u : 0u);
	for (const FPSOPrecacheVertexFactoryData& VertexFactory : VertexFactories)
	{
		Kind = HashCombine(Kind, GetTypeHash(VertexFactory));
	}
	FAcBodyRequests& Requests = GetBodyRequests();
	const FAcBodyRequestKey Key(Material, Kind);
	if (const FAcBodyAsk* Before = Requests.Asked.Find(Key); Before && (Before->bWorn || !bWorn))
	{
		return;
	}
	for (auto It = Requests.Asked.CreateIterator(); It; ++It)
	{
		if (!It->Key.Key.IsValid())
		{
			It.RemoveCurrent();
		}
	}
	// How a body draws once shown, whatever hides it now: one waiting for its remaster is out of every pass
	// (FAcCreatureAwaitedBodies).
	FPSOPrecacheParams Params;
	Params.bSkinnedMesh = true;
	Params.bStaticLighting = false;
	Params.bUsesIndirectLightingCache = false;
	Params.bRenderCustomDepth = bCustomDepth;
	Params.bAnyMaterialHasWorldPositionOffset = bMovesVertices;
	Params.bRequireRTDynamicGeometryUpdate = bMovesVertices;
	Params.SetMobility(EComponentMobility::Movable);
	Requests.Asked.Add(Key, {bWorn, VertexFactories, Params});
	const bool bWaits = !bWorn && FAcOtherPipelinesHold::IsHeld();
	const EPSOPrecachePriority Priority = bWaits ? EPSOPrecachePriority::Medium : EPSOPrecachePriority::High;
	TArray<FMaterialPSOPrecacheRequestID> RequestIDs;
	(bWorn ? Requests.Worn : Requests.Masters).Append(Material->PrecachePSOs(VertexFactories, Params, Priority, RequestIDs));
	if (bWaits)
	{
		Requests.Waiting.Append(RequestIDs);
	}
	else
	{
		// One worn now may have been asked for as a master that waits.
		BoostPSOPriority(Priority, RequestIDs);
	}
}

// What a construct's joints are drawn with (UAcCreaturePilotComponent::UpdateBindings). These are procedural meshes, which
// never ask for their own pipelines.
void AcBodyPipelines::RequestJoints()
{
	static bool bRequested = false;
	if (bRequested || IsEngineExitRequested() || !FApp::CanEverRender() || !PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return;
	}
	// In the editor a material may still be compiling its shaders, and then the request does nothing: ask again with the
	// next body.
	bRequested = true;
	const auto Request = [](const TCHAR* Path, bool bCastShadow)
	{
		if (UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			FPSOPrecacheParams Params;
			Params.bCastShadow = bCastShadow;
			Params.bUsesIndirectLightingCache = false;
			Params.bAnyMaterialHasWorldPositionOffset = MovesVertices(Material);
			Params.SetMobility(EComponentMobility::Movable);
			// Not counted (CountCompiling): no place has a construct, and these wait behind everything else.
			AcUtil::RequestMeshPipelines(*Material, Params, EPSOPrecachePriority::Medium);
			bRequested = bRequested && Material->IsComplete();
		}
	};
	Request(TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePrismRay.M_CreaturePrismRay"), false);
	Request(TEXT("/Game/Mattekar/RuntimeContent/M_CreatureMagmaBridge.M_CreatureMagmaBridge"), true);
}

void AcBodyPipelines::Request(USkinnedMeshComponent& Body, const UAcAssetLibrary* Assets)
{
	check(IsInGameThread());
	USkinnedAsset* Mesh = Body.GetSkinnedAsset();
	if (!FApp::CanEverRender() || !PipelineStateCache::IsPSOPrecachingEnabled() || !Mesh || !Mesh->GetResourceForRendering())
	{
		return;
	}
	FPSOPrecacheVertexFactoryDataPerMaterialIndexList PerMaterial;
	Mesh->GetVertexFactoryTypesPerMaterialIndex(PerMaterial, &Body, /*MinLODIndex*/ 0, /*bCPUSkin*/ false, GMaxRHIFeatureLevel);
	FPSOPrecacheVertexFactoryDataList VertexFactories;
	for (const FPSOPrecacheVertexFactoryDataPerMaterialIndex& Entry : PerMaterial)
	{
		for (const FPSOPrecacheVertexFactoryData& VertexFactory : Entry.VertexFactoryDataList)
		{
			VertexFactories.AddUnique(VertexFactory);
		}
	}
	if (VertexFactories.IsEmpty())
	{
		return;
	}
	bool bMovesVertices = false;
	for (int32 Slot = 0; Slot < Body.GetNumMaterials(); ++Slot)
	{
		bMovesVertices |= MovesVertices(Body.GetMaterial(Slot));
	}
	for (int32 Slot = 0; Slot < Body.GetNumMaterials(); ++Slot)
	{
		RequestBodyMaterial(Body.GetMaterial(Slot), VertexFactories, /*bWorn=*/true, Body.bRenderCustomDepth, bMovesVertices);
	}
	for (const FAcBodyMaster& Master : BodyMasters)
	{
		// Resident since the roster (AcWorldEntryAssets). A missing one is reported by whatever draws it.
		UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, Master.Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (Material && Assets)
		{
			// The surface tier a fade wears.
			Material = Assets->ResolveSurfaceShaderVariant(Material);
		}
		RequestBodyMaterial(Material, VertexFactories, /*bWorn=*/false, Master.bFrontSurface, MovesVertices(Material));
	}
	if (!FAcOtherPipelinesHold::IsHeld())
	{
		RequestJoints();
	}
}

void AcBodyPipelines::AskAgainForWorn()
{
	check(IsInGameThread());
	FAcBodyRequests& Requests = GetBodyRequests();
	for (const TPair<FAcBodyRequestKey, FAcBodyAsk>& Asked : Requests.Asked)
	{
		// Requests go through a material that is not const, as the one first asked with was.
		if (UMaterialInterface* Material = const_cast<UMaterialInterface*>(Asked.Key.Key.Get()); Material && Asked.Value.bWorn)
		{
			TArray<FMaterialPSOPrecacheRequestID> RequestIDs;
			Requests.Worn.Append(Material->PrecachePSOs(Asked.Value.VertexFactories, Asked.Value.Params, EPSOPrecachePriority::High, RequestIDs));
			BoostPSOPriority(EPSOPrecachePriority::High, RequestIDs);
		}
	}
}

uint32 AcBodyPipelines::CountCompiling()
{
	check(IsInGameThread());
	return AcUtil::CountCompiling(GetBodyRequests().Worn);
}

uint32 AcBodyPipelines::CountCompilingMasters()
{
	check(IsInGameThread());
	FAcBodyRequests& Requests = GetBodyRequests();
	if (!Requests.Waiting.IsEmpty())
	{
		BoostPSOPriority(EPSOPrecachePriority::High, Requests.Waiting);
		Requests.Waiting.Reset();
	}
	return AcUtil::CountCompiling(Requests.Masters);
}
