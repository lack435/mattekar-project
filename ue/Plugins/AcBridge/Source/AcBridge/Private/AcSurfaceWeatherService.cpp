#include "AcSurfaceWeatherService.h"

#include "AcAssetLibrary.h"
#include "AcBakedTerrainReader.h"
#include "AcBridgeLog.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"

#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectGlobals.h"

using AcWorldStreamerPrivate::IsVolcanicStudyLandblock;
using AcWorldStreamerPrivate::SurfaceDebugOpenObjects;

static constexpr float MovingNeutralWetDarkening = 0.78f;
static constexpr float MovingNeutralWetRoughness = 0.76f;
static constexpr float MovingNeutralWetSpecular = 0.16f;
static constexpr float MovingNeutralSnowRetention = 0.72f;

static FLinearColor SurfaceDebugColorForFamily(const FName Family)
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

static bool MaterialChainMatchesBases(const UMaterialInterface* Material,
	const TSet<const UMaterialInterface*>& Bases)
{
	const UMaterialInterface* Cursor = Material;
	for (int32 Depth = 0; Cursor && Depth < 16; ++Depth)
	{
		if (Bases.Contains(Cursor))
		{
			return true;
		}
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Cursor);
		Cursor = Instance ? Instance->Parent : nullptr;
	}
	return false;
}

// authored_roof_weather.EXTERIOR_GATE: an authored exterior finish stays dry until its owner binds
// it and enables the gate. Finishes without the gate (glass, interiors) carry no weather stage.
static bool CarriesExteriorGate(const UMaterialInterface* Finish)
{
	float Gate = 0.0f;
	return Finish && Finish->GetScalarParameterValue(TEXT("AuthoredExterior"), Gate);
}

UAcWorldStreamer& UAcSurfaceWeatherService::GetStreamer() const
{
	return *CastChecked<UAcWorldStreamer>(GetOuter());
}

UMaterialInstanceDynamic* UAcSurfaceWeatherService::ResolveSurfaceWeatherMID(
	UMaterialInterface* Source, uint32 Word, float ResponseStrength, uint8 SnowBindingClass,
	const FAcSurfaceWeatherProfile& Profile, uint32 InstanceKey,
	float BiomeMotionStrength, float BiomeMotionArchetype)
{
	if (Source == nullptr) { return nullptr; }
	UAcWorldStreamer& Streamer = GetStreamer();
	UAcAssetLibrary* Assets = Streamer.Assets;
	// Unwrap any transient dissolve override before SourceByWrapper so a dissolve MID wrapping
	// one of our weather wrappers resolves all the way back to the original finish instead of
	// keying a new wrapper over the old wrapper (#9062).
	Source = Streamer.ResolveStableSurfaceSource(Source);
	if (Source == nullptr) { return nullptr; }
	// A component already carrying one of our wrappers must key the next block from its stable source,
	// not wrap a wrapper every time it crosses a landblock.
	if (const TWeakObjectPtr<UMaterialInterface>* Original = SourceByWrapper.Find(Source);
		Original && Original->IsValid())
	{
		Source = Original->Get();
	}
	Source = Streamer.ResolveStableSurfaceSource(Source);
	if (Source == nullptr) { return nullptr; }
	if (!Streamer.BakedTerrain->IsCoverageWorldValid() ||
		(Streamer.BakedTerrain->HasCoverageRecord(Word) && Streamer.ResolveCoverageTexture(Word) == nullptr))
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
	if (UMaterialInstanceDynamic** Cached = MIDCache.Find(Key))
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
	UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Parent, &Streamer);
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
	Streamer.BindSurfaceCoverage(*MID, Word);
	// The exterior gate waits for landblock coverage, which this wrapper carries. An authored part
	// re-wrapped here (a mirrored object's parts on a landblock change) keeps the response its
	// owner enabled; an env cell's wrapper still scales it to nothing.
	if (CarriesExteriorGate(Source)) { MID->SetScalarParameterValue(TEXT("AuthoredExterior"), 1.0f); }
	RegisterSurfaceWeatherWrapper(Key, *MID, *Source);
	return MID;
}

void UAcSurfaceWeatherService::RegisterSurfaceWeatherWrapper(const FAcWeatherMaterialKey& Key,
	UMaterialInstanceDynamic& MID, UMaterialInterface& Source)
{
	MIDRoots.Add(&MID);
	MIDCache.Add(Key, &MID);
	SourceByWrapper.Add(&MID, &Source);
	SetWrapperKey(MID, Key);
	SourceRoots.Add(&Source);
}

