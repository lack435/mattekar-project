// ============================================================================
// Streamed surface-weather materials: snow-accumulation buffer binding, terrain
// splat/tier rebinding, and the wrapped surface-weather MID cache (resolve,
// prune, purge, release) applied to resident meshes.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcStaticSnowBindingService.h"
#include "AcSurfaceWeatherService.h"
#include "AcBakedTerrainReader.h"
#include "AcWorldStreamerTurfDials.h"
#include "AcQuietVolcanicGround.h"
#include "AcRoadPaving.h"
#include "AcAutumnLeafMesh.h"
#include "AcWorldStreamerVolcanicClutter.h"
#include "AcVolcanicPillarMesh.h"
#include "AcVolcanicDeadwood.h"
#include "AcWorldStreamerHelpers.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcBiomeDressingDomain.h"
#include "AcRegionalScenery.h"
#include "AcEffectsDomain.h"
#include "AcObjectMirror.h"
#include "AcVegetationWindDomain.h"
#include "AcVegetationWind.h"
#include "AcWallArtAmbient.h"
#include "AcWinterFestiveDomain.h"
#include "AcDungeonAmbientChannels.h"
#include "AcEnvCellEnclosure.h"
#include "Util/AcFrameMath.h"
#include "Util/AcPresentationAssetLoad.h"

#include "Components/ActorComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "AcBridgeLog.h"

using AcUtil::AcToUe;             // AC meters -> UE centimeters (Util/AcFrameMath.h)
using AcUtil::AcLandblockMeters;  // a landblock is 8x8 cells of 24m
using AcWorldStreamerPrivate::SurfaceDebugOpenObjects;
using AcWorldStreamerPrivate::IsVolcanicStudyLandblock;

void UAcWorldStreamer::SetSnowAccumulationBuffer(UTexture* Texture, const FLinearColor& Scale,
	const FLinearColor& Offset)
{
	// The snow sim publishes every 10 Hz step; walking every terrain MID each time cost ~2 ms of
	// game thread at Ultra. Streamed-in terrain binds the remembered window at spawn, so an
	// unchanged binding has nothing to update.
	if (SnowAccumulationTexture == Texture && State().SnowAccumulationScale == Scale && State().SnowAccumulationOffset == Offset)
	{
		return;
	}
	SnowAccumulationTexture = Texture;
	State().SnowAccumulationScale = Scale;
	State().SnowAccumulationOffset = Offset;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().TerrainActors)
	{
		AActor* Actor = Pair.Value.Get();
		if (!Actor) { continue; }
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Mesh->ComponentHasTag(AcVolcanicAshClutter::ComponentTag))
			{
				RefreshSurfaceWeatherMaterialsForTier(Mesh);
				continue;
			}
			for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
			{
				if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Slot)))
				{
					BindSnowAccumulation(*MID);
				}
			}
		}
	}
}

void UAcWorldStreamer::BindSnowAccumulation(UMaterialInstanceDynamic& Material) const
{
	Material.SetTextureParameterValue(TEXT("SnowDepthBuffer"), SnowAccumulationTexture);
	Material.SetVectorParameterValue(TEXT("SnowBufferScale"), State().SnowAccumulationScale);
	Material.SetVectorParameterValue(TEXT("SnowBufferOffset"), State().SnowAccumulationOffset);
}

void UAcWorldStreamer::RefreshTerrainSplatArray()
{
	// ADR 0027 P3-A: the asset library has swapped its active terrain SplatArray (World Art
	// rendition commit). Rebind TerrainArray on every resident per-landblock terrain MID. Blocks
	// streamed after this already read Assets->SplatArray at spawn.
	UTexture* Array = Assets ? Assets->SplatArray : nullptr;
	if (Array == nullptr)
	{
		return;
	}
	const bool bRemasteredWorldArt = Assets->GetRequestedWorldArtTerrainRendition() == 2;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().TerrainActors)
	{
		AActor* Actor = Pair.Value.Get();
		if (!Actor) { continue; }
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Mesh->ComponentHasTag(AcVolcanicAshClutter::ComponentTag))
			{
				Mesh->SetVisibility(bRemasteredWorldArt);
				continue;
			}
			if (Mesh->ComponentHasTag(AcRoadPaving::ComponentTag))
			{ Mesh->SetVisibility(bRemasteredWorldArt); }
			for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
			{
				if (UMaterialInstanceDynamic* MID =
					Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Slot)))
				{
					MID->SetTextureParameterValue(TEXT("TerrainArray"), Array);
					MID->SetScalarParameterValue(TEXT("HoltburgGroundStrength"),
						bRemasteredWorldArt ? 1.0f : 0.0f);
					MID->SetScalarParameterValue(TEXT("VolcanicGroundStrength"),
						bRemasteredWorldArt && FindVolcanicGroundEnvelope(Pair.Key) ? 1.0f : 0.0f);
					AcWorldStreamerTurf::ApplyTerrainEnhancementDials(MID, bRemasteredWorldArt);
				}
			}
			// The rendition switches the lava displacement, and a Rigid block's cached shadow pages do not
			// see a material change: a new render state drops them (#9007).
			if (Mesh->ShadowCacheInvalidationBehavior == EShadowCacheInvalidationBehavior::Rigid)
			{
				Mesh->MarkRenderStateDirty();
			}
		}
	}
}

