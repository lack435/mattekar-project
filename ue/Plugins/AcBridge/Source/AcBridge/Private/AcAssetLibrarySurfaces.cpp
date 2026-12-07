// UAcAssetLibrary surface-response members: the weather surface-response assets, the curated
// surface shader tier variants, and the per-slot weather-profile resolve. Moved verbatim from
// AcAssetLibrary.cpp; members of the same class, defined in their own translation unit.
#include "AcAssetLibrary.h"
#include "AcSurfaceWeatherManifestLoader.h"  // LoadSurfaceIdentityRegistry
#include "Util/AcManifest.h"
#include "AcBridgeLog.h"

#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticParameterSet.h"
#include "UObject/Package.h"

static constexpr int32 SurfaceShaderFamilyCount = 10;
static constexpr int32 SurfaceShaderTierCount = 4;
static const TCHAR* const SurfaceShaderFamilyNames[SurfaceShaderFamilyCount] = {TEXT("terrain"), TEXT("opaque"), TEXT("mask"), TEXT("blend"),
	TEXT("override"), TEXT("palette"), TEXT("palette_dissolve"), TEXT("body_dissolve"),
	TEXT("runtime_surface"), TEXT("runtime_opaque")};
static const TCHAR* const SurfaceShaderTierNames[SurfaceShaderTierCount] = {
	TEXT("off"), TEXT("low"), TEXT("high"), TEXT("ultra")};

static int32 SurfaceShaderFamilyIndex(const FString& Name)
{
	for (int32 Index = 0; Index < SurfaceShaderFamilyCount; ++Index)
	{
		if (Name == SurfaceShaderFamilyNames[Index]) { return Index; }
	}
	return INDEX_NONE;
}

static bool HasExpectedSurfaceTierSwitches(UMaterialInstanceConstant* Variant, int32 Tier)
{
	if (!Variant) { return false; }
	const FStaticParameterSet StaticParameters = Variant->GetStaticParameters();
	auto HasSwitch = [&StaticParameters](FName Name, bool Expected)
	{
		for (const FStaticSwitchParameter& Parameter : StaticParameters.StaticSwitchParameters)
		{
			if (Parameter.ParameterInfo.Name == Name)
			{
				return Parameter.bOverride && Parameter.Value == Expected;
			}
		}
		return false;
	};
	return HasSwitch(TEXT("SurfaceTierEnabled"), Tier > 0) &&
		HasSwitch(TEXT("SurfaceTierHigh"), Tier >= 2);
}

// Weather surface response (ADR 0016): load MPC_AcWeather. Like every other manifest this points at
// an asset import_assets.py generated locally; the runtime never parses DAT here. Absent manifest =
// feature inert (the domain fails closed to dry and the terrain material's response is a no-op).
void UAcAssetLibrary::LoadSurfaceResponseAssets()
{
	const FString Path = AcUtil::AcAuthoredManifestPath(TEXT("surface_assets.json"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogAcAssets, Log, TEXT("no surface-response assets at %s; surface response disabled"), *Path);
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(JsonReader, Root) || !Root.IsValid())
	{
		UE_LOG(LogAcAssets, Warning, TEXT("failed to parse surface-response assets %s"), *Path);
		return;
	}
	FString MpcPath;
	if (Root->TryGetStringField(TEXT("weather_mpc"), MpcPath))
	{
		WeatherMPC = LoadObject<UMaterialParameterCollection>(nullptr, *MpcPath);
	}
	FString BiomeMpcPath;
	if (Root->TryGetStringField(TEXT("biome_motion_mpc"), BiomeMpcPath))
	{
		BiomeMotionMPC = LoadObject<UMaterialParameterCollection>(nullptr, *BiomeMpcPath);
	}
	FString SnowMaterialPath;
	if (Root->TryGetStringField(TEXT("snow_accumulation_material"), SnowMaterialPath))
	{
		SnowAccumulationMaterial = LoadObject<UMaterialInterface>(nullptr, *SnowMaterialPath);
	}
	FString SnowShellPath;
	if (Root->TryGetStringField(TEXT("snow_shell_material"), SnowShellPath))
	{
		SnowShellMaterial = LoadObject<UMaterialInterface>(nullptr, *SnowShellPath);
	}
	UE_LOG(LogAcAssets, Log, TEXT("loaded surface-response assets: weather_mpc=%s biome_mpc=%s snow_accum=%s snow_shell=%s"),
		WeatherMPC ? TEXT("ok") : TEXT("MISSING"),
		BiomeMotionMPC ? TEXT("ok") : TEXT("MISSING"),
		SnowAccumulationMaterial ? TEXT("ok") : TEXT("MISSING"),
		SnowShellMaterial ? TEXT("ok") : TEXT("MISSING"));

	// Surface identity registry (surface_response.json schema 2) parses off the game thread on
	// cold start and is awaited on demand (ResolveSurfaceWeatherProfile) or on world entry.
	SurfaceIdentityRegistry.Reset();
	SurfaceIdentityLoadFuture = {};
	const FString RegistryPath = AcUtil::AcClassicRuntimeManifestPath(TEXT("surface_response.json"));
	if (TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe> Cached =
		AcAssetLibraryPrivate::FindCachedSurfaceIdentityRegistry(RegistryPath))
	{
		SurfaceIdentityRegistry = MoveTemp(Cached);
	}
	else
	{
		SurfaceIdentityLoadFuture =
			AcAssetLibraryPrivate::StartAsyncSurfaceIdentityRegistryLoad(RegistryPath);
	}
}