void UAcSurfaceWeatherService::SetWrapperKey(UMaterialInstanceDynamic& Wrapper, const FAcWeatherMaterialKey& Key)
{
	KeyByWrapper.Add(&Wrapper, Key);
	if (Key.InstanceKey == 0) { return; }
	TArray<TWeakObjectPtr<UMaterialInterface>>& Wrappers = WrappersByInstance.FindOrAdd(Key.InstanceKey);
	if (Wrappers.Num() == Wrappers.Max())
	{
		// An object that lives long takes new wrappers at every landblock: drop the dead ones before growing.
		Wrappers.RemoveAllSwap([](const TWeakObjectPtr<UMaterialInterface>& Listed) { return !Listed.IsValid(); },
			EAllowShrinking::No);
	}
	Wrappers.Add(&Wrapper);
}

void UAcSurfaceWeatherService::RegisterStaticSnowWrapper(UMaterialInstanceDynamic& MID, UMaterialInterface& Current)
{
	UMaterialInterface* OriginalSource = &Current;
	if (const TWeakObjectPtr<UMaterialInterface>* Original =
		SourceByWrapper.Find(&Current); Original && Original->IsValid())
	{
		OriginalSource = Original->Get();
	}
	SourceByWrapper.Add(&MID, OriginalSource);
	SourceRoots.Add(OriginalSource);
	// The per-placement wrapper keeps the shared wrapper's key (but stays out of the shared
	// cache), so shader tier changes and the coverage debug override reach it (issue #2701).
	if (const FAcWeatherMaterialKey* Key = KeyByWrapper.Find(&Current))
	{
		const FAcWeatherMaterialKey SharedKey = *Key; // Add may reallocate the map Key points into
		SetWrapperKey(MID, SharedKey);
	}
}

UMaterialInstanceDynamic* UAcSurfaceWeatherService::BindAuthoredSurfaceWeather(UMeshComponent& Visual, int32 Slot,
	UMaterialInterface* NativeWrapper, FName Identity, bool bExposedSurface)
{
	UAcWorldStreamer& Streamer = GetStreamer();
	UAcAssetLibrary* Assets = Streamer.Assets;
	UMaterialInterface* Authored = Visual.GetMaterial(Slot);
	if (const TWeakObjectPtr<UMaterialInterface>* Original = SourceByWrapper.Find(Authored);
		Original && Original->IsValid())
	{
		Authored = Original->Get();
	}
	// A streaming-in shell can still wear the effects domain's transient fade over its wrapper.
	NativeWrapper = NativeWrapper ? Streamer.ResolveStableSurfaceSource(NativeWrapper) : nullptr;
	const FAcWeatherMaterialKey* Native = NativeWrapper ? KeyByWrapper.Find(NativeWrapper) : nullptr;
	if (!Assets || !Authored || !Native) { return nullptr; }
	// Match an ordinary exposed scene object's gate, including its quantization,
	// so the ramp and its separately owned bank darken by the same amount.
	const uint8 ResponseClass = bExposedSurface
		? static_cast<uint8>(FMath::RoundToInt(UAcWorldStreamer::DefaultObjectWeatherResponseStrength * 255.0f))
		: Native->ResponseClass;
	const FAcWeatherMaterialKey Key{
		Native->LandblockWord, Authored, ResponseClass, Native->SnowBindingClass, 0, 0,
		Native->InstanceKey, Identity, Assets->GetSurfaceShaderGeneration()};
	UMaterialInstanceDynamic* MID = MIDCache.FindRef(Key);
	if (!MID)
	{
		UMaterialInterface* Parent = Assets->ResolveSurfaceShaderVariant(Authored,
			IsVolcanicStudyLandblock(Key.LandblockWord),
			false);
		// See ResolveSurfaceWeatherMID: never build a wrapper from a dynamic/parentless parent.
		if (!Parent || Cast<UMaterialInstanceDynamic>(Parent)) { return nullptr; }
		MID = UMaterialInstanceDynamic::Create(Parent, &Streamer);
		if (!MID) { return nullptr; }
		// Keep every authored weather target; only the native gate scales the authored strength.
		MID->CopyMaterialUniformParameters(Authored);
		float AuthoredStrength = 0.0f;
		Authored->GetScalarParameterValue(TEXT("SurfaceResponseStrength"), AuthoredStrength);
		MID->SetScalarParameterValue(TEXT("SurfaceResponseStrength"),
			Key.ResponseClass / 255.0f * AuthoredStrength);
		// Snow lies in the pattern the original's does: in the world on a standing surface, along the UVs on a moving one.
		float SnowWorldProjection = 0.0f;
		NativeWrapper->GetScalarParameterValue(TEXT("SurfaceSnowWorldProjection"), SnowWorldProjection);
		MID->SetScalarParameterValue(TEXT("SurfaceSnowWorldProjection"), SnowWorldProjection);
		Streamer.BindSurfaceCoverage(*MID, Key.LandblockWord);
		if (CarriesExteriorGate(Authored))
		{
			MID->SetScalarParameterValue(TEXT("AuthoredExterior"), 1.0f);
		}
		RegisterSurfaceWeatherWrapper(Key, *MID, *Authored);
	}
	Visual.SetMaterial(Slot, MID);
	return MID;
}

