// ============================================================================
// Streamed surface-weather materials: snow-accumulation buffer binding, terrain
// splat/tier rebinding, and the wrapped surface-weather MID cache (resolve,
// prune, purge, release) applied to resident meshes.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcBakedTerrainReader.h"
#include "AcWorldStreamerTurfDials.h"
#include "AcRoadPaving.h"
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
#include "AcDungeonAmbientChannels.h"
#include "Util/AcFrameMath.h"

#include "Components/ActorComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/PackageName.h"

#include "AcBridgeLog.h"

using AcUtil::AcToUe;             // AC meters -> UE centimeters (Util/AcFrameMath.h)
using AcUtil::AcLandblockMeters;  // a landblock is 8x8 cells of 24m
using AcWorldStreamerPrivate::SurfaceDebugOpenObjects;
using AcWorldStreamerPrivate::IsVolcanicStudyLandblock;

namespace
{
	constexpr float MovingNeutralWetDarkening = 0.78f;
	constexpr float MovingNeutralWetRoughness = 0.76f;
	constexpr float MovingNeutralWetSpecular = 0.16f;
	constexpr float MovingNeutralSnowRetention = 0.72f;

	FLinearColor SurfaceDebugColorForFamily(const FName Family)
	{
		if (Family == TEXT("Fabric")) { return FLinearColor(1.0f, 0.0f, 1.0f, 1.0f); }
		if (Family == TEXT("Metal")) { return FLinearColor(0.0f, 1.0f, 1.0f, 1.0f); }
		if (Family == TEXT("Neutral")) { return FLinearColor(1.0f, 1.0f, 0.0f, 1.0f); }
		if (Family == TEXT("Leather")) { return FLinearColor(1.0f, 0.25f, 0.0f, 1.0f); }
		if (Family == TEXT("Stone")) { return FLinearColor(0.5f, 0.5f, 0.5f, 1.0f); }
		if (Family == TEXT("Wood")) { return FLinearColor(0.55f, 0.2f, 0.05f, 1.0f); }
		if (Family == TEXT("Ceramic")) { return FLinearColor(0.2f, 0.35f, 1.0f, 1.0f); }
		if (Family == TEXT("Gem")) { return FLinearColor(0.0f, 1.0f, 0.2f, 1.0f); }
		if (Family == TEXT("Organic")) { return FLinearColor(0.45f, 1.0f, 0.0f, 1.0f); }
		return FLinearColor::White;
	}
}

void UAcWorldStreamer::SetSnowAccumulationBuffer(UTexture* Texture, const FLinearColor& Scale,
	const FLinearColor& Offset)
{
	SnowAccumulationTexture = Texture;
	SnowAccumulationScale = Scale;
	SnowAccumulationOffset = Offset;
	auto Bind = [Texture, &Scale, &Offset](UMaterialInstanceDynamic* MID)
	{
		if (!MID) { return; }
		MID->SetTextureParameterValue(TEXT("SnowDepthBuffer"), Texture);
		MID->SetVectorParameterValue(TEXT("SnowBufferScale"), Scale);
		MID->SetVectorParameterValue(TEXT("SnowBufferOffset"), Offset);
	};
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : TerrainActors)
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
				Bind(Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Slot)));
			}
		}
	}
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
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : TerrainActors)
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
				}
			}
		}
	}
}

void UAcWorldStreamer::RefreshTurfDials()
{
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : TerrainActors)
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
				}
			}
		}
	}
}

void UAcWorldStreamer::RefreshStaticSnowBindingMaterialInstances()
{
	for (TPair<uint64, FAcStaticSnowBinding>& Pair : StaticSnowBindings)
	{
		FAcStaticSnowBinding& Binding = Pair.Value;
		UMeshComponent* Component = Binding.Component.Get();
		// An instanced placement's snow rides its per-instance data, not its materials.
		if (!Component || (Cast<UInstancedStaticMeshComponent>(Component) && Binding.InstanceIndex != INDEX_NONE)) { continue; }
		Binding.MaterialInstances.Reset();
		auto Collect = [&Binding](const UMeshComponent& Mesh)
		{
			for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
			{
				if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Mesh.GetMaterial(Slot)))
				{
					Binding.MaterialInstances.Add(MID);
				}
			}
		};
		Collect(*Component);
		// A split composite's parts wear the placement's snow too (ShareStaticSurfaceWeather).
		for (const TWeakObjectPtr<UMeshComponent>& Follower : Binding.Followers)
		{
			if (const UMeshComponent* Mesh = Follower.Get()) { Collect(*Mesh); }
		}
	}
}