void UAcAssetLibrary::EnsureSurfaceIdentityRegistryLoaded() const
{
	if (SurfaceIdentityLoadFuture.IsValid())
	{
		SurfaceIdentityRegistry = SurfaceIdentityLoadFuture.Get();
		SurfaceIdentityLoadFuture = {};
	}
}

void UAcAssetLibrary::LoadSurfaceShaderVariants()
{
	bSurfaceShaderTierReady = false;
	SurfaceShaderVariants.Reset();
	SurfaceShaderFamilyBases.Reset();
	SurfaceShaderFamilyByBase.Reset();
	SurfaceShaderMaterials.Reset();
	NonVolcanicTerrainVariants.Reset();
	PendingAuthoredSurfaceTiers.Reset();
	const FString Path = AcUtil::AcAuthoredManifestPath(TEXT("surface_shader_variants.json"));
	FString Text;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	auto Fail = [this, &Path](const FString& Why)
	{
		SurfaceShaderVariants.Reset();
		SurfaceShaderFamilyBases.Reset();
		SurfaceShaderFamilyByBase.Reset();
		PendingAuthoredSurfaceTiers.Reset();
		bSurfaceShaderTierReady = false;
		SurfaceShaderTier = 0;
		UE_LOG(LogAcAssets, Warning,
			TEXT("surface shader variants rejected at %s (%s); surface response forced dry"),
			*Path, *Why);
	};
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		Fail(TEXT("manifest absent"));
		return;
	}
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	double SchemaVersion = 0.0;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->TryGetNumberField(TEXT("schema_version"), SchemaVersion) ||
		SchemaVersion != 1.0 ||
		!Root->TryGetArrayField(TEXT("variants"), Rows) ||
		Rows == nullptr || Rows->Num() != SurfaceShaderFamilyCount * SurfaceShaderTierCount)
	{
		Fail(TEXT("schema or row count"));
		return;
	}
	SurfaceShaderVariants.SetNumZeroed(SurfaceShaderFamilyCount * SurfaceShaderTierCount);
	SurfaceShaderFamilyBases.SetNumZeroed(SurfaceShaderFamilyCount);
	TBitArray<> Seen(false, SurfaceShaderFamilyCount * SurfaceShaderTierCount);
	for (const TSharedPtr<FJsonValue>& Value : *Rows)
	{
		const TSharedPtr<FJsonObject> Row = Value.IsValid() ? Value->AsObject() : nullptr;
		FString Family, TierName, SourcePath, ObjectPath, ClassName;
		int32 Tier = INDEX_NONE;
		if (!Row.IsValid() || !Row->TryGetStringField(TEXT("family"), Family) ||
			!Row->TryGetStringField(TEXT("tier"), TierName) ||
			!Row->TryGetStringField(TEXT("source"), SourcePath) ||
			!Row->TryGetStringField(TEXT("path"), ObjectPath) ||
			!Row->TryGetStringField(TEXT("class"), ClassName) ||
			!Row->TryGetNumberField(TEXT("tier_index"), Tier))
		{
			Fail(TEXT("malformed row"));
			return;
		}
		const int32 FamilyIndex = SurfaceShaderFamilyIndex(Family);
		if (FamilyIndex == INDEX_NONE || Tier < 0 || Tier >= SurfaceShaderTierCount ||
			TierName != SurfaceShaderTierNames[Tier] || ClassName != TEXT("MaterialInstanceConstant"))
		{
			Fail(TEXT("unknown family, tier, or class"));
			return;
		}
		const int32 Slot = FamilyIndex * SurfaceShaderTierCount + Tier;
		if (Seen[Slot])
		{
			Fail(TEXT("duplicate row"));
			return;
		}
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, *SourcePath);
		UMaterialInstanceConstant* Variant =
			LoadObject<UMaterialInstanceConstant>(nullptr, *ObjectPath);
		if (!Base || !Variant || Variant->Parent != Base ||
			!HasExpectedSurfaceTierSwitches(Variant, Tier) ||
			(SurfaceShaderFamilyBases[FamilyIndex] &&
				SurfaceShaderFamilyBases[FamilyIndex] != Base))
		{
			Fail(FString::Printf(TEXT("invalid asset binding for %s/%s"), *Family, *TierName));
			return;
		}
		Seen[Slot] = true;
		SurfaceShaderVariants[Slot] = Variant;
		SurfaceShaderFamilyBases[FamilyIndex] = Base;
	}
	if (Seen.CountSetBits() != Seen.Num())
	{
		Fail(TEXT("incomplete family-tier product"));
		return;
	}
	for (int32 Index = 0; Index < SurfaceShaderFamilyBases.Num(); ++Index)
	{
		SurfaceShaderFamilyByBase.Add(SurfaceShaderFamilyBases[Index], Index);
	}
	SurfaceShaderTier = 0;
	bSurfaceShaderTierReady = true;
	LoadNonVolcanicTerrainVariants();
	UE_LOG(LogAcAssets, Log, TEXT("loaded %d curated surface shader variants (tier Off)"),
		SurfaceShaderVariants.Num());
	LoadAuthoredSurfaceTierVariants();
}