void UAcWorldStreamer::RefreshTurfDials()
{
	const bool bRemasteredWorldArt = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().TerrainActors)
	{
		AActor* Actor = Pair.Value.Get();
		if (!Actor) { continue; }
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Mesh->ComponentHasTag(AcVolcanicAshClutter::ComponentTag))
			{
				RefreshSurfaceWeatherMaterialsForTier(Mesh);
				continue;
			}
			for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
			{
				if (UMaterialInstanceDynamic* MID =
					Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Slot)))
				{
					AcWorldStreamerTurf::ApplyTurfDials(MID);
					AcWorldStreamerTurf::ApplyTerrainEnhancementDials(MID, bRemasteredWorldArt);
				}
			}
		}
	}
}

void UAcWorldStreamer::RefreshStaticSnowBindingMaterialInstances()
{
	StaticSnow->RefreshMaterialInstances();
}

void UAcWorldStreamer::RefreshResidentSurfaceShaderMaterials()
{
	if (!Assets) { return; }
	// Every terrain actor owns its MID (there is no shared region MID), so each is rebased onto the
	// current shader-tier parent individually, carrying its uniform parameters across. Only the generated
	// splat surface (tagged at spawn) and road paving are rebased: everything else riding on the terrain
	// actor (Winter drifts, any other rider) owns its material, and rebasing it onto the splat drew
	// it black until it was rebuilt (#8063). An imported fallback root keeps its authored material.
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().TerrainActors)
	{
		if (UsesDatOutdoorTerrain(Pair.Key))
		{
			continue; // The DAT atlas has its own material and no baked control textures.
		}
		AActor* Actor = Pair.Value.Get();
		if (!Actor) { continue; }
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Mesh->ComponentHasTag(AcVolcanicAshClutter::ComponentTag) ||
				Mesh->ComponentHasTag(AcAutumnLeafMesh::ComponentTag))
			{
				RefreshSurfaceWeatherMaterialsForTier(Mesh);
				continue;
			}
			const bool bRoadPaving = Mesh->ComponentHasTag(AcRoadPaving::ComponentTag);
			if (!bRoadPaving && !Mesh->ComponentHasTag(AcWorldStreamerPrivate::TerrainSplatSurfaceTag))
			{
				continue;
			}
			// The ground's owner gives its quiet section the matching material.
			const int32 Slots = bRoadPaving ? Mesh->GetNumMaterials() : FMath::Min(Mesh->GetNumMaterials(), 1);
			for (int32 Slot = 0; Slot < Slots; ++Slot)
			{
				UMaterialInterface* Current = Mesh->GetMaterial(Slot);
				UMaterialInstanceDynamic* Replacement = nullptr;
				if (Current)
				{
					Replacement = UMaterialInstanceDynamic::Create(
						Assets->ResolveSurfaceShaderVariant(
							bRoadPaving ? Current->GetMaterial() : Assets->SplatMaterial,
							FindVolcanicGroundEnvelope(Pair.Key) != nullptr,
							State().TerrainObsidianPresence.FindRef(Pair.Key)), Actor);
					if (Replacement) { Replacement->CopyMaterialUniformParameters(Current); }
				}
				if (Replacement && !bRoadPaving) { AcQuietVolcanicGround::SetMaterial(*Mesh, *Replacement); }
				else if (Replacement && Replacement != Current) { Mesh->SetMaterial(Slot, Replacement); }
			}
		}
	}

	auto RefreshActor = [this](AActor* Actor)
	{
		if (!Actor) { return; }
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes) { RefreshSurfaceWeatherMaterialsForTier(Mesh); }
	};
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Pair : State().SceneActors)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value) { RefreshActor(Actor.Get()); }
	}
	for (const TPair<uint32, FAcPendingSceneBuild>& Pair : State().PendingSceneBuilds)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value.Actors) { RefreshActor(Actor.Get()); }
	}
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().SceneryActors)
	{
		RefreshActor(Pair.Value.Get());
	}
	for (const TPair<uint32, FAcPendingSceneryBuild>& Pair : State().PendingSceneryBuilds)
	{
		RefreshActor(Pair.Value.Actor.Get());
	}
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Pair : State().EnvCellActors)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value) { RefreshActor(Actor.Get()); }
	}
	for (const TPair<uint32, FAcPendingEnvCellBuild>& Pair : State().PendingEnvCellBuilds)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value.Actors) { RefreshActor(Actor.Get()); }
	}
	if (Mirror)
	{
		for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : Mirror->GetMirroredActors())
		{
			RefreshActor(Pair.Value.Get());
		}
	}
	if (Subsystem)
	{
		if (UAcWinterFestiveDomain* Festive = Subsystem->GetDomain<UAcWinterFestiveDomain>())
		{
			Festive->RefreshSurfaceShaderMaterials(*this);
		}
		if (UAcBiomeDressingDomain* Biome = Subsystem->GetDomain<UAcBiomeDressingDomain>())
		{
			Biome->RefreshSurfaceShaderMaterials(*this);
		}
	}
	if (UAcRegionalScenerySubsystem* Regions = UWorld::GetSubsystem<UAcRegionalScenerySubsystem>(GetWorld()))
	{
		Regions->RefreshSurfaceShaderMaterials(*this);
	}
	RefreshStaticSnowBindingMaterialInstances();
}