bool UAcSurfaceWeatherService::BindOwnedExteriorWeather(UMaterialInstanceDynamic& Owned, UMaterialInterface* NativeWrapper)
{
	UAcWorldStreamer& Streamer = GetStreamer();
	NativeWrapper = NativeWrapper ? Streamer.ResolveStableSurfaceSource(NativeWrapper) : nullptr;
	const FAcWeatherMaterialKey* Native = NativeWrapper ? KeyByWrapper.Find(NativeWrapper) : nullptr;
	if (!Native || !Owned.Parent || !CarriesExteriorGate(&Owned)) { return false; }
	// The parent's value is the authored strength; the MID may already carry a scaled one.
	float AuthoredStrength = 0.0f;
	Owned.Parent->GetScalarParameterValue(TEXT("SurfaceResponseStrength"), AuthoredStrength);
	Owned.SetScalarParameterValue(TEXT("SurfaceResponseStrength"), Native->ResponseClass / 255.0f * AuthoredStrength);
	Streamer.BindSurfaceCoverage(Owned, Native->LandblockWord);
	Owned.SetScalarParameterValue(TEXT("AuthoredExterior"), 1.0f);
	return true;
}

const FAcWeatherMaterialKey* UAcSurfaceWeatherService::FindSurfaceWeatherKey(const UMaterialInterface* Wrapper) const
{
	return Wrapper ? KeyByWrapper.Find(const_cast<UMaterialInterface*>(Wrapper)) : nullptr;
}

UMaterialInterface* UAcSurfaceWeatherService::GetSurfaceWeatherSource(const UMaterialInterface* Material) const
{
	const TWeakObjectPtr<UMaterialInterface>* Source =
		Material ? SourceByWrapper.Find(const_cast<UMaterialInterface*>(Material)) : nullptr;
	return Source ? Source->Get() : nullptr;
}

bool UAcSurfaceWeatherService::IsCurrentSurfaceWeather(const UMaterialInterface* Material) const
{
	const FAcWeatherMaterialKey* Key =
		Material ? KeyByWrapper.Find(const_cast<UMaterialInterface*>(Material)) : nullptr;
	const UAcAssetLibrary* Assets = GetStreamer().Assets;
	return Key && Assets && Key->ShaderGeneration == Assets->GetSurfaceShaderGeneration();
}