namespace
{
	struct FAuthoredSurfaceTierRow
	{
		FTopLevelAssetPath Key;
		FString SourcePath;
		FString VariantPaths[SurfaceShaderTierCount];
	};

	struct FAuthoredSurfaceTierManifestCache
	{
		FCriticalSection Mutex;
		FString Path;
		int64 FileSize = -1;
		FDateTime ModificationTime;
		int32 TotalRows = 0;
		TArray<FAuthoredSurfaceTierRow> Rows;
	};
}

static FAuthoredSurfaceTierManifestCache& AuthoredSurfaceTierManifestCache()
{
	static FAuthoredSurfaceTierManifestCache Cache;
	return Cache;
}

static int32 LoadValidatedAuthoredTierFamily(
	UMaterialInterface* Base,
	const FString& SourcePath,
	const FString (&VariantPaths)[SurfaceShaderTierCount],
	TArray<TObjectPtr<UMaterialInterface>>& SurfaceShaderFamilyBases,
	TMap<TWeakObjectPtr<UMaterialInterface>, int32>& SurfaceShaderFamilyByBase,
	TArray<TObjectPtr<UMaterialInterface>>& SurfaceShaderVariants)
{
	if (!Base || SurfaceShaderFamilyByBase.Contains(Base))
	{
		UE_LOG(LogAcAssets, Warning, TEXT("authored surface tiers: %s missing or already a family"), *SourcePath);
		return INDEX_NONE;
	}
	TArray<UMaterialInterface*, TFixedAllocator<SurfaceShaderTierCount>> Variants;
	for (int32 Tier = 0; Tier < SurfaceShaderTierCount; ++Tier)
	{
		UMaterialInstanceConstant* Variant =
			LoadObject<UMaterialInstanceConstant>(nullptr, *VariantPaths[Tier]);
		if (!Variant || Variant->Parent != Base || !HasExpectedSurfaceTierSwitches(Variant, Tier))
		{
			break;
		}
		Variants.Add(Variant);
	}
	if (Variants.Num() != SurfaceShaderTierCount)
	{
		UE_LOG(LogAcAssets, Warning, TEXT("authored surface tiers: %s has no valid tier set; keeps its full tier"),
			*SourcePath);
		return INDEX_NONE;
	}
	const int32 FamilyIndex = SurfaceShaderFamilyBases.Add(Base);
	SurfaceShaderFamilyByBase.Add(Base, FamilyIndex);
	SurfaceShaderVariants.Append(Variants);
	return FamilyIndex;
}