void UAcWorldStreamer::RefreshAuthoredSurfaceTierFamilies(const TSet<const UMaterialInterface*>& LoadedBases)
{
	if (!Assets || LoadedBases.IsEmpty())
	{
		return;
	}
	TSet<const UMaterialInterface*> StaleWrappers;
	TSet<const UMaterialInterface*> StaleSharedWrappers;
	SurfaceWeather->CollectStaleAuthoredWrappers(LoadedBases, StaleWrappers, StaleSharedWrappers);

	FAcAuthoredTierRefreshScope Scope{LoadedBases, StaleWrappers, StaleSharedWrappers, {}, false};
	SurfaceWeather->SetActiveTierRefresh(&Scope);
	ON_SCOPE_EXIT
	{
		SurfaceWeather->SetActiveTierRefresh(nullptr);
	};

	auto RefreshActor = [this](AActor* Actor)
	{
		if (!Actor) { return; }
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes) { RefreshSurfaceWeatherMaterialsForTier(Mesh); }
	};
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().TerrainActors)
	{
		AActor* Actor = Pair.Value.Get();
		if (!Actor) { continue; }
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Mesh->ComponentHasTag(AcVolcanicAshClutter::ComponentTag) ||
				Mesh->ComponentHasTag(AcAutumnLeafMesh::ComponentTag))
			{
				RefreshSurfaceWeatherMaterialsForTier(Mesh);
			}
		}
	}
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Pair : State().SceneActors)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value) { RefreshActor(Actor.Get()); }
	}
	for (const TPair<uint32, FAcPendingSceneBuild>& Pair : State().PendingSceneBuilds)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value.Actors) { RefreshActor(Actor.Get()); }
	}
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().SceneryActors)
	{
		RefreshActor(Pair.Value.Get());
	}
	for (const TPair<uint32, FAcPendingSceneryBuild>& Pair : State().PendingSceneryBuilds)
	{
		RefreshActor(Pair.Value.Actor.Get());
	}
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Pair : State().EnvCellActors)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value) { RefreshActor(Actor.Get()); }
	}
	for (const TPair<uint32, FAcPendingEnvCellBuild>& Pair : State().PendingEnvCellBuilds)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value.Actors) { RefreshActor(Actor.Get()); }
	}
	if (Mirror)
	{
		for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : Mirror->GetMirroredActors())
		{
			RefreshActor(Pair.Value.Get());
		}
	}
	if (Subsystem)
	{
		if (UAcWinterFestiveDomain* Festive = Subsystem->GetDomain<UAcWinterFestiveDomain>())
		{
			Festive->RefreshSurfaceShaderMaterials(*this);
		}
		if (!StaleWrappers.IsEmpty())
		{
			if (UAcBiomeDressingDomain* Biome = Subsystem->GetDomain<UAcBiomeDressingDomain>())
			{
				Biome->RefreshSurfaceShaderMaterials(*this);
			}
		}
	}
	if (!StaleWrappers.IsEmpty())
	{
		if (UAcRegionalScenerySubsystem* Regions = UWorld::GetSubsystem<UAcRegionalScenerySubsystem>(GetWorld()))
		{
			Regions->RefreshSurfaceShaderMaterials(*this);
		}
	}
	if (Scope.bReplacedAny)
	{
		RefreshStaticSnowBindingMaterialInstances();
	}
	SurfaceWeather->ForgetStaleAuthoredWrappers(Scope);
}