UMaterialInstanceDynamic* UAcSurfaceWeatherService::BindPresentationSurfaceWeather(UMeshComponent& Visual, int32 Slot,
	UMaterialInterface* Original)
{
	if (!CarriesExteriorGate(Visual.GetMaterial(Slot))) { return nullptr; }
	UMaterialInterface* Native = Original && KeyByWrapper.Contains(Original) ? Original : nullptr;
	if (!Native && Visual.GetOwner())
	{
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Visual.GetOwner());
		for (UStaticMeshComponent* Mesh : Meshes)
		{
			UMaterialInterface* Shell = Mesh->ComponentHasTag(TEXT("HoltburgBuildingShell")) && Mesh->GetNumMaterials() > 0
				? Mesh->GetMaterial(0) : nullptr;
			if (Shell && KeyByWrapper.Contains(Shell))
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

void UAcSurfaceWeatherService::BindAuthoredExteriorWeather(TConstArrayView<UStaticMeshComponent*> Parts,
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

void UAcSurfaceWeatherService::RefreshSurfaceWeatherDebugOverrides(const FAcBakedTerrainReader& Terrain)
{
	const bool bIgnoreCoverage = SurfaceDebugOpenObjects() != 0;
	// Every live wrapper, not only the shared cache: per-placement snow and authored wrappers too.
	for (const TPair<TWeakObjectPtr<UMaterialInterface>, FAcWeatherMaterialKey>& Pair : KeyByWrapper)
	{
		UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Pair.Key.Get());
		if (!MID) { continue; }
		const FAcBakedTerrainReader::FAcCoverageEntry* Entry = Terrain.FindCoverage(Pair.Value.LandblockWord);
		MID->SetScalarParameterValue(TEXT("CoverageHasHeight"),
			Entry && Entry->bHasHeight && !bIgnoreCoverage ? 1.0f : 0.0f);
	}
}

void UAcSurfaceWeatherService::ReleaseSurfaceWeatherInstance(uint32 InstanceKey)
{
	if (InstanceKey == 0) { return; }
	TArray<TWeakObjectPtr<UMaterialInterface>> Wrappers;
	if (!WrappersByInstance.RemoveAndCopyValue(InstanceKey, Wrappers)) { return; }
	for (const TWeakObjectPtr<UMaterialInterface>& Wrapper : Wrappers)
	{
		// A wrapper can outlive its reusable cache entry while its actor drains.
		FAcWeatherMaterialKey Key;
		if (!KeyByWrapper.RemoveAndCopyValue(Wrapper, Key)) { continue; }
		MIDCache.Remove(Key);
		SourceByWrapper.Remove(Wrapper);
		MIDRoots.Remove(Cast<UMaterialInstanceDynamic>(Wrapper.Get()));
		// Several mirrored objects can retire together. Rebuild once before the next garbage
		// collection, retaining sources that still back another live wrapper.
		bSourceRootsDirty = true;
	}
}

bool UAcSurfaceWeatherService::SetKeepWindow(const TSet<uint32>& InKeepWords)
{
	bool bSameWindow = KeepWords.Num() == InKeepWords.Num();
	if (bSameWindow)
	{
		for (const uint32 Word : InKeepWords)
		{
			if (!KeepWords.Contains(Word)) { bSameWindow = false; break; }
		}
	}
	if (bSameWindow) { return false; }
	KeepWords = InKeepWords;
	return true;
}

void UAcSurfaceWeatherService::PruneToWindow(const TSet<uint32>& InKeepWords)
{
	for (auto It = MIDCache.CreateIterator(); It; ++It)
	{
		if (!InKeepWords.Contains(It.Key().LandblockWord)) { It.RemoveCurrent(); }
	}
	MIDRoots.Empty(MIDCache.Num());
	for (const TPair<FAcWeatherMaterialKey, UMaterialInstanceDynamic*>& Pair : MIDCache)
	{
		if (Pair.Value) { MIDRoots.Add(Pair.Value); }
	}
	RebuildSurfaceWeatherSourceRoots();
}

void UAcSurfaceWeatherService::RebuildSurfaceWeatherSourceRootsIfDirty()
{
	if (bSourceRootsDirty)
	{
		RebuildSurfaceWeatherSourceRoots();
	}
}

void UAcSurfaceWeatherService::RebuildSurfaceWeatherSourceRoots()
{
	bSourceRootsDirty = false;
	for (auto It = SourceByWrapper.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || !It.Value().IsValid()) { It.RemoveCurrent(); }
	}
	for (auto It = KeyByWrapper.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) { It.RemoveCurrent(); }
	}
	// What KeyByWrapper no longer holds leaves the lists by object too: an object of an earlier session is never released.
	for (auto It = WrappersByInstance.CreateIterator(); It; ++It)
	{
		It.Value().RemoveAllSwap([this](const TWeakObjectPtr<UMaterialInterface>& Listed)
			{
				return !KeyByWrapper.Contains(Listed);
			});
		if (It.Value().IsEmpty()) { It.RemoveCurrent(); }
	}
	SourceRoots.Empty(SourceByWrapper.Num());
	for (const TPair<TWeakObjectPtr<UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>>& Pair :
		SourceByWrapper)
	{
		if (UMaterialInterface* Source = Pair.Value.Get())
		{
			SourceRoots.Add(Source);
		}
	}
}