void UAcWorldStreamer::RefreshResidentSurfaceShaderMaterials()
{
	if (!Assets) { return; }
	// Every terrain actor owns its MID (there is no shared region MID), so each is rebased onto the
	// current shader-tier parent individually, carrying its uniform parameters across.
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : TerrainActors)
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
			if (Mesh->ComponentHasTag(AcVolcanicAshClutter::ComponentTag))
			{
				RefreshSurfaceWeatherMaterialsForTier(Mesh);
				continue;
			}
			for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
			{
				UMaterialInterface* Current = Mesh->GetMaterial(Slot);
				UMaterialInstanceDynamic* Replacement = nullptr;
				if (Current)
				{
					Replacement = UMaterialInstanceDynamic::Create(
						Assets->ResolveSurfaceShaderVariant(
							Mesh->ComponentHasTag(AcRoadPaving::ComponentTag)
							? Current->GetMaterial() : Assets->SplatMaterial,
							FindVolcanicGroundEnvelope(Pair.Key) != nullptr,
							false), Actor);
					if (Replacement) { Replacement->CopyMaterialUniformParameters(Current); }
				}
				if (Replacement && Replacement != Current) { Mesh->SetMaterial(Slot, Replacement); }
			}
		}
	}

	auto RefreshActor = [this](AActor* Actor)
	{
		if (!Actor) { return; }
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes) { RefreshSurfaceWeatherMaterialsForTier(Mesh); }
	};
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Pair : SceneActors)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value) { RefreshActor(Actor.Get()); }
	}
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : SceneryActors)
	{
		RefreshActor(Pair.Value.Get());
	}
	for (const TPair<uint32, FPendingSceneryBuild>& Pair : PendingSceneryBuilds)
	{
		RefreshActor(Pair.Value.Actor.Get());
	}
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Pair : EnvCellActors)
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pair.Value) { RefreshActor(Actor.Get()); }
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

// authored_roof_weather.EXTERIOR_GATE: an authored exterior finish stays dry until its owner binds
// it and enables the gate. Finishes without the gate (glass, interiors) carry no weather stage.
static bool CarriesExteriorGate(const UMaterialInterface* Finish)
{
	float Gate = 0.0f;
	return Finish && Finish->GetScalarParameterValue(TEXT("AuthoredExterior"), Gate);
}