void UAcAssetLibrary::LoadAuthoredSurfaceTierVariants()
{
	// Authored masters compose the same static tier gates as the curated families (issue #2701).
	// Indexing the manifest here and loading a master's four tier MICs on first resolve avoids
	// synchronously loading hundreds of unused masters at PIE/game start (#7353). A missing or
	// invalid entry is skipped alone: that master keeps rendering its full tier.
	PendingAuthoredSurfaceTiers.Reset();
	const FString Path = AcUtil::AcAuthoredManifestPath(TEXT("authored_surface_tiers.json"));
	const FFileStatData Stat = IFileManager::Get().GetStatData(*Path);
	if (!Stat.bIsValid || Stat.bIsDirectory)
	{
		UE_LOG(LogAcAssets, Log, TEXT("no authored surface tiers at %s; authored masters keep their full tier"), *Path);
		return;
	}
	TArray<FAuthoredSurfaceTierRow> ParsedRows;
	int32 TotalRows = 0;
	bool bCacheHit = false;
	{
		FAuthoredSurfaceTierManifestCache& Cache = AuthoredSurfaceTierManifestCache();
		FScopeLock Lock(&Cache.Mutex);
		if (Cache.Path == Path && Cache.FileSize == Stat.FileSize &&
			Cache.ModificationTime == Stat.ModificationTime && Cache.TotalRows > 0)
		{
			ParsedRows = Cache.Rows;
			TotalRows = Cache.TotalRows;
			bCacheHit = true;
		}
	}
	if (!bCacheHit)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			UE_LOG(LogAcAssets, Log, TEXT("no authored surface tiers at %s; authored masters keep their full tier"), *Path);
			return;
		}
		TSharedPtr<FJsonObject> Root;
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		double SchemaVersion = 0.0;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
			!Root->TryGetNumberField(TEXT("schema_version"), SchemaVersion) || SchemaVersion != 1.0 ||
			!Root->TryGetArrayField(TEXT("materials"), Rows) || Rows == nullptr)
		{
			UE_LOG(LogAcAssets, Warning, TEXT("authored surface tiers rejected at %s (schema)"), *Path);
			return;
		}
		TotalRows = Rows->Num();
		ParsedRows.Reserve(TotalRows);
		for (const TSharedPtr<FJsonValue>& Value : *Rows)
		{
			const TSharedPtr<FJsonObject> Row = Value.IsValid() ? Value->AsObject() : nullptr;
			FString SourcePath;
			const TArray<TSharedPtr<FJsonValue>>* VariantPaths = nullptr;
			if (!Row.IsValid() || !Row->TryGetStringField(TEXT("source"), SourcePath) ||
				!Row->TryGetArrayField(TEXT("variants"), VariantPaths) || VariantPaths == nullptr ||
				VariantPaths->Num() != SurfaceShaderTierCount)
			{
				UE_LOG(LogAcAssets, Warning, TEXT("authored surface tiers: malformed row in %s"), *Path);
				continue;
			}
			const FTopLevelAssetPath AssetPath(SourcePath);
			if (!AssetPath.IsValid())
			{
				UE_LOG(LogAcAssets, Warning, TEXT("authored surface tiers: malformed source path %s"), *SourcePath);
				continue;
			}
			FAuthoredSurfaceTierRow Entry;
			Entry.Key = AssetPath;
			Entry.SourcePath = MoveTemp(SourcePath);
			for (int32 Tier = 0; Tier < SurfaceShaderTierCount; ++Tier)
			{
				Entry.VariantPaths[Tier] = (*VariantPaths)[Tier]->AsString();
			}
			ParsedRows.Add(MoveTemp(Entry));
		}
		if (TotalRows > 0)
		{
			FAuthoredSurfaceTierManifestCache& Cache = AuthoredSurfaceTierManifestCache();
			FScopeLock Lock(&Cache.Mutex);
			Cache.Path = Path;
			Cache.FileSize = Stat.FileSize;
			Cache.ModificationTime = Stat.ModificationTime;
			Cache.TotalRows = TotalRows;
			Cache.Rows = ParsedRows;
		}
	}
	PendingAuthoredSurfaceTiers.Reserve(ParsedRows.Num());
	for (const FAuthoredSurfaceTierRow& Row : ParsedRows)
	{
		if (PendingAuthoredSurfaceTiers.Contains(Row.Key))
		{
			UE_LOG(LogAcAssets, Warning, TEXT("authored surface tiers: %s missing or already a family"), *Row.SourcePath);
			continue;
		}
		FAuthoredSurfaceTierSpec Spec;
		Spec.SourcePath = Row.SourcePath;
		for (int32 Tier = 0; Tier < SurfaceShaderTierCount; ++Tier)
		{
			Spec.VariantPaths[Tier] = Row.VariantPaths[Tier];
		}
		PendingAuthoredSurfaceTiers.Add(Row.Key, MoveTemp(Spec));
	}
	UE_LOG(LogAcAssets, Log, TEXT("indexed %d of %d authored surface tier sets (on-demand%s)"),
		PendingAuthoredSurfaceTiers.Num(), TotalRows, bCacheHit ? TEXT(", cached") : TEXT(""));
}