void UAcSurfaceWeatherService::CollectStaleAuthoredWrappers(const TSet<const UMaterialInterface*>& LoadedBases,
	TSet<const UMaterialInterface*>& OutStaleWrappers, TSet<const UMaterialInterface*>& OutStaleSharedWrappers)
{
	for (auto It = MIDCache.CreateIterator(); It; ++It)
	{
		UMaterialInstanceDynamic* MID = It.Value();
		if (MID && MaterialChainMatchesBases(It.Key().Source, LoadedBases))
		{
			OutStaleSharedWrappers.Add(MID);
			OutStaleWrappers.Add(MID);
			MIDRoots.Remove(MID);
			It.RemoveCurrent();
		}
	}
	for (const TPair<TWeakObjectPtr<UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>>& Pair :
		SourceByWrapper)
	{
		const UMaterialInterface* Wrapper = Pair.Key.Get();
		const UMaterialInterface* Source = Pair.Value.Get();
		if (Wrapper && Source && !OutStaleWrappers.Contains(Wrapper) && MaterialChainMatchesBases(Source, LoadedBases))
		{
			OutStaleWrappers.Add(Wrapper);
		}
	}
}

void UAcSurfaceWeatherService::ForgetStaleAuthoredWrappers(const FAcAuthoredTierRefreshScope& Scope)
{
	bool bRemovedAny = false;
	for (const UMaterialInterface* OldWrapper : Scope.StaleWrappers)
	{
		UMaterialInterface* MutableWrapper = const_cast<UMaterialInterface*>(OldWrapper);
		if (KeyByWrapper.Remove(MutableWrapper) > 0 ||
			Scope.ReplacedKeylessWrappers.Contains(OldWrapper))
		{
			if (SourceByWrapper.Remove(MutableWrapper) > 0)
			{
				bRemovedAny = true;
			}
		}
	}
	if (bRemovedAny)
	{
		bSourceRootsDirty = true;
	}
}

void UAcSurfaceWeatherService::RefreshSurfaceWeatherMaterialsForTier(UMeshComponent* Mesh)
{
	UAcWorldStreamer& Streamer = GetStreamer();
	UAcAssetLibrary* Assets = Streamer.Assets;
	if (!Mesh || !Assets) { return; }
	const bool bOwnsTierMaterials = Mesh->ComponentHasTag(AcSurfaceTier::OwnedMaterialsTag);
	for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
	{
		UMaterialInterface* Current = Mesh->GetMaterial(Slot);
		const TWeakObjectPtr<UMaterialInterface>* SourceWeak =
			SourceByWrapper.Find(Current);
		const FAcWeatherMaterialKey* OldKey = KeyByWrapper.Find(Current);
		UMaterialInterface* Source = SourceWeak ? SourceWeak->Get() : nullptr;
		if (Source && !OldKey)
		{
			if (ActiveTierRefresh && !ActiveTierRefresh->StaleWrappers.Contains(Current))
			{
				continue;
			}
			// A per-placement snow wrapper built directly over an unkeyed authored finish
			// (AddStaticSnowMaterials) has a source mapping but no weather key. Rebuild it
			// onto the resolved tier variant, carry its snow parameters across, and keep
			// its source mapping alive for subsequent tier changes.
			UMaterialInterface* Variant = Assets->ResolveSurfaceShaderMaterial(Source);
			if (Variant && !Cast<UMaterialInstanceDynamic>(Variant))
			{
				const UMaterialInstanceDynamic* CurrentDynamic = Cast<UMaterialInstanceDynamic>(Current);
				if (!CurrentDynamic || CurrentDynamic->Parent != Variant)
				{
					if (UMaterialInstanceDynamic* Replacement = UMaterialInstanceDynamic::Create(Variant, &Streamer))
					{
						Replacement->CopyMaterialUniformParameters(Current);
						SourceByWrapper.Add(Replacement, Source);
						SourceRoots.Add(Source);
						Mesh->SetMaterial(Slot, Replacement);
						if (ActiveTierRefresh)
						{
							ActiveTierRefresh->bReplacedAny = true;
							ActiveTierRefresh->ReplacedKeylessWrappers.Add(Current);
						}
					}
				}
			}
			continue;
		}
		if (!Source || !OldKey)
		{
			// A mirrored actor's own copy of a shared runtime material (OwnSharedSurfaceWeatherMaterials) follows
			// the tier as a tagged owner's MIDs do.
			const bool bActorCopy = Current && Mesh->GetOwner() && Current->GetOuter() == Mesh->GetOwner();
			if ((bOwnsTierMaterials || bActorCopy) &&
				(!ActiveTierRefresh || MaterialChainMatchesBases(Current, ActiveTierRefresh->LoadedBases)))
			{
				RebaseOwnedSurfaceTier(*Mesh, Slot);
			}
			continue;
		}
		if (ActiveTierRefresh && !ActiveTierRefresh->StaleWrappers.Contains(Current))
		{
			continue;
		}
		// A per-placement wrapper (static snow binding) carries its own snow history, so it is
		// rebuilt alone rather than swapped for the shared wrapper of the same key.
		const bool bShared = ActiveTierRefresh
			? ActiveTierRefresh->StaleSharedWrappers.Contains(Current)
			: (MIDCache.FindRef(*OldKey) == Current);
		UMaterialInstanceDynamic* Replacement = RebuildSurfaceWeatherWrapper(*Current, *Source, *OldKey, bShared);
		if (Replacement && Replacement != Current)
		{
			Mesh->SetMaterial(Slot, Replacement);
			if (ActiveTierRefresh) { ActiveTierRefresh->bReplacedAny = true; }
		}
	}
}