bool UAcWorldStreamer::IsRefreshingAuthoredTierFamilies() const
{
	return SurfaceWeather->IsRefreshingAuthoredTierFamilies();
}

void UAcWorldStreamer::RefreshSurfaceShaderTier(uint8 Tier, uint64 Generation)
{
	RefreshResidentSurfaceShaderMaterials();
	PurgeStaleSurfaceWeatherGenerations(Generation);
	UE_LOG(LogAcWorldStream, Log, TEXT("surface shader tier %u generation %llu refreshed residents"),
		Tier, static_cast<unsigned long long>(Generation));
}

UMaterialInterface* UAcWorldStreamer::ResolveStableSurfaceSource(UMaterialInterface* Bound) const
{
	// A mesh slot can be wearing the effects domain's TRANSIENT dissolve override -- a character in
	// portal space, or the fading Holtburg door. Everything here CACHES what a slot is wearing and
	// keeps that binding afterwards, so wrapping a fade material keys the cache on a dissolve master
	// and copies the fade's uniforms: the mesh then keeps a dissolve material frozen at its last
	// AcDissolve, with no albedo bound under the foreign master. That is the portal-drop character
	// that flashes white and then stays nearly invisible until it moves (motion rebinds the slot and
	// re-wraps it from a real material). Key from the material the fade replaced; the dissolve domain
	// re-applies its override on top of whatever we bind.
	//
	// Nullptr back means "a fade whose source the domain no longer knows". Callers MUST leave that
	// slot untouched: a wrapper built from it would carry the frozen fade AND not be one of the
	// domain's own materials, so the reform could never reclaim it.
	return Effects != nullptr ? Effects->ResolveDissolveOriginal(Bound) : Bound;
}

bool UAcWorldStreamer::HasSurfaceCoverageHeight(uint32 LandblockWord) const
{
	if (!BakedTerrain || SurfaceDebugOpenObjects() != 0)
	{
		return false;
	}
	const FAcBakedTerrainReader::FAcCoverageEntry* Entry = BakedTerrain->FindCoverage(LandblockWord);
	return Entry && Entry->bHasHeight;
}

void UAcWorldStreamer::BindSurfaceCoverage(UMaterialInstanceDynamic& MID, uint32 Word)
{
	// No texture in a valid complete sparse v3 world means known-open sky. Invalid worlds and
	// expected records that fail to decode were forced dry before the material key was built.
	UTexture2D* Coverage = ResolveCoverageTexture(Word);
	if (!Coverage) { return; }
	const float BlockCm = AcLandblockMeters * AcToUe;
	const float LandblockX = static_cast<float>((Word >> 8) & 0xFF);
	const float LandblockY = static_cast<float>(Word & 0xFF);
	MID.SetTextureParameterValue(TEXT("Coverage"), Coverage);
	MID.SetVectorParameterValue(TEXT("CoverageScale"),
		FLinearColor(1.0f / BlockCm, -1.0f / BlockCm, 0.0f, 0.0f));
	MID.SetVectorParameterValue(TEXT("CoverageOffset"),
		FLinearColor(-LandblockX, -LandblockY, 0.0f, 0.0f));
	if (const FAcBakedTerrainReader::FAcCoverageEntry* Entry = BakedTerrain->FindCoverage(Word))
	{
		MID.SetScalarParameterValue(TEXT("CoverageRoofBaseM"), Entry->RoofBaseM);
		MID.SetScalarParameterValue(TEXT("CoverageRoofRangeM"), Entry->RoofRangeM);
		MID.SetScalarParameterValue(TEXT("CoverageHasHeight"),
			Entry->bHasHeight && SurfaceDebugOpenObjects() == 0 ? 1.0f : 0.0f);
	}
}