UMaterialInstanceDynamic* UAcWorldStreamer::ResolveSurfaceWeatherMID(
	UMaterialInterface* Source, uint32 Word, float ResponseStrength, uint8 SnowBindingClass,
	const FAcSurfaceWeatherProfile& Profile, uint32 InstanceKey,
	float BiomeMotionStrength, float BiomeMotionArchetype)
{
	if (Source == nullptr) { return nullptr; }
	// A component already carrying one of our wrappers must key the next block from its stable source,
	// not wrap a wrapper every time it crosses a landblock.
	if (const TWeakObjectPtr<UMaterialInterface>* Original = SurfaceWeatherSourceByWrapper.Find(Source);
		Original && Original->IsValid())
	{
		Source = Original->Get();
	}
	Source = ResolveStableSurfaceSource(Source);
	if (Source == nullptr) { return nullptr; }
	if (!BakedTerrain->IsCoverageWorldValid() || (BakedTerrain->HasCoverageRecord(Word) && ResolveCoverageTexture(Word) == nullptr))
	{
		ResponseStrength = 0.0f;
	}
	const uint8 ResponseClass = static_cast<uint8>(FMath::Clamp(
		FMath::RoundToInt(ResponseStrength * 255.0f), 0, 255));
	const uint8 BiomeMotionClass = static_cast<uint8>(FMath::Clamp(
		FMath::RoundToInt(BiomeMotionStrength * 255.0f), 0, 255));
	const uint8 BiomeMotionArchetypeClass = static_cast<uint8>(FMath::Clamp(
		FMath::RoundToInt(BiomeMotionArchetype * 255.0f), 0, 255));
	const FAcWeatherMaterialKey Key{
		Word, Source, ResponseClass, SnowBindingClass, BiomeMotionClass,
		BiomeMotionArchetypeClass, InstanceKey, Profile.Name,
		Assets ? Assets->GetSurfaceShaderGeneration() : 0};
	if (UMaterialInstanceDynamic** Cached = SurfaceWeatherMIDCache.Find(Key))
	{
		return *Cached;
	}
	UMaterialInterface* Parent = Assets
		? Assets->ResolveSurfaceShaderVariant(Source, IsVolcanicStudyLandblock(Word),
			false) : Source;
	// Defense in depth (same rule as BindStaticSurfaceSnow): UE cannot build a MID from a dynamic
	// parent, and a parentless (malformed) MID has no base to resolve to. Creating from either
	// yields a parentless MID that renders as the default material, so leave the slot untouched.
	if (Parent == nullptr || Cast<UMaterialInstanceDynamic>(Parent)) { return nullptr; }
	UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Parent, this);
	if (MID == nullptr) { return nullptr; }
	// Copies the complete effective uniform contract from either a MIC or MID. CopyParameterOverrides
	// only handled MIDs and silently lost Surface-DID constants when the stable source was a MIC.
	MID->CopyMaterialUniformParameters(Source);
	MID->SetScalarParameterValue(TEXT("SurfaceResponseStrength"), ResponseClass / 255.0f);
	MID->SetScalarParameterValue(TEXT("SurfacePorosity"), Profile.Porosity);
	MID->SetScalarParameterValue(TEXT("SurfaceWetDarkeningTarget"), Profile.WetDarkening);
	MID->SetScalarParameterValue(TEXT("SurfaceWetRoughnessTarget"), Profile.WetRoughness);
	MID->SetScalarParameterValue(TEXT("SurfaceWetSpecularTarget"), Profile.WetSpecular);
	MID->SetScalarParameterValue(TEXT("SurfaceSnowRetention"), Profile.SnowRetention);
	MID->SetVectorParameterValue(TEXT("SurfaceDebugColor"),
		SurfaceDebugColorForFamily(Profile.PhysicalFamily));
	const bool bMovingSurface = ResponseStrength < 0.8f;
	if (bMovingSurface && Profile.PhysicalFamily == FName(TEXT("Neutral")))
	{
		// Neutral is also the audited world fallback, so keep its established wet contrast for
		// buildings/statics. Only unprovenanced mirrored dynamic surfaces receive the restrained
		// skin/hair response accepted by the character pass.
		MID->SetScalarParameterValue(TEXT("SurfaceWetDarkeningTarget"), MovingNeutralWetDarkening);
		MID->SetScalarParameterValue(TEXT("SurfaceWetRoughnessTarget"), MovingNeutralWetRoughness);
		MID->SetScalarParameterValue(TEXT("SurfaceWetSpecularTarget"), MovingNeutralWetSpecular);
		MID->SetScalarParameterValue(TEXT("SurfaceSnowRetention"), MovingNeutralSnowRetention);
	}
	MID->SetScalarParameterValue(TEXT("SurfaceVerticalResponse"), bMovingSurface ? 0.85f : 0.35f);
	MID->SetScalarParameterValue(TEXT("SurfaceExteriorWallResponse"), bMovingSurface ? 0.0f : 0.20f);
	MID->SetScalarParameterValue(TEXT("SurfaceWallRainProbeCm"), bMovingSurface ? 0.0f : 100.0f);
	MID->SetScalarParameterValue(TEXT("SurfaceSnowVerticalResponse"), bMovingSurface ? 0.03f : 0.0f);
	MID->SetScalarParameterValue(TEXT("SurfaceSnowPresentationScale"), bMovingSurface ? 1.5f : 1.0f);
	MID->SetScalarParameterValue(TEXT("SurfaceSnowWorldProjection"), bMovingSurface ? 0.0f : 1.0f);
	MID->SetScalarParameterValue(TEXT("SurfaceRunoffStrength"), bMovingSurface ? 0.0f : 1.0f);
	// Preserve the Surface-DID-authored wet targets inherited from the source MIC. Moving-object
	// wrappers suppress roof runoff, but must not flatten glass, foliage, and impermeable surfaces
	// back to one generic roughness value.
	MID->SetScalarParameterValue(TEXT("SurfaceSnowUseInstanceData"), SnowBindingClass == 1 ? 1.0f : 0.0f);
	MID->SetScalarParameterValue(TEXT("BiomeMotionStrength"), BiomeMotionClass / 255.0f);
	MID->SetScalarParameterValue(TEXT("BiomeMotionArchetype"),
		FMath::Clamp(BiomeMotionArchetype, 0.0f, 1.0f));
	if (SnowBindingClass == 2)
	{
		MID->SetScalarParameterValue(TEXT("SurfaceSnowHistory"), 0.0f);
		MID->SetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"), 0.0f);
	}
	BindSurfaceCoverage(*MID, Word);
	// The exterior gate waits for landblock coverage, which this wrapper carries. An authored part
	// re-wrapped here (a mirrored object's parts on a landblock change) keeps the response its
	// owner enabled; an env cell's wrapper still scales it to nothing.
	if (CarriesExteriorGate(Source)) { MID->SetScalarParameterValue(TEXT("AuthoredExterior"), 1.0f); }
	RegisterSurfaceWeatherWrapper(Key, *MID, *Source);
	return MID;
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