UMaterialInstanceDynamic* UAcSurfaceWeatherService::RebuildSurfaceWeatherWrapper(UMaterialInterface& Current,
	UMaterialInterface& Source, const FAcWeatherMaterialKey& OldKey, bool bShared)
{
	UAcWorldStreamer& Streamer = GetStreamer();
	UAcAssetLibrary* Assets = Streamer.Assets;
	FAcWeatherMaterialKey NewKey = OldKey;
	NewKey.Source = &Source;
	NewKey.ShaderGeneration = Assets->GetSurfaceShaderGeneration();
	if (UMaterialInstanceDynamic** Cached = bShared ? MIDCache.Find(NewKey) : nullptr)
	{
		return *Cached;
	}
	UMaterialInterface* Variant = Assets->ResolveSurfaceShaderVariant(
		&Source, IsVolcanicStudyLandblock(NewKey.LandblockWord),
		false);
	// See ResolveSurfaceWeatherMID: never build a wrapper from a dynamic/parentless parent.
	if (Variant == nullptr || Cast<UMaterialInstanceDynamic>(Variant)) { return nullptr; }
	UMaterialInstanceDynamic* Replacement = UMaterialInstanceDynamic::Create(Variant, &Streamer);
	if (!Replacement) { return nullptr; }
	Replacement->CopyMaterialUniformParameters(&Current);
	if (bShared)
	{
		RegisterSurfaceWeatherWrapper(NewKey, *Replacement, Source);
	}
	else
	{
		SourceByWrapper.Add(Replacement, &Source);
		SetWrapperKey(*Replacement, NewKey);
	}
	return Replacement;
}

bool UAcSurfaceWeatherService::GetSurfaceWeatherKey(const UMaterialInterface* Wrapper, FAcWeatherMaterialKey& OutKey) const
{
	const FAcWeatherMaterialKey* Key =
		Wrapper ? KeyByWrapper.Find(const_cast<UMaterialInterface*>(Wrapper)) : nullptr;
	if (!Key || !Key->Source) { return false; }
	OutKey = *Key;
	return true;
}

UMaterialInstanceDynamic* UAcSurfaceWeatherService::RefreshSetAsideSurfaceWeather(UMaterialInterface& Wrapper,
	const FAcWeatherMaterialKey& Key)
{
	const UAcAssetLibrary* Assets = GetStreamer().Assets;
	if (!Assets || !Key.Source) { return nullptr; }
	if (Key.ShaderGeneration == Assets->GetSurfaceShaderGeneration() && IsCurrentSurfaceWeather(&Wrapper))
	{
		return nullptr;
	}
	// The set-aside wrapper is no longer in the cache, so it is rebuilt as its own wrapper.
	return RebuildSurfaceWeatherWrapper(Wrapper, *Key.Source, Key, false);
}