bool UAcWorldStreamer::BindOwnedExteriorWeather(UMaterialInstanceDynamic& Owned, UMaterialInterface* NativeWrapper)
{
	return SurfaceWeather->BindOwnedExteriorWeather(Owned, NativeWrapper);
}

UMaterialInterface* UAcWorldStreamer::GetSurfaceWeatherSource(const UMaterialInterface* Material) const
{
	return SurfaceWeather->GetSurfaceWeatherSource(Material);
}

bool UAcWorldStreamer::IsCurrentSurfaceWeather(const UMaterialInterface* Material) const
{
	return SurfaceWeather->IsCurrentSurfaceWeather(Material);
}

UMaterialInstanceDynamic* UAcWorldStreamer::BindPresentationSurfaceWeather(UMeshComponent& Visual, int32 Slot,
	UMaterialInterface* Original)
{
	UMaterialInstanceDynamic* Shared = SurfaceWeather->BindPresentationSurfaceWeather(Visual, Slot, Original);
	FAcStaticSnowBinding* Binding = Shared ? StaticSnow->FindBindingForComponent(Visual) : nullptr;
	if (!Binding) { return Shared; }
	Binding->DropDeadInstances();
	UMaterialInstanceDynamic* Own = AddStaticSnowMaterial(Visual, Slot, *Binding, true);
	return Own ? Own : Shared;
}

void UAcWorldStreamer::BindPlacedPartsWeather(const UMeshComponent& Source,
	TConstArrayView<UStaticMeshComponent*> Parts, FName Identity)
{
	const UWorld* World = Source.GetWorld();
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcWorldStreamer* Weather = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	if (Weather) { Weather->BindPartsToPlacement(Source, Parts, Identity); }
}

void UAcWorldStreamer::BindPartsToPlacement(const UMeshComponent& Source,
	TConstArrayView<UStaticMeshComponent*> Parts, FName Identity)
{
	if (Source.GetNumMaterials() == 0 || !GetSurfaceWeatherSource(Source.GetMaterial(0))) { return; }
	BindAuthoredExteriorWeather(Parts, Source.GetMaterial(0), Identity);
	for (UStaticMeshComponent* Part : Parts)
	{
		if (Part) { JoinPlacementSnow(Source, *Part, true); }
	}
}

void UAcWorldStreamer::JoinPlacementSnow(const UMeshComponent& Source, UMeshComponent& Part, bool bWrappedOnly)
{
	const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&Source);
	UInstancedStaticMeshComponent* PartInstances = Cast<UInstancedStaticMeshComponent>(&Part);
	if (Instances && PartInstances)
	{
		// Every instance is its own placement: the part reads each one's snow from its instance data, as Source does.
		if (!StaticSnow->AddInstancedFollower(*Instances, *PartInstances)) { return; }
		for (UMaterialInterface* Worn : Part.GetMaterials())
		{
			UMaterialInstanceDynamic* Wrapper = Cast<UMaterialInstanceDynamic>(Worn);
			if (Wrapper && SurfaceWeather->FindSurfaceWeatherKey(Wrapper))
			{
				Wrapper->SetScalarParameterValue(TEXT("SurfaceSnowUseInstanceData"), 1.0f);
			}
		}
		return;
	}
	if (FAcStaticSnowBinding* Binding = StaticSnow->FindBindingForComponent(Source))
	{
		Binding->DropDeadInstances();
		Binding->Followers.AddUnique(&Part);
		AddStaticSnowMaterials(Part, *Binding, bWrappedOnly);
	}
}

void UAcWorldStreamer::BindAuthoredExteriorWeather(TConstArrayView<UStaticMeshComponent*> Parts,
	UMaterialInterface* NativeWrapper, FName Identity)
{
	SurfaceWeather->BindAuthoredExteriorWeather(Parts, NativeWrapper, Identity);
}

void UAcWorldStreamer::ShareStaticSurfaceWeather(const UMeshComponent& Source, UMeshComponent& Part)
{
	TOptional<FAcWeatherMaterialKey> Key;
	for (int32 Slot = 0; Slot < Source.GetNumMaterials() && !Key.IsSet(); ++Slot)
	{
		UMaterialInterface* Wrapper = ResolveStableSurfaceSource(Source.GetMaterial(Slot));
		if (const FAcWeatherMaterialKey* Found = SurfaceWeather->FindSurfaceWeatherKey(Wrapper))
		{
			Key = *Found; // ApplySurfaceWeatherMaterials may reallocate the map Found points into
		}
	}
	// A mirrored object's wrappers carry its object id; the mirror's own pass wraps every part it adds.
	if (!Key.IsSet() || Key->InstanceKey != 0) { return; }
	ApplySurfaceWeatherMaterials(&Part, Key->LandblockWord, Key->ResponseClass / 255.0f, Key->SnowBindingClass);
	JoinPlacementSnow(Source, Part, false);
}