void UAcWorldStreamer::RegisterSurfaceWeatherWrapper(const FAcWeatherMaterialKey& Key,
	UMaterialInstanceDynamic& MID, UMaterialInterface& Source)
{
	SurfaceWeatherMIDRoots.Add(&MID);
	SurfaceWeatherMIDCache.Add(Key, &MID);
	SurfaceWeatherSourceByWrapper.Add(&MID, &Source);
	SurfaceWeatherKeyByWrapper.Add(&MID, Key);
	SurfaceWeatherSourceRoots.AddUnique(&Source);
}

UMaterialInstanceDynamic* UAcWorldStreamer::BindAuthoredSurfaceWeather(UMeshComponent& Visual, int32 Slot,
	UMaterialInterface* NativeWrapper, FName Identity, bool bExposedSurface)
{
	UMaterialInterface* Authored = Visual.GetMaterial(Slot);
	if (const TWeakObjectPtr<UMaterialInterface>* Original = SurfaceWeatherSourceByWrapper.Find(Authored);
		Original && Original->IsValid())
	{
		Authored = Original->Get();
	}
	// A streaming-in shell can still wear the effects domain's transient fade over its wrapper.
	NativeWrapper = NativeWrapper ? ResolveStableSurfaceSource(NativeWrapper) : nullptr;
	const FAcWeatherMaterialKey* Native = NativeWrapper ? SurfaceWeatherKeyByWrapper.Find(NativeWrapper) : nullptr;
	if (!Assets || !Authored || !Native) { return nullptr; }
	// Match an ordinary exposed scene object's gate, including its quantization,
	// so the ramp and its separately owned bank darken by the same amount.
	const uint8 ResponseClass = bExposedSurface
		? static_cast<uint8>(FMath::RoundToInt(DefaultObjectWeatherResponseStrength * 255.0f)) : Native->ResponseClass;
	const FAcWeatherMaterialKey Key{
		Native->LandblockWord, Authored, ResponseClass, Native->SnowBindingClass, 0, 0,
		Native->InstanceKey, Identity, Assets->GetSurfaceShaderGeneration()};
	UMaterialInstanceDynamic* MID = SurfaceWeatherMIDCache.FindRef(Key);
	if (!MID)
	{
		UMaterialInterface* Parent = Assets->ResolveSurfaceShaderVariant(Authored,
			IsVolcanicStudyLandblock(Key.LandblockWord),
			false);
		// See ResolveSurfaceWeatherMID: never build a wrapper from a dynamic/parentless parent.
		if (!Parent || Cast<UMaterialInstanceDynamic>(Parent)) { return nullptr; }
		MID = UMaterialInstanceDynamic::Create(Parent, this);
		if (!MID) { return nullptr; }
		// Keep every authored weather target; only the native gate scales the authored strength.
		MID->CopyMaterialUniformParameters(Authored);
		float AuthoredStrength = 0.0f;
		Authored->GetScalarParameterValue(TEXT("SurfaceResponseStrength"), AuthoredStrength);
		MID->SetScalarParameterValue(TEXT("SurfaceResponseStrength"),
			Key.ResponseClass / 255.0f * AuthoredStrength);
		BindSurfaceCoverage(*MID, Key.LandblockWord);
		if (CarriesExteriorGate(Authored))
		{
			MID->SetScalarParameterValue(TEXT("AuthoredExterior"), 1.0f);
		}
		RegisterSurfaceWeatherWrapper(Key, *MID, *Authored);
	}
	Visual.SetMaterial(Slot, MID);
	return MID;
}

bool UAcWorldStreamer::BindOwnedExteriorWeather(UMaterialInstanceDynamic& Owned, UMaterialInterface* NativeWrapper)
{
	NativeWrapper = NativeWrapper ? ResolveStableSurfaceSource(NativeWrapper) : nullptr;
	const FAcWeatherMaterialKey* Native = NativeWrapper ? SurfaceWeatherKeyByWrapper.Find(NativeWrapper) : nullptr;
	if (!Native || !Owned.Parent || !CarriesExteriorGate(&Owned)) { return false; }
	// The parent's value is the authored strength; the MID may already carry a scaled one.
	float AuthoredStrength = 0.0f;
	Owned.Parent->GetScalarParameterValue(TEXT("SurfaceResponseStrength"), AuthoredStrength);
	Owned.SetScalarParameterValue(TEXT("SurfaceResponseStrength"), Native->ResponseClass / 255.0f * AuthoredStrength);
	BindSurfaceCoverage(Owned, Native->LandblockWord);
	Owned.SetScalarParameterValue(TEXT("AuthoredExterior"), 1.0f);
	return true;
}

UMaterialInterface* UAcWorldStreamer::GetSurfaceWeatherSource(const UMaterialInterface* Material) const
{
	const TWeakObjectPtr<UMaterialInterface>* Source =
		Material ? SurfaceWeatherSourceByWrapper.Find(const_cast<UMaterialInterface*>(Material)) : nullptr;
	return Source ? Source->Get() : nullptr;
}

