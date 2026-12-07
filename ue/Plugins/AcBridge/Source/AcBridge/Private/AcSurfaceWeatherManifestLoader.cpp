#include "AcSurfaceWeatherManifestLoader.h"

#include "AcBridgeLog.h"
#include "AcSurfaceProfilePolicy.h" // AcIsNormalizedSurfaceWeatherScalar
#include "Util/AcManifest.h" // AcUtil::AcClassicRuntimeManifestPath
#include "Async/Async.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

EAcTerrainFootingV1 AcAssetLibraryPrivate::ClassifyTerrainFooting(const FString& TerrainName)
{
	const FString Name = TerrainName.TrimStartAndEnd().ToLower();
	auto Has = [&Name](const TCHAR* Token) { return Name.Contains(Token); };
	// Order matters: "FauxWaterRunning" is water, "sand-rockStrewn" is rock, "MudRichDirt" is
	// mud, and "SemiBarrenRock" is rock.
	if (Has(TEXT("water"))) { return EAcTerrainFootingV1::Water; }
	if (Has(TEXT("ice"))) { return EAcTerrainFootingV1::Ice; }
	if (Has(TEXT("snow"))) { return EAcTerrainFootingV1::Snow; }
	if (Has(TEXT("volcan"))) { return EAcTerrainFootingV1::Volcanic; }
	if (Has(TEXT("marsh")) || Has(TEXT("swamp")) || Has(TEXT("slime")))
	{
		return EAcTerrainFootingV1::Marsh;
	}
	if (Has(TEXT("mud"))) { return EAcTerrainFootingV1::Mud; }
	if (Has(TEXT("rock")) || Has(TEXT("obsidian")) || Has(TEXT("olthoi")))
	{
		return EAcTerrainFootingV1::Rock;
	}
	if (Has(TEXT("sand")))
	{
		return Has(TEXT("yellow")) ? EAcTerrainFootingV1::YellowSand : EAcTerrainFootingV1::GreySand;
	}
	if (Has(TEXT("forest"))) { return EAcTerrainFootingV1::Forest; }
	if (Has(TEXT("grass")) || Has(TEXT("moss")) || Has(TEXT("agricultur")))
	{
		return EAcTerrainFootingV1::Grass;
	}
	if (Has(TEXT("dirt")) || Has(TEXT("argila")) || Has(TEXT("desolate")))
	{
		return EAcTerrainFootingV1::Dirt;
	}
	return EAcTerrainFootingV1::Unknown;
}