int32 UAcAssetLibrary::TryLoadAuthoredSurfaceTierFamily(UMaterialInterface* Base)
{
	if (!Base || PendingAuthoredSurfaceTiers.IsEmpty() || Base->GetOuter() != Base->GetOutermost())
	{
		return INDEX_NONE;
	}
	const FTopLevelAssetPath Key(Base->GetOutermost()->GetFName(), Base->GetFName());
	FAuthoredSurfaceTierSpec Spec;
	if (!PendingAuthoredSurfaceTiers.RemoveAndCopyValue(Key, Spec))
	{
		return INDEX_NONE;
	}
	return LoadValidatedAuthoredTierFamily(
		Base, Spec.SourcePath, Spec.VariantPaths,
		SurfaceShaderFamilyBases, SurfaceShaderFamilyByBase, SurfaceShaderVariants);
}

void UAcAssetLibrary::PreloadAllAuthoredSurfaceTierVariants()
{
	TMap<FTopLevelAssetPath, FAuthoredSurfaceTierSpec> Pending = MoveTemp(PendingAuthoredSurfaceTiers);
	PendingAuthoredSurfaceTiers.Reset();
	int32 Loaded = 0;
	for (const TPair<FTopLevelAssetPath, FAuthoredSurfaceTierSpec>& Entry : Pending)
	{
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, *Entry.Value.SourcePath);
		if (LoadValidatedAuthoredTierFamily(
				Base, Entry.Value.SourcePath, Entry.Value.VariantPaths,
				SurfaceShaderFamilyBases, SurfaceShaderFamilyByBase, SurfaceShaderVariants) != INDEX_NONE)
		{
			++Loaded;
		}
	}
	UE_LOG(LogAcAssets, Log, TEXT("preloaded %d of %d pending authored surface tier sets"), Loaded, Pending.Num());
}

bool UAcAssetLibrary::SetSurfaceShaderTier(uint8 Tier)
{
	const uint8 Desired = bSurfaceShaderTierReady ? FMath::Min<uint8>(Tier, 3) : 0;
	if (Desired == SurfaceShaderTier) { return false; }
	SurfaceShaderTier = Desired;
	SurfaceShaderMaterials.Reset();
	++SurfaceShaderGeneration;
	if (SurfaceShaderGeneration == 0) { SurfaceShaderGeneration = 1; }
	UE_LOG(LogAcAssets, Log, TEXT("surface shader tier -> %u (generation %llu)"),
		SurfaceShaderTier, static_cast<unsigned long long>(SurfaceShaderGeneration));
	OnSurfaceShaderTierChanged.Broadcast(SurfaceShaderTier, SurfaceShaderGeneration);
	return true;
}