bool UAcWorldStreamer::IsCurrentSurfaceWeather(const UMaterialInterface* Material) const
{
	const FAcWeatherMaterialKey* Key =
		Material ? SurfaceWeatherKeyByWrapper.Find(const_cast<UMaterialInterface*>(Material)) : nullptr;
	return Key && Assets && Key->ShaderGeneration == Assets->GetSurfaceShaderGeneration();
}

UMaterialInstanceDynamic* UAcWorldStreamer::BindPresentationSurfaceWeather(UMeshComponent& Visual, int32 Slot,
	UMaterialInterface* Original)
{
	if (!CarriesExteriorGate(Visual.GetMaterial(Slot))) { return nullptr; }
	UMaterialInterface* Native = Original && SurfaceWeatherKeyByWrapper.Contains(Original) ? Original : nullptr;
	if (!Native && Visual.GetOwner())
	{
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Visual.GetOwner());
		for (UStaticMeshComponent* Mesh : Meshes)
		{
			UMaterialInterface* Shell = Mesh->ComponentHasTag(TEXT("HoltburgBuildingShell")) && Mesh->GetNumMaterials() > 0
				? Mesh->GetMaterial(0) : nullptr;
			if (Shell && SurfaceWeatherKeyByWrapper.Contains(Shell))
			{
				Native = Shell;
				break;
			}
		}
	}
	UMaterialInstanceDynamic* Weather = BindAuthoredSurfaceWeather(Visual, Slot, Native, TEXT("PresentationExterior"),
		Visual.ComponentHasTag(TEXT("MattekarSandEntranceExposedRamp")));
	if (Weather) { Weather->SetScalarParameterValue(TEXT("AuthoredExterior"), 1.0f); }
	return Weather;
}

void UAcWorldStreamer::BindPlacedPartsWeather(const UMeshComponent& Source,
	TConstArrayView<UStaticMeshComponent*> Parts, FName Identity)
{
	const UWorld* World = Source.GetWorld();
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcWorldStreamer* Weather = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	if (Weather && Source.GetNumMaterials() > 0 && Weather->GetSurfaceWeatherSource(Source.GetMaterial(0)))
	{
		Weather->BindAuthoredExteriorWeather(Parts, Source.GetMaterial(0), Identity);
	}
}

void UAcWorldStreamer::BindAuthoredExteriorWeather(TConstArrayView<UStaticMeshComponent*> Parts,
	UMaterialInterface* NativeWrapper, FName Identity)
{
	int32 Gated = 0;
	int32 Bound = 0;
	const AActor* Owner = nullptr;
	for (UStaticMeshComponent* Part : Parts)
	{
		if (!Part) { continue; }
		for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot)
		{
			if (!CarriesExteriorGate(Part->GetMaterial(Slot))) { continue; }
			++Gated;
			Owner = Part->GetOwner();
			if (UMaterialInstanceDynamic* Weather = BindAuthoredSurfaceWeather(*Part, Slot, NativeWrapper, Identity))
			{
				Weather->SetScalarParameterValue(TEXT("AuthoredExterior"), 1.0f);
				++Bound;
			}
		}
	}
	if (Gated > 0 && Bound == 0)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s on %s stays dry: native slot wears %s, not a weather wrapper"),
			*Identity.ToString(), Owner ? *Owner->GetName() : TEXT("nothing"),
			NativeWrapper ? *NativeWrapper->GetName() : TEXT("nothing"));
	}
}

void UAcWorldStreamer::ShareStaticSurfaceWeather(const UMeshComponent& Source, UMeshComponent& Part)
{
	TOptional<FAcWeatherMaterialKey> Key;
	for (int32 Slot = 0; Slot < Source.GetNumMaterials() && !Key.IsSet(); ++Slot)
	{
		UMaterialInterface* Wrapper = ResolveStableSurfaceSource(Source.GetMaterial(Slot));
		if (const FAcWeatherMaterialKey* Found = Wrapper ? SurfaceWeatherKeyByWrapper.Find(Wrapper) : nullptr)
		{
			Key = *Found; // ApplySurfaceWeatherMaterials may reallocate the map Found points into
		}
	}
	// A mirrored object's wrappers carry its object id; the mirror's own pass wraps every part it adds.
	if (!Key.IsSet() || Key->InstanceKey != 0) { return; }
	ApplySurfaceWeatherMaterials(&Part, Key->LandblockWord, Key->ResponseClass / 255.0f, Key->SnowBindingClass);
	for (TPair<uint64, FAcStaticSnowBinding>& Pair : StaticSnowBindings)
	{
		FAcStaticSnowBinding& Binding = Pair.Value;
		if (Binding.Component.Get() != &Source) { continue; }
		// A split rebuilt after World Art toggles leaves its old parts' entries behind.
		Binding.Followers.RemoveAll([](const TWeakObjectPtr<UMeshComponent>& Follower) { return !Follower.IsValid(); });
		Binding.MaterialInstances.RemoveAll([](const TWeakObjectPtr<UMaterialInstanceDynamic>& MID) { return !MID.IsValid(); });
		Binding.Followers.Add(&Part);
		AddStaticSnowMaterials(Part, Binding);
		break;
	}
}