void AcAssetLibraryPrivate::LoadWeatherProfileManifest(
	TMap<int32, FAcWeatherProfile>& OutProfiles, TMap<uint8, EAcTerrainClimate>& OutClimates,
	TMap<uint8, EAcTerrainFootingV1>& OutFootings)
{
	const FString Path = AcUtil::AcClassicRuntimeManifestPath(TEXT("weather_profiles.json"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogAcWeather, Log, TEXT("no weather profile manifest at %s; weather uses bridge fallback semantics"), *Path);
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	const TArray<TSharedPtr<FJsonValue>>* Profiles = nullptr;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->TryGetArrayField(TEXT("profiles"), Profiles) || Profiles == nullptr)
	{
		UE_LOG(LogAcWeather, Warning, TEXT("weather profile manifest malformed: %s"), *Path);
		return;
	}

	OutProfiles.Reset();
	OutClimates.Reset();
	OutFootings.Reset();
	for (const TSharedPtr<FJsonValue>& Value : *Profiles)
	{
		const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
		if (!Obj.IsValid()) { continue; }
		FAcWeatherProfile Profile;
		Profile.DayGroupIndex = static_cast<int32>(Obj->GetNumberField(TEXT("day_group_index")));
		Profile.Name = Obj->GetStringField(TEXT("name"));
		const FString Kind = Obj->GetStringField(TEXT("kind"));
		Profile.Kind = Kind == TEXT("rain") ? EAcWeatherKind::Rain
			: (Kind == TEXT("cloudy") ? EAcWeatherKind::Cloudy : EAcWeatherKind::Clear);
		Profile.RainIntensity = static_cast<float>(Obj->GetNumberField(TEXT("rain_intensity")));
		Profile.CloudCoverage = static_cast<float>(Obj->GetNumberField(TEXT("cloud_coverage")));
		Profile.bStormCapable = Obj->GetBoolField(TEXT("storm_capable"));
		Profile.FogNearM = static_cast<float>(Obj->GetNumberField(TEXT("fog_near_m")));
		Profile.FogFarM = static_cast<float>(Obj->GetNumberField(TEXT("fog_far_m")));
		const TArray<TSharedPtr<FJsonValue>>* Wind = nullptr;
		if (Obj->TryGetArrayField(TEXT("wind"), Wind) && Wind && Wind->Num() >= 2)
		{
			Profile.Wind = FVector2D((*Wind)[0]->AsNumber(), (*Wind)[1]->AsNumber());
		}
		const TArray<TSharedPtr<FJsonValue>>* FogColor = nullptr;
		if (Obj->TryGetArrayField(TEXT("fog_color"), FogColor) && FogColor && FogColor->Num() >= 3)
		{
			Profile.FogColor = FLinearColor(
				static_cast<float>((*FogColor)[0]->AsNumber() / 255.0),
				static_cast<float>((*FogColor)[1]->AsNumber() / 255.0),
				static_cast<float>((*FogColor)[2]->AsNumber() / 255.0), 1.0f);
		}
		if (Profile.DayGroupIndex >= 0 && Profile.DayGroupIndex < 256)
		{
			OutProfiles.Add(Profile.DayGroupIndex, MoveTemp(Profile));
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Climates = nullptr;
	if (Root->TryGetArrayField(TEXT("terrain_climates"), Climates) && Climates)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Climates)
		{
			const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
			if (!Obj.IsValid()) { continue; }
			const int32 Index = static_cast<int32>(Obj->GetNumberField(TEXT("terrain_index")));
			const FString Name = Obj->GetStringField(TEXT("climate"));
			const EAcTerrainClimate Climate = Name == TEXT("snow") ? EAcTerrainClimate::Snow
				: (Name == TEXT("dust") ? EAcTerrainClimate::Dust
				: (Name == TEXT("ash") ? EAcTerrainClimate::Ash : EAcTerrainClimate::None));
			if (Index >= 0 && Index <= 0xff)
			{
				OutClimates.Add(static_cast<uint8>(Index), Climate);
				FString TerrainName;
				if (Obj->TryGetStringField(TEXT("terrain_name"), TerrainName))
				{
					OutFootings.Add(static_cast<uint8>(Index), ClassifyTerrainFooting(TerrainName));
				}
			}
		}
	}
	UE_LOG(LogAcWeather, Log, TEXT("loaded %d client-authored weather profiles and %d terrain climates"),
		OutProfiles.Num(), OutClimates.Num());
}

namespace
{
	struct FSurfaceIdentityStamp
	{
		FString Path;
		bool bValid = false;
		int64 FileSize = -1;
		FDateTime ModificationTime;

		bool operator==(const FSurfaceIdentityStamp& Other) const
		{
			return bValid == Other.bValid && FileSize == Other.FileSize &&
				ModificationTime == Other.ModificationTime && Path == Other.Path;
		}
	};

	struct FSurfaceIdentityRegistryCache
	{
		FCriticalSection Mutex;
		bool bShuttingDown = false;
		bool bPopulated = false;
		FSurfaceIdentityStamp Stamp;
		TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe> Registry;
		FSurfaceIdentityStamp PendingStamp;
		TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>> PendingFuture;
		TArray<TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>>> InFlightFutures;
	};
}

static FSurfaceIdentityStamp CaptureSurfaceIdentityStamp(const FString& RegistryPath)
{
	FSurfaceIdentityStamp Stamp;
	Stamp.Path = RegistryPath;
	const FFileStatData Stat = IFileManager::Get().GetStatData(*RegistryPath);
	Stamp.bValid = Stat.bIsValid && !Stat.bIsDirectory;
	if (Stamp.bValid)
	{
		Stamp.FileSize = Stat.FileSize;
		Stamp.ModificationTime = Stat.ModificationTime;
	}
	return Stamp;
}