void UAcWorldStreamer::ReleaseSurfaceWeatherInstance(uint32 InstanceKey)
{
	SurfaceWeather->ReleaseSurfaceWeatherInstance(InstanceKey);
}

void UAcWorldStreamer::PruneSurfaceWeatherCaches(const TSet<uint32>& KeepWords)
{
	// Every coherent frame: the resident coverage textures follow the season in place (#7962).
	SyncCoverageSeason();
	if (!SurfaceWeather->SetKeepWindow(KeepWords)) { return; }
	PruneTownWear(KeepWords);

	for (auto It = State().CoverageTextureCache.CreateIterator(); It; ++It)
	{
		if (!KeepWords.Contains(It.Key())) { It.RemoveCurrent(); }
	}
	CoverageTextureRoots.Empty(State().CoverageTextureCache.Num());
	for (const TPair<uint32, UTexture2D*>& Pair : State().CoverageTextureCache)
	{
		if (Pair.Value) { CoverageTextureRoots.Add(Pair.Value); }
	}

	SurfaceWeather->PruneToWindow(KeepWords);
}

void UAcWorldStreamer::RefreshSurfaceWeatherMaterialsForTier(UMeshComponent* Mesh)
{
	SurfaceWeather->RefreshSurfaceWeatherMaterialsForTier(Mesh);
}

bool UAcWorldStreamer::GetSurfaceWeatherKey(const UMaterialInterface* Wrapper, FAcWeatherMaterialKey& OutKey) const
{
	return SurfaceWeather->GetSurfaceWeatherKey(Wrapper, OutKey);
}

UMaterialInstanceDynamic* UAcWorldStreamer::RefreshSetAsideSurfaceWeather(UMaterialInterface& Wrapper,
	const FAcWeatherMaterialKey& Key)
{
	return SurfaceWeather->RefreshSetAsideSurfaceWeather(Wrapper, Key);
}

void UAcWorldStreamer::PurgeStaleSurfaceWeatherGenerations(uint64 KeepGeneration)
{
	// Live per-placement snow bindings built over unkeyed finishes have no weather key, so keep
	// their active MIDs in the source map across tier purges.
	TSet<UMaterialInstanceDynamic*> Kept;
	StaticSnow->CollectMaterialInstances(Kept);
	SurfaceWeather->PurgeStaleSurfaceWeatherGenerations(KeepGeneration, MoveTemp(Kept));
}

bool UAcWorldStreamer::IsComponentOwnedMaterial(const UMaterialInterface* Material)
{
	const UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Material);
	return MID && MID->GetOuter() && MID->GetOuter()->IsA<UActorComponent>();
}

bool UAcWorldStreamer::IsActorSurfaceWeatherMaterial(const UMaterialInterface& Material, const UObject& Owner)
{
	const UObject* Outer = Material.GetOuter();
	// ResolveSurfaceWeatherMID makes its wrappers with this streamer as their outer, keyed on the actor.
	return Outer == &Owner || (Outer && Outer->IsA<UAcWorldStreamer>());
}