void UAcWorldStreamer::RefreshSurfaceWeatherDebugOverrides()
{
	const bool bIgnoreCoverage = SurfaceDebugOpenObjects() != 0;
	// Every live wrapper, not only the shared cache: per-placement snow and authored wrappers too.
	for (const TPair<TWeakObjectPtr<UMaterialInterface>, FAcWeatherMaterialKey>& Pair : SurfaceWeatherKeyByWrapper)
	{
		UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Pair.Key.Get());
		if (!MID) { continue; }
		const FAcBakedTerrainReader::FAcCoverageEntry* Entry = BakedTerrain->FindCoverage(Pair.Value.LandblockWord);
		MID->SetScalarParameterValue(TEXT("CoverageHasHeight"),
			Entry && Entry->bHasHeight && !bIgnoreCoverage ? 1.0f : 0.0f);
	}
}

void UAcWorldStreamer::ReleaseSurfaceWeatherInstance(uint32 InstanceKey)
{
	if (InstanceKey == 0) { return; }
	// A wrapper can outlive its reusable cache entry while its actor drains.
	TSet<TWeakObjectPtr<UMaterialInterface>> ReleasedWrappers;
	for (auto It = SurfaceWeatherKeyByWrapper.CreateIterator(); It; ++It)
	{
		if (It.Value().InstanceKey == InstanceKey)
		{
			ReleasedWrappers.Add(It.Key());
			SurfaceWeatherMIDCache.Remove(It.Value());
			SurfaceWeatherSourceByWrapper.Remove(It.Key());
			It.RemoveCurrent();
		}
	}
	if (ReleasedWrappers.IsEmpty()) { return; }

	SurfaceWeatherMIDRoots.RemoveAllSwap(
		[&ReleasedWrappers](const TObjectPtr<UMaterialInstanceDynamic>& MID)
		{
			return ReleasedWrappers.Contains(MID.Get());
		});
	// Several mirrored objects can retire together. Rebuild once on the next
	// stream tick, retaining sources that still back another live wrapper.
	bSurfaceWeatherSourceRootsDirty = true;
}

void UAcWorldStreamer::PruneSurfaceWeatherCaches(const TSet<uint32>& KeepWords)
{
	bool bSameWindow = SurfaceWeatherKeepWords.Num() == KeepWords.Num();
	if (bSameWindow)
	{
		for (const uint32 Word : KeepWords)
		{
			if (!SurfaceWeatherKeepWords.Contains(Word)) { bSameWindow = false; break; }
		}
	}
	if (bSameWindow) { return; }
	SurfaceWeatherKeepWords = KeepWords;
	PruneTownWear(KeepWords);

	for (auto It = CoverageTextureCache.CreateIterator(); It; ++It)
	{
		if (!KeepWords.Contains(It.Key())) { It.RemoveCurrent(); }
	}
	CoverageTextureRoots.Empty(CoverageTextureCache.Num());
	for (const TPair<uint32, UTexture2D*>& Pair : CoverageTextureCache)
	{
		if (Pair.Value) { CoverageTextureRoots.Add(Pair.Value); }
	}

	for (auto It = SurfaceWeatherMIDCache.CreateIterator(); It; ++It)
	{
		if (!KeepWords.Contains(It.Key().LandblockWord)) { It.RemoveCurrent(); }
	}
	SurfaceWeatherMIDRoots.Empty(SurfaceWeatherMIDCache.Num());
	for (const TPair<FAcWeatherMaterialKey, UMaterialInstanceDynamic*>& Pair : SurfaceWeatherMIDCache)
	{
		if (Pair.Value) { SurfaceWeatherMIDRoots.Add(Pair.Value); }
	}
	RebuildSurfaceWeatherSourceRoots();
}