UMaterialInterface* UAcAssetLibrary::ResolveSurfaceShaderMaterial(UMaterialInterface* Authored)
{
	// Dynamic instances belong to whoever made them; only assets are resolved here.
	if (!Authored || Cast<UMaterialInstanceDynamic>(Authored)) { return Authored; }
	if (const TObjectPtr<UMaterialInterface>* Cached = SurfaceShaderMaterials.Find(Authored)) { return *Cached; }
	UMaterialInterface* Result = Authored;
	UMaterialInterface* Variant = ResolveSurfaceShaderVariant(Authored);
	if (Variant && Variant != Authored && !Cast<UMaterialInstanceDynamic>(Variant))
	{
		if (!Cast<UMaterialInstance>(Authored))
		{
			Result = Variant;
		}
		else if (UMaterialInstanceDynamic* Shared = UMaterialInstanceDynamic::Create(Variant, this))
		{
			// A child instance's scalars, vectors and textures (e.g. the river bridge's per-owner
			// tint and datum) ride on its master's tier MIC; nothing writes to this shared MID.
			Shared->CopyMaterialUniformParameters(Authored);
			Result = Shared;
		}
	}
	SurfaceShaderMaterials.Add(Authored, Result);
	return Result;
}

UMaterialInterface* UAcAssetLibrary::ResolveSurfaceShaderVariant(UMaterialInterface* Source,
	bool bAllowVolcanicTerrain, bool bAllowTundraTerrain) const
{
	if (Source == nullptr) { return nullptr; }
	// Every caller uses this result as a UMaterialInstanceDynamic::Create parent, which UE refuses
	// to build from a dynamic instance. A weather source is frequently a runtime MID (a per-object
	// M_AcOverride palette or dissolve instance), so resolve down to its stable Material/MIC base
	// before matching or returning. This keeps the tier-not-ready / no-family fallback a legal
	// parent -- the plan's "resolve every wrapper from its stable unwrapped source" and its ban on a
	// default-material frame -- instead of handing back a MID that Create would leave parent-less
	// (which grays the character). The caller copies the MID's own parameter contract onto its
	// wrapper, so palette/override values are preserved.
	UMaterialInterface* Base = Source;
	while (UMaterialInstanceDynamic* DynamicBase = Cast<UMaterialInstanceDynamic>(Base))
	{
		if (DynamicBase->Parent == nullptr) { break; }
		Base = DynamicBase->Parent;
	}
	if (!bSurfaceShaderTierReady) { return Base; }
	if (!bAllowVolcanicTerrain && !bAllowTundraTerrain && SplatMaterial &&
		Base->GetMaterial() == SplatMaterial->GetMaterial() &&
		CommonTerrainVariants.IsValidIndex(SurfaceShaderTier) && CommonTerrainVariants[SurfaceShaderTier])
	{
		return CommonTerrainVariants[SurfaceShaderTier];
	}
	if (!bAllowVolcanicTerrain && SplatMaterial && Base->GetMaterial() == SplatMaterial->GetMaterial() &&
		NonVolcanicTerrainVariants.IsValidIndex(SurfaceShaderTier) &&
		NonVolcanicTerrainVariants[SurfaceShaderTier])
	{
		return NonVolcanicTerrainVariants[SurfaceShaderTier];
	}
	UMaterialInterface* Cursor = Base;
	for (int32 Depth = 0; Cursor && Depth < 16; ++Depth)
	{
		int32 FamilyIndex = INDEX_NONE;
		if (const int32* Family = SurfaceShaderFamilyByBase.Find(Cursor))
		{
			FamilyIndex = *Family;
		}
		else if (!PendingAuthoredSurfaceTiers.IsEmpty())
		{
			FamilyIndex = const_cast<UAcAssetLibrary*>(this)->TryLoadAuthoredSurfaceTierFamily(Cursor);
		}
		if (FamilyIndex != INDEX_NONE)
		{
			const int32 Slot = FamilyIndex * SurfaceShaderTierCount + SurfaceShaderTier;
			return SurfaceShaderVariants.IsValidIndex(Slot) && SurfaceShaderVariants[Slot]
				? SurfaceShaderVariants[Slot].Get() : Base;
		}
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Cursor);
		Cursor = Instance ? Instance->Parent : nullptr;
	}
	return Base;
}