static FSurfaceIdentityRegistryCache& SurfaceIdentityRegistryCache()
{
	static FSurfaceIdentityRegistryCache Cache;
	return Cache;
}

static TSharedRef<AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>
ParseSurfaceIdentityRegistry(const FString& RegistryPath, bool& bOutCacheable)
{
	bOutCacheable = false;
	TSharedRef<AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe> Result =
		MakeShared<AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>();
	FString RegistryText;
	TSharedPtr<FJsonObject> RegistryRoot;
	double SchemaVersion = 0.0;
	if (!FFileHelper::LoadFileToString(RegistryText, *RegistryPath) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RegistryText), RegistryRoot) ||
		!RegistryRoot.IsValid() ||
		!RegistryRoot->TryGetNumberField(TEXT("schema_version"), SchemaVersion) ||
		static_cast<int32>(SchemaVersion) != 2)
	{
		UE_LOG(LogAcWeather, Warning,
			TEXT("surface identity registry missing or invalid at %s; audited Neutral only"),
			*RegistryPath);
		Result->SurfaceWeatherProfiles.Add(TEXT("Neutral"), FAcSurfaceWeatherProfile());
		return Result;
	}

	const TSharedPtr<FJsonObject>* Profiles = nullptr;
	if (RegistryRoot->TryGetObjectField(TEXT("profiles"), Profiles) && Profiles != nullptr)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Profiles)->Values)
		{
			const TSharedPtr<FJsonObject>* Rec = nullptr;
			if (!Pair.Value->TryGetObject(Rec) || Rec == nullptr) { continue; }
			FString PhysicalFamily;
			double Porosity = 0.0;
			double WetDarkening = 0.0;
			double WetRoughness = 0.0;
			double WetSpecular = 0.0;
			double SnowRetention = 0.0;
			if (!(*Rec)->TryGetStringField(TEXT("physical_family"), PhysicalFamily) ||
				!(*Rec)->TryGetNumberField(TEXT("porosity"), Porosity) ||
				!(*Rec)->TryGetNumberField(TEXT("wet_darkening"), WetDarkening) ||
				!(*Rec)->TryGetNumberField(TEXT("wet_roughness"), WetRoughness) ||
				!(*Rec)->TryGetNumberField(TEXT("wet_specular"), WetSpecular) ||
				!(*Rec)->TryGetNumberField(TEXT("snow_retention"), SnowRetention) ||
				Pair.Key.IsEmpty() || PhysicalFamily.IsEmpty() ||
				!AcIsNormalizedSurfaceWeatherScalar(static_cast<float>(Porosity)) ||
				!AcIsNormalizedSurfaceWeatherScalar(static_cast<float>(WetDarkening)) ||
				!AcIsNormalizedSurfaceWeatherScalar(static_cast<float>(WetRoughness)) ||
				!AcIsNormalizedSurfaceWeatherScalar(static_cast<float>(WetSpecular)) ||
				!AcIsNormalizedSurfaceWeatherScalar(static_cast<float>(SnowRetention)))
			{
				UE_LOG(LogAcWeather, Warning,
					TEXT("ignoring malformed surface weather profile '%s'"), *Pair.Key);
				continue;
			}
			FAcSurfaceWeatherProfile Profile;
			Profile.Name = FName(*Pair.Key);
			Profile.PhysicalFamily = FName(*PhysicalFamily);
			Profile.Porosity = static_cast<float>(Porosity);
			Profile.WetDarkening = static_cast<float>(WetDarkening);
			Profile.WetRoughness = static_cast<float>(WetRoughness);
			Profile.WetSpecular = static_cast<float>(WetSpecular);
			Profile.SnowRetention = static_cast<float>(SnowRetention);
			Result->SurfaceWeatherProfiles.Add(Profile.Name, Profile);
		}
	}
	if (!Result->SurfaceWeatherProfiles.Contains(TEXT("Neutral")))
	{
		Result->SurfaceWeatherProfiles.Add(TEXT("Neutral"), FAcSurfaceWeatherProfile());
	}

	auto ParseDid = [](FString Hex, uint32 ExpectedType) -> uint32
	{
		Hex.RemoveFromStart(TEXT("0x"));
		const uint32 Did = static_cast<uint32>(FCString::Strtoui64(*Hex, nullptr, 16));
		return (Did >> 24) == ExpectedType ? Did : 0;
	};
	auto ParseIdentity = [&Result](const TSharedPtr<FJsonObject>& Rec,
		FAcSurfaceWeatherProfile& Out) -> bool
	{
		FString ProfileName;
		FString Family;
		FString Provenance;
		FString Confidence;
		if (!Rec.IsValid() ||
			!Rec->TryGetStringField(TEXT("weather_profile"), ProfileName) ||
			!Rec->TryGetStringField(TEXT("physical_family"), Family) ||
			!Rec->TryGetStringField(TEXT("provenance"), Provenance) ||
			!Rec->TryGetStringField(TEXT("confidence"), Confidence))
		{
			return false;
		}
		const FAcSurfaceWeatherProfile* Base = Result->SurfaceWeatherProfiles.Find(FName(*ProfileName));
		if (Base == nullptr || Base->PhysicalFamily != FName(*Family)) { return false; }
		Out = *Base;
		Out.Provenance = FName(*Provenance);
		Out.Confidence = FName(*Confidence);
		return true;
	};
	int32 RejectedIdentityRecords = 0;

	const TSharedPtr<FJsonObject>* MaterialTypes = nullptr;
	if (RegistryRoot->TryGetObjectField(TEXT("client_material_types"), MaterialTypes) &&
		MaterialTypes != nullptr)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*MaterialTypes)->Values)
		{
			const TSharedPtr<FJsonObject>* Rec = nullptr;
			FAcSurfaceWeatherProfile Identity;
			const uint32 Type = static_cast<uint32>(FCString::Strtoui64(*Pair.Key, nullptr, 10));
			if (Pair.Value->TryGetObject(Rec) && Rec != nullptr &&
				ParseIdentity(*Rec, Identity) && Type > 0)
			{
				Result->MaterialTypeWeatherProfiles.Add(Type, Identity);
			}
			else
			{
				++RejectedIdentityRecords;
			}
		}
	}

	const TSharedPtr<FJsonObject>* SurfaceRecords = nullptr;
	if (RegistryRoot->TryGetObjectField(TEXT("surfaces"), SurfaceRecords) &&
		SurfaceRecords != nullptr)
	{
		Result->SurfaceDidWeatherProfiles.Reserve((*SurfaceRecords)->Values.Num());
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*SurfaceRecords)->Values)
		{
			const TSharedPtr<FJsonObject>* Rec = nullptr;
			FAcSurfaceWeatherProfile Identity;
			const uint32 Did = ParseDid(Pair.Key, 0x08);
			if (Did != 0 && Pair.Value->TryGetObject(Rec) && Rec != nullptr &&
				ParseIdentity(*Rec, Identity))
			{
				Result->SurfaceDidWeatherProfiles.Add(Did, Identity);
			}
			else
			{
				++RejectedIdentityRecords;
			}
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* Overrides = nullptr;
	if (RegistryRoot->TryGetArrayField(TEXT("slot_overrides"), Overrides) &&
		Overrides != nullptr)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Overrides)
		{
			const TSharedPtr<FJsonObject>* Rec = nullptr;
			FAcSurfaceWeatherProfile Identity;
			FString GfxHex;
			FString SurfaceHex;
			if (!Value->TryGetObject(Rec) || Rec == nullptr ||
				!(*Rec)->TryGetStringField(TEXT("gfx_did"), GfxHex) ||
				!(*Rec)->TryGetStringField(TEXT("surface_did"), SurfaceHex) ||
				!ParseIdentity(*Rec, Identity))
			{
				++RejectedIdentityRecords;
				continue;
			}
			const uint32 GfxDid = ParseDid(GfxHex, 0x01);
			const uint32 SurfaceDid = ParseDid(SurfaceHex, 0x08);
			if (GfxDid != 0 && SurfaceDid != 0)
			{
				Result->SlotWeatherProfiles.Add(
					(static_cast<uint64>(GfxDid) << 32) | SurfaceDid, Identity);
			}
			else
			{
				++RejectedIdentityRecords;
			}
		}
	}

	Result->RejectedIdentityRecords = RejectedIdentityRecords;
	bOutCacheable = true;
	UE_LOG(LogAcWeather, Log,
		TEXT("loaded surface identity: %d profiles, %d MaterialTypes, %d surfaces, %d slot overrides, %d rejected identity records"),
		Result->SurfaceWeatherProfiles.Num(), Result->MaterialTypeWeatherProfiles.Num(),
		Result->SurfaceDidWeatherProfiles.Num(), Result->SlotWeatherProfiles.Num(),
		RejectedIdentityRecords);
	return Result;
}

TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>
AcAssetLibraryPrivate::FindCachedSurfaceIdentityRegistry(const FString& RegistryPath)
{
	const FSurfaceIdentityStamp Stamp = CaptureSurfaceIdentityStamp(RegistryPath);
	if (!Stamp.bValid)
	{
		return nullptr;
	}
	FSurfaceIdentityRegistryCache& Cache = SurfaceIdentityRegistryCache();
	FScopeLock Lock(&Cache.Mutex);
	if (Cache.bPopulated && Cache.Stamp == Stamp && Cache.Registry.IsValid())
	{
		UE_LOG(LogAcWeather, Log,
			TEXT("loaded surface identity: %d profiles, %d MaterialTypes, %d surfaces, %d slot overrides, %d rejected identity records (cached)"),
			Cache.Registry->SurfaceWeatherProfiles.Num(),
			Cache.Registry->MaterialTypeWeatherProfiles.Num(),
			Cache.Registry->SurfaceDidWeatherProfiles.Num(),
			Cache.Registry->SlotWeatherProfiles.Num(),
			Cache.Registry->RejectedIdentityRecords);
		return Cache.Registry;
	}
	return nullptr;
}

TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>>
AcAssetLibraryPrivate::StartAsyncSurfaceIdentityRegistryLoad(const FString& RegistryPath)
{
	const FSurfaceIdentityStamp Stamp = CaptureSurfaceIdentityStamp(RegistryPath);
	FSurfaceIdentityRegistryCache& Cache = SurfaceIdentityRegistryCache();
	FScopeLock Lock(&Cache.Mutex);
	if (Stamp.bValid && Cache.bPopulated && Cache.Stamp == Stamp && Cache.Registry.IsValid())
	{
		TPromise<TSharedPtr<const FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>> Promise;
		Promise.SetValue(Cache.Registry);
		return Promise.GetFuture().Share();
	}
	if (Stamp.bValid && Cache.PendingFuture.IsValid() && Cache.PendingStamp == Stamp)
	{
		return Cache.PendingFuture;
	}
	if (!Stamp.bValid || Cache.bShuttingDown)
	{
		bool bCacheable = false;
		TPromise<TSharedPtr<const FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>> Promise;
		Promise.SetValue(ParseSurfaceIdentityRegistry(RegistryPath, bCacheable));
		return Promise.GetFuture().Share();
	}
	Cache.InFlightFutures.RemoveAll([](const auto& Entry) { return !Entry.IsValid() || Entry.IsReady(); });
	TSharedFuture<TSharedPtr<const FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>> Future =
		Async(EAsyncExecution::ThreadPool,
			[RegistryPath, Stamp]() -> TSharedPtr<const FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>
			{
				bool bCacheable = false;
				TSharedRef<FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe> Parsed =
					ParseSurfaceIdentityRegistry(RegistryPath, bCacheable);
				FSurfaceIdentityRegistryCache& InnerCache = SurfaceIdentityRegistryCache();
				FScopeLock InnerLock(&InnerCache.Mutex);
				if (!InnerCache.bShuttingDown && Stamp.bValid && bCacheable)
				{
					InnerCache.bPopulated = true;
					InnerCache.Stamp = Stamp;
					InnerCache.Registry = Parsed;
				}
				if (InnerCache.PendingStamp == Stamp)
				{
					InnerCache.PendingFuture = {};
				}
				return Parsed;
			}).Share();
	Cache.PendingStamp = Stamp;
	Cache.PendingFuture = Future;
	Cache.InFlightFutures.Add(Future);
	return Future;
}