void UAcWorldStreamer::RebuildSurfaceWeatherSourceRoots()
{
	bSurfaceWeatherSourceRootsDirty = false;
	for (auto It = SurfaceWeatherSourceByWrapper.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || !It.Value().IsValid()) { It.RemoveCurrent(); }
	}
	for (auto It = SurfaceWeatherKeyByWrapper.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) { It.RemoveCurrent(); }
	}
	SurfaceWeatherSourceRoots.Empty(SurfaceWeatherSourceByWrapper.Num());
	// A window can contain thousands of per-placement wrappers. AddUnique on the root
	// array scans every preceding source for each wrapper (quadratic at landblock crossings).
	TSet<UMaterialInterface*> UniqueSources;
	UniqueSources.Reserve(SurfaceWeatherSourceByWrapper.Num());
	for (const TPair<TWeakObjectPtr<UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>>& Pair :
		SurfaceWeatherSourceByWrapper)
	{
		if (UMaterialInterface* Source = Pair.Value.Get())
		{
			bool bAlreadyPresent = false;
			UniqueSources.Add(Source, &bAlreadyPresent);
			if (!bAlreadyPresent) { SurfaceWeatherSourceRoots.Add(Source); }
		}
	}
}

void UAcWorldStreamer::RefreshSurfaceWeatherMaterialsForTier(UMeshComponent* Mesh)
{
	if (!Mesh || !Assets) { return; }
	const bool bOwnsTierMaterials = Mesh->ComponentHasTag(AcSurfaceTier::OwnedMaterialsTag);
	for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
	{
		UMaterialInterface* Current = Mesh->GetMaterial(Slot);
		const TWeakObjectPtr<UMaterialInterface>* SourceWeak =
			SurfaceWeatherSourceByWrapper.Find(Current);
		const FAcWeatherMaterialKey* OldKey = SurfaceWeatherKeyByWrapper.Find(Current);
		UMaterialInterface* Source = SourceWeak ? SourceWeak->Get() : nullptr;
		if (!Source || !OldKey)
		{
			// A mirrored actor's own copy of a shared runtime material (OwnSharedSurfaceWeatherMaterials) follows
			// the tier as a tagged owner's MIDs do.
			const bool bActorCopy = Current && Mesh->GetOwner() && Current->GetOuter() == Mesh->GetOwner();
			if (bOwnsTierMaterials || bActorCopy) { RebaseOwnedSurfaceTier(*Mesh, Slot); }
			continue;
		}
		// A per-placement wrapper (static snow binding) carries its own snow history, so it is
		// rebuilt alone rather than swapped for the shared wrapper of the same key.
		const bool bShared = SurfaceWeatherMIDCache.FindRef(*OldKey) == Current;
		UMaterialInstanceDynamic* Replacement = RebuildSurfaceWeatherWrapper(*Current, *Source, *OldKey, bShared);
		if (Replacement && Replacement != Current) { Mesh->SetMaterial(Slot, Replacement); }
	}
}

UMaterialInstanceDynamic* UAcWorldStreamer::RebuildSurfaceWeatherWrapper(UMaterialInterface& Current,
	UMaterialInterface& Source, const FAcWeatherMaterialKey& OldKey, bool bShared)
{
	FAcWeatherMaterialKey NewKey = OldKey;
	NewKey.Source = &Source;
	NewKey.ShaderGeneration = Assets->GetSurfaceShaderGeneration();
	if (UMaterialInstanceDynamic** Cached = bShared ? SurfaceWeatherMIDCache.Find(NewKey) : nullptr)
	{
		return *Cached;
	}
	UMaterialInterface* Variant = Assets->ResolveSurfaceShaderVariant(
		&Source, IsVolcanicStudyLandblock(NewKey.LandblockWord),
		false);
	// See ResolveSurfaceWeatherMID: never build a wrapper from a dynamic/parentless parent.
	if (Variant == nullptr || Cast<UMaterialInstanceDynamic>(Variant)) { return nullptr; }
	UMaterialInstanceDynamic* Replacement = UMaterialInstanceDynamic::Create(Variant, this);
	if (!Replacement) { return nullptr; }
	Replacement->CopyMaterialUniformParameters(&Current);
	if (bShared)
	{
		RegisterSurfaceWeatherWrapper(NewKey, *Replacement, Source);
	}
	else
	{
		SurfaceWeatherSourceByWrapper.Add(Replacement, &Source);
		SurfaceWeatherKeyByWrapper.Add(Replacement, NewKey);
	}
	return Replacement;
}

bool UAcWorldStreamer::GetSurfaceWeatherKey(const UMaterialInterface* Wrapper, FAcWeatherMaterialKey& OutKey) const
{
	const FAcWeatherMaterialKey* Key =
		Wrapper ? SurfaceWeatherKeyByWrapper.Find(const_cast<UMaterialInterface*>(Wrapper)) : nullptr;
	if (!Key || !Key->Source) { return false; }
	OutKey = *Key;
	return true;
}