const FAcSurfaceWeatherProfile& UAcAssetLibrary::ResolveSurfaceWeatherProfile(
	const FString& MaterialSlot, uint32 ContextGfxDid,
	uint32 MaterialType, uint32 MaterialFlags) const
{
	EnsureSurfaceIdentityRegistryLoaded();
	const TMap<FName, FAcSurfaceWeatherProfile>& ActiveSurfaceWeatherProfiles =
		SurfaceIdentityRegistry.IsValid()
			? SurfaceIdentityRegistry->SurfaceWeatherProfiles
			: SurfaceWeatherProfiles;
	const TMap<uint32, FAcSurfaceWeatherProfile>& ActiveMaterialTypeWeatherProfiles =
		SurfaceIdentityRegistry.IsValid()
			? SurfaceIdentityRegistry->MaterialTypeWeatherProfiles
			: MaterialTypeWeatherProfiles;
	const TMap<uint32, FAcSurfaceWeatherProfile>& ActiveSurfaceDidWeatherProfiles =
		SurfaceIdentityRegistry.IsValid()
			? SurfaceIdentityRegistry->SurfaceDidWeatherProfiles
			: SurfaceDidWeatherProfiles;
	const TMap<uint64, FAcSurfaceWeatherProfile>& ActiveSlotWeatherProfiles =
		SurfaceIdentityRegistry.IsValid()
			? SurfaceIdentityRegistry->SlotWeatherProfiles
			: SlotWeatherProfiles;
	// Runtime-built ACSM meshes carry their Surface DID in the canonical slot name, which is the only
	// slot identity source: the imported-mesh sidecar (setup_surface_slots.json keyed by imported
	// Setup mesh path) went with the imported Classic world-art payload.
	const FAcSurfaceSlotIdentity* Slot = nullptr;
	FAcSurfaceSlotIdentity RuntimeSlot;
	if (MaterialSlot.StartsWith(TEXT("surface_0x")))
	{
		const FString Hex = MaterialSlot.RightChop(10);
		TCHAR* End = nullptr;
		const uint64 Parsed = FCString::Strtoui64(*Hex, &End, 16);
		if (Hex.Len() == 8 && End == *Hex + Hex.Len() &&
			Parsed != 0 && (Parsed >> 24) == 0x08)
		{
			RuntimeSlot.SurfaceDid = static_cast<uint32>(Parsed);
			RuntimeSlot.GfxDid = ContextGfxDid;
			Slot = &RuntimeSlot;
		}
	}
	if (Slot != nullptr)
	{
		const uint32 GfxDid = ContextGfxDid != 0 ? ContextGfxDid : Slot->GfxDid;
		if (GfxDid != 0)
		{
			if (const FAcSurfaceWeatherProfile* Override = ActiveSlotWeatherProfiles.Find(
				(static_cast<uint64>(GfxDid) << 32) | Slot->SurfaceDid))
			{
				return *Override;
			}
		}
	}
	if ((MaterialFlags & 1u) != 0)
	{
		if (const FAcSurfaceWeatherProfile* Material =
			ActiveMaterialTypeWeatherProfiles.Find(MaterialType))
		{
			return *Material;
		}
	}
	if (Slot != nullptr)
	{
		if (const FAcSurfaceWeatherProfile* Surface =
			ActiveSurfaceDidWeatherProfiles.Find(Slot->SurfaceDid))
		{
			return *Surface;
		}
	}
	if (const FAcSurfaceWeatherProfile* Neutral =
		ActiveSurfaceWeatherProfiles.Find(TEXT("Neutral")))
	{
		return *Neutral;
	}
	static const FAcSurfaceWeatherProfile Fallback;
	return Fallback;
}