void AcAssetLibraryPrivate::WaitForSurfaceIdentityRegistryLoads()
{
	FSurfaceIdentityRegistryCache& Cache = SurfaceIdentityRegistryCache();
	TArray<TSharedFuture<TSharedPtr<const FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>>> Pending;
	{
		FScopeLock Lock(&Cache.Mutex);
		Cache.bShuttingDown = true;
		Pending = MoveTemp(Cache.InFlightFutures);
		if (Cache.PendingFuture.IsValid())
		{
			Pending.Add(Cache.PendingFuture);
		}
		Cache.PendingFuture = {};
	}
	for (TSharedFuture<TSharedPtr<const FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>>& Entry : Pending)
	{
		if (Entry.IsValid())
		{
			Entry.Wait();
		}
	}
	{
		FScopeLock Lock(&Cache.Mutex);
		Cache.Registry.Reset();
		Cache.bPopulated = false;
	}
}

void AcAssetLibraryPrivate::LoadSurfaceIdentityRegistry(
	TMap<FName, FAcSurfaceWeatherProfile>& OutSurfaceWeatherProfiles,
	TMap<uint32, FAcSurfaceWeatherProfile>& OutMaterialTypeWeatherProfiles,
	TMap<uint32, FAcSurfaceWeatherProfile>& OutSurfaceDidWeatherProfiles,
	TMap<uint64, FAcSurfaceWeatherProfile>& OutSlotWeatherProfiles)
{
	const FString RegistryPath = AcUtil::AcClassicRuntimeManifestPath(TEXT("surface_response.json"));
	const bool bCanCache = OutSurfaceWeatherProfiles.IsEmpty() && OutMaterialTypeWeatherProfiles.IsEmpty() &&
		OutSurfaceDidWeatherProfiles.IsEmpty() && OutSlotWeatherProfiles.IsEmpty();
	if (bCanCache)
	{
		if (TSharedPtr<const FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe> Cached =
			FindCachedSurfaceIdentityRegistry(RegistryPath))
		{
			OutSurfaceWeatherProfiles = Cached->SurfaceWeatherProfiles;
			OutMaterialTypeWeatherProfiles = Cached->MaterialTypeWeatherProfiles;
			OutSurfaceDidWeatherProfiles = Cached->SurfaceDidWeatherProfiles;
			OutSlotWeatherProfiles = Cached->SlotWeatherProfiles;
			return;
		}
	}
	const FSurfaceIdentityStamp Stamp = bCanCache ? CaptureSurfaceIdentityStamp(RegistryPath) : FSurfaceIdentityStamp{};
	bool bCacheable = false;
	TSharedRef<FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe> Parsed =
		ParseSurfaceIdentityRegistry(RegistryPath, bCacheable);
	OutSurfaceWeatherProfiles = Parsed->SurfaceWeatherProfiles;
	OutMaterialTypeWeatherProfiles = Parsed->MaterialTypeWeatherProfiles;
	OutSurfaceDidWeatherProfiles = Parsed->SurfaceDidWeatherProfiles;
	OutSlotWeatherProfiles = Parsed->SlotWeatherProfiles;
	if (bCanCache && Stamp.bValid && bCacheable)
	{
		FSurfaceIdentityRegistryCache& Cache = SurfaceIdentityRegistryCache();
		FScopeLock Lock(&Cache.Mutex);
		if (!Cache.bShuttingDown)
		{
			Cache.bPopulated = true;
			Cache.Stamp = Stamp;
			Cache.Registry = Parsed;
		}
	}
}