UMaterialInstanceDynamic* UAcWorldStreamer::RefreshSetAsideSurfaceWeather(UMaterialInterface& Wrapper,
	const FAcWeatherMaterialKey& Key)
{
	if (!Assets || !Key.Source || Key.ShaderGeneration == Assets->GetSurfaceShaderGeneration()) { return nullptr; }
	// The set-aside wrapper is no longer in the cache, so it is rebuilt as its own wrapper.
	return RebuildSurfaceWeatherWrapper(Wrapper, *Key.Source, Key, false);
}

void UAcWorldStreamer::RebaseOwnedSurfaceTier(UMeshComponent& Mesh, int32 Slot)
{
	// Only the owner's own MIDs: a raw slot is a shared asset, and a transient dissolve override
	// belongs to the effects domain, which re-applies it over whatever is bound.
	UMaterialInstanceDynamic* Current = Cast<UMaterialInstanceDynamic>(Mesh.GetMaterial(Slot));
	if (!Current || !Current->Parent || ResolveStableSurfaceSource(Current) != Current) { return; }
	UMaterialInterface* Variant = Assets->ResolveSurfaceShaderVariant(Current);
	if (!Variant || Variant == Current->Parent || Cast<UMaterialInstanceDynamic>(Variant)) { return; }
	if (UMaterialInstanceDynamic* Replacement = UMaterialInstanceDynamic::Create(Variant, Current->GetOuter()))
	{
		Replacement->CopyMaterialUniformParameters(Current);
		Mesh.SetMaterial(Slot, Replacement);
	}
}

void UAcWorldStreamer::PurgeStaleSurfaceWeatherGenerations(uint64 KeepGeneration)
{
	for (auto It = SurfaceWeatherMIDCache.CreateIterator(); It; ++It)
	{
		if (It.Key().ShaderGeneration != KeepGeneration) { It.RemoveCurrent(); }
	}
	TSet<UMaterialInstanceDynamic*> Kept;
	SurfaceWeatherMIDRoots.Reset(SurfaceWeatherMIDCache.Num());
	for (const TPair<FAcWeatherMaterialKey, UMaterialInstanceDynamic*>& Pair : SurfaceWeatherMIDCache)
	{
		if (Pair.Value)
		{
			Kept.Add(Pair.Value);
			SurfaceWeatherMIDRoots.Add(Pair.Value);
		}
	}
	// Per-placement wrappers live outside the cache (their component holds them); keep the ones
	// already rebuilt for this generation.
	for (const TPair<TWeakObjectPtr<UMaterialInterface>, FAcWeatherMaterialKey>& Pair : SurfaceWeatherKeyByWrapper)
	{
		if (Pair.Value.ShaderGeneration == KeepGeneration)
		{
			if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Pair.Key.Get())) { Kept.Add(MID); }
		}
	}
	for (auto It = SurfaceWeatherSourceByWrapper.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || !Kept.Contains(Cast<UMaterialInstanceDynamic>(It.Key().Get())))
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = SurfaceWeatherKeyByWrapper.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || !Kept.Contains(Cast<UMaterialInstanceDynamic>(It.Key().Get())))
		{
			It.RemoveCurrent();
		}
	}
	SurfaceWeatherSourceRoots.Reset();
	for (const TPair<TWeakObjectPtr<UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>>& Pair :
		SurfaceWeatherSourceByWrapper)
	{
		if (Pair.Value.IsValid()) { SurfaceWeatherSourceRoots.AddUnique(Pair.Value.Get()); }
	}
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
		UMaterialInstanceDynamic* Shared = Cast<UMaterialInstanceDynamic>(Mesh.GetMaterial(Slot));
		if (!Shared || IsComponentOwnedMaterial(Shared) || IsActorSurfaceWeatherMaterial(*Shared, Owner))
		{
			continue;
		}
		// A fade the effects domain put on (or one whose source it lost) stays: it reapplies its own over what
		// the slot wears.
		if (ResolveStableSurfaceSource(Shared) != Shared)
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
		Mesh.SetMaterial(Slot, Own);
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
		if (AcVegetationWind::ClassifyWorldArt(MeshPath) != AcVegetationWind::EClass::None &&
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
		if (UMaterialInstanceDynamic* Weather = ResolveSurfaceWeatherMID(
			Current, LandblockWord, ResponseStrength, SnowBindingClass, Profile, InstanceKey,
			BiomeMotionStrength, BiomeMotionArchetype))
		{
			Weather->SetScalarParameterValue(TEXT("BiomeSnowDusting"), BiomeSnowDusting);
			Weather->SetVectorParameterValue(TEXT("BiomeColorTint"), BiomeColorTint);
			if (Weather != Current) { Mesh->SetMaterial(Slot, Weather); }
		}
	}
}