void UAcWorldStreamer::OwnSharedSurfaceWeatherMaterials(UMeshComponent& Mesh, UObject& Owner) const
{
	for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
	{
		UMaterialInterface* Bound = Mesh.GetMaterial(Slot);
		UMaterialInterface* Stable = ResolveStableSurfaceSource(Bound);
		UMaterialInstanceDynamic* Shared = Cast<UMaterialInstanceDynamic>(Stable);
		if (!Shared || IsComponentOwnedMaterial(Shared) || IsActorSurfaceWeatherMaterial(*Shared, Owner))
		{
			continue;
		}
		float Mode = 0.0f;
		UMaterialInterface* Parent = Shared->Parent;
		if (!Parent || Cast<UMaterialInstanceDynamic>(Parent) || !Shared->GetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"), Mode))
		{
			continue;
		}
		// The current surface shader tier's variant, as a wrapper would take (a tier change rebases the copy:
		// RefreshSurfaceWeatherMaterialsForTier).
		if (UMaterialInterface* Variant = Assets ? Assets->ResolveSurfaceShaderVariant(Shared) : nullptr;
			Variant && !Cast<UMaterialInstanceDynamic>(Variant))
		{
			Parent = Variant;
		}
		UMaterialInstanceDynamic* Own = UMaterialInstanceDynamic::Create(Parent, &Owner);
		if (!Own)
		{
			continue;
		}
		Own->CopyMaterialUniformParameters(Shared);
		if (Bound != Stable)
		{
			// Keep the live dissolve MID on the slot and rebase its underlying source to Own (#9062).
			if (Effects)
			{
				Effects->RebaseDissolveOriginal(Mesh, Slot, *Own);
			}
		}
		else
		{
			Mesh.SetMaterial(Slot, Own);
		}
	}
}

// Lit translucent world art needs per-pixel shadows to keep sunlight out of buildings.
// Dungeon statics can use the cheaper volume without adding a forward pass: each of these
// finishes has a <name>Dungeon sibling. Match the authored finish so new placements follow
// the room, leaving opaque silk, animated panels and Classic materials alone (a null path).
static FSoftObjectPath DungeonFinishPath(const UStaticMesh& Source)
{
	const UMaterialInterface* Material = Source.GetMaterial(0);
	if (!Material)
	{
		return {};
	}
	static const FName Screen(TEXT("M_SilkScreen"));
	static const FName Passage(TEXT("M_SilkPassage"));
	const FString Package = Material->GetOutermost()->GetName();
	const bool bSilk = (Material->GetFName() == Screen || Material->GetFName() == Passage) &&
		Package.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/SilkWebs/"));
	if (!bSilk && !Package.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/WallMurals/")))
	{
		return {};
	}
	return FSoftObjectPath(Package + TEXT("Dungeon.") + Material->GetName() + TEXT("Dungeon"));
}

bool UAcWorldStreamer::IsDungeonRoom(const FAcEnvCell& Cell, uint32 FullCellId) const
{
	bool bSeenOutside = false;
	return Cell.TryGetSeenOutside(bSeenOutside) && !bSeenOutside &&
		!AcEnvCellEnclosure::IsBuildingRoom(State().EnvCellsByCell, FullCellId);
}

bool UAcWorldStreamer::IsDungeonFinishPending(const UStaticMesh* Mesh, const FAcEnvCell& Cell, uint32 FullCellId)
{
	const FSoftObjectPath Path = Mesh ? DungeonFinishPath(*Mesh) : FSoftObjectPath();
	if (Path.IsNull() || !IsDungeonRoom(Cell, FullCellId))
	{
		return false;
	}
	// The load is kept, so the finish stays resident. A failed one is over too: the mesh keeps its own material.
	TUniquePtr<FAcPresentationAssetLoad>& Load = State().DungeonFinishLoads.FindOrAdd(Path);
	if (!Load)
	{
		Load = MakeUnique<FAcPresentationAssetLoad>();
		Load->Request({Path});
	}
	return !Load->IsComplete();
}

void UAcWorldStreamer::ApplyCellStaticMaterials(UStaticMeshComponent& Mesh, const FAcEnvCell& Cell, uint32 FullCellId)
{
	const bool bDungeonRoom = IsDungeonRoom(Cell, FullCellId);
	if (bDungeonRoom && Mesh.GetStaticMesh())
	{
		// Never loaded here: a blocking load would finish all the art still streaming in (#9363). The cell
		// waited for it (IsDungeonFinishPending).
		if (UMaterialInterface* Finish = Cast<UMaterialInterface>(DungeonFinishPath(*Mesh.GetStaticMesh()).ResolveObject()))
		{
			Mesh.SetMaterial(0, Finish);
		}
	}
	ApplySurfaceWeatherMaterials(&Mesh, FullCellId >> 16, 0.0f, /*SnowBindingClass=*/2);
	if (VegetationWind && bDungeonRoom)
	{
		VegetationWind->AddEnclosedWorldArt(Mesh);
	}
}

void UAcWorldStreamer::ApplySurfaceWeatherMaterials(
	UMeshComponent* Mesh, uint32 LandblockWord, float ResponseStrength, uint8 SnowBindingClass,
	uint32 ContextGfxDid, uint32 MaterialType, uint32 MaterialFlags, uint32 InstanceKey,
	float BiomeMotionStrength, float BiomeMotionArchetype)
{
	if (Mesh == nullptr || Assets == nullptr) { return; }
	FString MeshPath;
	if (UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Mesh))
	{
		if (const UStaticMesh* Asset = Static->GetStaticMesh()) MeshPath = Asset->GetPathName();
		// The vegetation wind budget (issue #1604): authored trees and ground cover sway only
		// within their wind radius. Snow binding class 2 is an env cell's geometry and statics:
		// as sheltered from the wind as from the snow (#3679).
		if (VegetationWind) { VegetationWind->AddWorldArt(*Static, SnowBindingClass == 2); }
		// Authored trees and bushes take the prop share of the traced ambient, not the fill sized
		// for retail's textures: the flat night fill lit every leaf alike and flattened the canopy.
		// A town banner on its pole moves in the same wind but keeps its own share (AcWallArtAmbient).
		if (AcVegetationWind::IsWindFamily(MeshPath) && !AcVegetationWind::IsHangingCloth(MeshPath) &&
			!AcWallArtAmbient::IsOutdoorBanner(*Static) &&
			GetLightingChannelMaskForStruct(Static->LightingChannels) == AcDungeonAmbientChannels::Native)
		{
			AcDungeonAmbientChannels::SelectProp(*Static);
		}
	}
	else if (const USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(Mesh))
	{
		if (const UObject* Asset = Skinned->GetSkinnedAsset()) MeshPath = Asset->GetPathName();
	}
	const FString MeshObjectName = FPackageName::ObjectPathToObjectName(MeshPath);
	const TArray<FName> SlotNames = Mesh->GetMaterialSlotNames();
	for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
	{
		UMaterialInterface* Current = Mesh->GetMaterial(Slot);
		if (IsComponentOwnedMaterial(Current)) { continue; }
		const FString SlotName = SlotNames.IsValidIndex(Slot)
			? SlotNames[Slot].ToString() : FString();
		FAcSurfaceWeatherProfile Profile = Assets->ResolveSurfaceWeatherProfile(
			SlotName, ContextGfxDid, MaterialType, MaterialFlags);
		AcWorldStreamerPrivate::ConfigurePillarWeather(Current, MeshPath, Profile);
		AcVolcanicDeadwood::ConfigureWeather(Current, MeshPath, Profile);
		float BiomeSnowDusting = 0.0f;
		FLinearColor BiomeColorTint = FLinearColor::White;
		// The tundra composition depends on low evergreen and grass color surviving between
		// snow pockets. Generic static retention buried these authored silhouettes in white.
		// Keep the response weather-driven, but give the bounded authored families distinct
		// cache identities and restrained accumulation strengths.
		if (MeshObjectName == TEXT("SM_TundraJuniperMat"))
		{
			Profile.Name = TEXT("TundraLowEvergreen");
			Profile.SnowRetention = 0.38f;
			BiomeSnowDusting = 0.50f;
			BiomeColorTint = FLinearColor(0.48f, 0.62f, 0.32f, 1.0f);
		}
		else if (MeshObjectName == TEXT("SM_TundraRibbonGrass"))
		{
			Profile.Name = TEXT("TundraRibbonGrass");
			Profile.SnowRetention = 0.12f;
			BiomeSnowDusting = 0.16f;
			BiomeColorTint = FLinearColor(1.38f, 1.27f, 0.97f, 1.0f);
		}
		else if (MeshObjectName == TEXT("SM_TundraWillowThicket"))
		{
			Profile.Name = TEXT("TundraWillowThicket");
			Profile.SnowRetention = 0.06f;
			BiomeSnowDusting = 0.08f;
			BiomeColorTint = FLinearColor(0.96f, 0.70f, 0.42f, 1.0f);
		}
		else if (MeshObjectName == TEXT("SM_TundraEmbeddedSlate") ||
			MeshObjectName == TEXT("SM_TundraScreeCluster"))
		{
			Profile.Name = TEXT("TundraEmbeddedStone");
			Profile.SnowRetention = 0.0f;
		}
		if (UMaterialInstanceDynamic* Weather = SurfaceWeather->ResolveSurfaceWeatherMID(
			Current, LandblockWord, ResponseStrength, SnowBindingClass, Profile, InstanceKey,
			BiomeMotionStrength, BiomeMotionArchetype))
		{
			Weather->SetScalarParameterValue(TEXT("BiomeSnowDusting"), BiomeSnowDusting);
			Weather->SetVectorParameterValue(TEXT("BiomeColorTint"), BiomeColorTint);
			if (Weather != Current &&
				!(Effects && Effects->RebaseDissolveOriginal(*Mesh, Slot, *Weather)))
			{
				Mesh->SetMaterial(Slot, Weather);
			}
		}
	}
}