void UAcSurfaceWeatherService::RebaseOwnedSurfaceTier(UMeshComponent& Mesh, int32 Slot)
{
	UAcWorldStreamer& Streamer = GetStreamer();
	// Only the owner's own MIDs: a raw slot is a shared asset, and a transient dissolve override
	// belongs to the effects domain, which re-applies it over whatever is bound.
	UMaterialInstanceDynamic* Current = Cast<UMaterialInstanceDynamic>(Mesh.GetMaterial(Slot));
	if (!Current || !Current->Parent || Streamer.ResolveStableSurfaceSource(Current) != Current) { return; }
	UMaterialInterface* Variant = Streamer.Assets->ResolveSurfaceShaderVariant(Current);
	if (!Variant || Variant == Current->Parent || Cast<UMaterialInstanceDynamic>(Variant)) { return; }
	if (UMaterialInstanceDynamic* Replacement = UMaterialInstanceDynamic::Create(Variant, Current->GetOuter()))
	{
		Replacement->CopyMaterialUniformParameters(Current);
		Mesh.SetMaterial(Slot, Replacement);
	}
}

void UAcSurfaceWeatherService::PurgeStaleSurfaceWeatherGenerations(uint64 KeepGeneration,
	TSet<UMaterialInstanceDynamic*> Kept)
{
	for (auto It = MIDCache.CreateIterator(); It; ++It)
	{
		if (It.Key().ShaderGeneration != KeepGeneration) { It.RemoveCurrent(); }
	}
	MIDRoots.Empty(MIDCache.Num());
	for (const TPair<FAcWeatherMaterialKey, UMaterialInstanceDynamic*>& Pair : MIDCache)
	{
		if (Pair.Value)
		{
			Kept.Add(Pair.Value);
			MIDRoots.Add(Pair.Value);
		}
	}
	// Per-placement wrappers live outside the cache (their component holds them); keep the ones
	// already rebuilt for this generation.
	for (const TPair<TWeakObjectPtr<UMaterialInterface>, FAcWeatherMaterialKey>& Pair : KeyByWrapper)
	{
		if (Pair.Value.ShaderGeneration == KeepGeneration)
		{
			if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Pair.Key.Get())) { Kept.Add(MID); }
		}
	}
	for (auto It = SourceByWrapper.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || !Kept.Contains(Cast<UMaterialInstanceDynamic>(It.Key().Get())))
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = KeyByWrapper.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || !Kept.Contains(Cast<UMaterialInstanceDynamic>(It.Key().Get())))
		{
			It.RemoveCurrent();
		}
	}
	SourceRoots.Reset();
	for (const TPair<TWeakObjectPtr<UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>>& Pair :
		SourceByWrapper)
	{
		if (Pair.Value.IsValid()) { SourceRoots.Add(Pair.Value.Get()); }
	}
}

void UAcSurfaceWeatherService::RegisterGarbageCollect()
{
	if (PostGarbageCollectHandle.IsValid())
	{
		return;
	}
	PreGarbageCollectHandle = FCoreUObjectDelegates::GetPreGarbageCollectDelegate().AddWeakLambda(this,
		[this]()
		{
			RebuildSurfaceWeatherSourceRootsIfDirty();
		});
	PostGarbageCollectHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddWeakLambda(this,
		[this]()
		{
			RebuildSurfaceWeatherSourceRoots();
		});
}

void UAcSurfaceWeatherService::UnregisterGarbageCollect()
{
	if (PostGarbageCollectHandle.IsValid())
	{
		FCoreUObjectDelegates::GetPreGarbageCollectDelegate().Remove(PreGarbageCollectHandle);
		PreGarbageCollectHandle.Reset();
		FCoreUObjectDelegates::GetPostGarbageCollect().Remove(PostGarbageCollectHandle);
		PostGarbageCollectHandle.Reset();
	}
}

void UAcSurfaceWeatherService::BeginDestroy()
{
	UnregisterGarbageCollect();
	Super::BeginDestroy();
}

void UAcSurfaceWeatherService::Reset()
{
	UnregisterGarbageCollect();
	MIDCache.Empty();
	SourceByWrapper.Empty();
	KeyByWrapper.Empty();
	WrappersByInstance.Empty();
	KeepWords.Empty();
	MIDRoots.Empty();
	SourceRoots.Empty();
	bSourceRootsDirty = false;
}

void UAcSurfaceWeatherService::ResetSession()
{
	MIDCache.Empty();
	SourceByWrapper.Empty();
	KeepWords.Empty();
	MIDRoots.Empty();
	SourceRoots.Empty();
	bSourceRootsDirty = false;
}
