#include "AcAudioBusGeneratorLibrary.h"

#include "AcSoundRegistry.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcAudioBusGen, Log, All);

namespace
{
	const TCHAR* const kAudioDir = TEXT("/Game/Mattekar/Audio");

	template <typename T>
	T* CreateOrLoad(const TCHAR* AssetName)
	{
		const FString PackageName = FString::Printf(TEXT("%s/%s"), kAudioDir, AssetName);
		const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *PackageName, AssetName);
		if (T* Existing = LoadObject<T>(nullptr, *ObjectPath))
		{
			return Existing;
		}
		UPackage* Package = CreatePackage(*PackageName);
		T* Obj = NewObject<T>(Package, AssetName, RF_Public | RF_Standalone | RF_Transactional);
		if (Obj != nullptr)
		{
			FAssetRegistryModule::AssetCreated(Obj);
		}
		return Obj;
	}

	bool Save(UObject* Obj)
	{
		if (Obj == nullptr)
		{
			return false;
		}
		Obj->MarkPackageDirty();
		const FString Filename = FPackageName::LongPackageNameToFilename(
			Obj->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		return UPackage::SavePackage(Obj->GetOutermost(), Obj, *Filename, Args);
	}

	// Parse a manifest key ("0x0A000002" or bare hex) to a Wave DID. bOk is false for an empty,
	// non-hex, or OVER-WIDE key (a key wider than 8 hex digits would silently truncate under the
	// uint32 cast), and for any value outside the Wave DID class -- the registry contract is
	// 0x0A...... (see AcSoundRegistry.h), so the 0x0A type byte is required (rv-19824-19..21).
	uint32 ParseDidKey(const FString& Key, bool& bOk)
	{
		FString Hex = Key;
		if (Hex.StartsWith(TEXT("0x")) || Hex.StartsWith(TEXT("0X")))
		{
			Hex = Hex.RightChop(2);
		}
		bOk = !Hex.IsEmpty() && Hex.Len() <= 8; // <=8 hex digits == fits uint32
		if (bOk)
		{
			for (const TCHAR C : Hex)
			{
				const bool bIsHex = (C >= '0' && C <= '9') || (C >= 'a' && C <= 'f') || (C >= 'A' && C <= 'F');
				if (!bIsHex)
				{
					bOk = false;
					break;
				}
			}
		}
		if (!bOk)
		{
			return 0u;
		}
		const uint32 Value = static_cast<uint32>(FCString::Strtoui64(*Hex, nullptr, 16)); // Len<=8 fits uint32
		bOk = ((Value >> 24) == 0x0Au); // Wave DID class byte (also rejects 0)
		return Value;
	}

	// Read <ProjectContent>/AcAssets/manifests/sound_assets.json and fill the registry with soft
	// refs. Returns the entry count, -1 on a MALFORMED manifest (parse error, no 'sounds' object, or
	// ANY invalid entry -- validation is all-or-nothing), or -2 when the manifest FILE is MISSING (the
	// pre-import case). On any negative return the caller must leave the existing committed registry
	// untouched rather than overwrite it; accordingly Registry.Waves is only replaced AFTER the entire
	// manifest validates and yields >=1 wave. The DID->path map is deterministic (fixed
	// /Game/AcAssets/Sounds/{hex}), so the asset is machine-independent.
	int32 PopulateRegistry(UAcSoundRegistry& Registry)
	{
		const FString ManifestPath = FPaths::Combine(FPaths::ProjectContentDir(),
			TEXT("AcAssets"), TEXT("manifests"), TEXT("sound_assets.json"));
		FString JsonText;
		if (!FFileHelper::LoadFileToString(JsonText, *ManifestPath))
		{
			UE_LOG(LogAcAudioBusGen, Warning,
				TEXT("sound_assets.json not found at %s -- leaving the existing registry untouched (import sounds first)"),
				*ManifestPath);
			return -2;
		}
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			UE_LOG(LogAcAudioBusGen, Error, TEXT("sound_assets.json parse failed"));
			return -1;
		}
		const TSharedPtr<FJsonObject>* Sounds = nullptr;
		if (!Root->TryGetObjectField(TEXT("sounds"), Sounds) || Sounds == nullptr)
		{
			// Malformed manifest (valid JSON, but no 'sounds' object). Do NOT clear the registry --
			// return an error so Generate skips the save and the committed registry stays intact
			// (rv-19824-18): Empty() runs only AFTER the schema is validated, just below.
			UE_LOG(LogAcAudioBusGen, Error,
				TEXT("sound_assets.json has no 'sounds' object -- leaving the existing registry untouched"));
			return -1;
		}
		// Build into a temporary map and validate every entry (string value, non-empty valid soft
		// path, hex key parsing to a valid 32-bit non-zero DID). Validation is ALL-OR-NOTHING: a
		// single malformed entry fails the whole manifest (return -1) so Generate skips the save and
		// the committed registry is neither cleared nor overwritten. A generated sound_assets.json is
		// always well-formed (zero skips), so this only ever trips on genuine corruption -- and never
		// replaces the committed 785-entry registry with a silently-incomplete subset (rv-19824-20).
		// Registry.Waves is not touched until the entire manifest validates.
		TMap<int32, TSoftObjectPtr<USoundWave>> Parsed;
		int32 Invalid = 0;
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Sounds)->Values)
		{
			FString AssetPath;
			bool bKeyOk = false;
			const uint32 Did = ParseDidKey(Pair.Key, bKeyOk);
			if (!bKeyOk
				|| !Pair.Value.IsValid() || !Pair.Value->TryGetString(AssetPath) || AssetPath.IsEmpty()
				|| !FSoftObjectPath(AssetPath).IsValid()
				|| Parsed.Contains(static_cast<int32>(Did))) // duplicate normalized DID (e.g. "0x0A.." vs "0a..")
			{
				++Invalid;
				continue;
			}
			Parsed.Add(static_cast<int32>(Did), TSoftObjectPtr<USoundWave>(FSoftObjectPath(AssetPath)));
		}
		if (Invalid > 0 || Parsed.Num() == 0)
		{
			UE_LOG(LogAcAudioBusGen, Error,
				TEXT("sound_assets.json has %d invalid entr(y/ies) (%d valid) -- leaving the existing registry untouched"),
				Invalid, Parsed.Num());
			return -1;
		}
		Registry.Waves = MoveTemp(Parsed);
		return Registry.Waves.Num();
	}
}

int32 UAcAudioBusGeneratorLibrary::Generate()
{
	// --- 1. Sound classes (the volume/settings hierarchy). ---
	USoundClass* Effects     = CreateOrLoad<USoundClass>(TEXT("SC_AcMattekarEffects"));
	USoundClass* World       = CreateOrLoad<USoundClass>(TEXT("SC_AcWorld"));
	USoundClass* Ambience    = CreateOrLoad<USoundClass>(TEXT("SC_AcAmbience"));
	USoundClass* Weather     = CreateOrLoad<USoundClass>(TEXT("SC_AcWeather"));
	USoundClass* Interface   = CreateOrLoad<USoundClass>(TEXT("SC_AcInterface"));
	USoundClass* Music       = CreateOrLoad<USoundClass>(TEXT("SC_AcMusic"));
	USoundClass* OriginalView = CreateOrLoad<USoundClass>(TEXT("SC_AcOriginalView"));
	if (!Effects || !World || !Ambience || !Weather || !Interface || !Music || !OriginalView)
	{
		UE_LOG(LogAcAudioBusGen, Error, TEXT("failed to create one or more sound classes"));
		return 1;
	}
	// --- 2. Submixes (create before wiring so each class can bind its DefaultSubmix). ---
	USoundSubmix* EffectsSmx      = CreateOrLoad<USoundSubmix>(TEXT("SMX_AcMattekarEffects"));
	USoundSubmix* WorldSmx        = CreateOrLoad<USoundSubmix>(TEXT("SMX_AcWorld"));
	USoundSubmix* AmbienceSmx     = CreateOrLoad<USoundSubmix>(TEXT("SMX_AcAmbience"));
	USoundSubmix* WeatherSmx      = CreateOrLoad<USoundSubmix>(TEXT("SMX_AcWeather"));
	USoundSubmix* InterfaceSmx    = CreateOrLoad<USoundSubmix>(TEXT("SMX_AcInterface"));
	USoundSubmix* MusicSmx        = CreateOrLoad<USoundSubmix>(TEXT("SMX_AcMusic"));
	USoundSubmix* OriginalViewSmx = CreateOrLoad<USoundSubmix>(TEXT("SMX_AcOriginalView"));
	// #1567: the Modern reverb send bus. No sound class routes to it; Modern world/ambience voices reach
	// it only through a per-voice submix send, so Faithful and Original View stay dry. It sits under
	// Effects so its wet output follows the durable Effects volume and the Original View crossfade.
	USoundSubmix* WorldReverbSmx  = CreateOrLoad<USoundSubmix>(TEXT("SMX_AcWorldReverb"));
	// #1570: Resonance Audio's binaural output for the opt-in Modern headphones mode. The spatializer is
	// an external send, so HRTF voices leave their bus submix; DefaultEngine.ini points Resonance's
	// OutputSubmix here so that mix still sits under Effects (volume, Original View crossfade, mono).
	USoundSubmix* WorldBinauralSmx = CreateOrLoad<USoundSubmix>(TEXT("SMX_AcWorldBinaural"));
	if (!EffectsSmx || !WorldSmx || !AmbienceSmx || !WeatherSmx || !InterfaceSmx || !MusicSmx || !OriginalViewSmx ||
		!WorldReverbSmx || !WorldBinauralSmx)
	{
		UE_LOG(LogAcAudioBusGen, Error, TEXT("failed to create one or more submixes"));
		return 3;
	}

	// --- 3. Wire the two graphs. ---
	// Sound-class hierarchy (volume): every bus is a child of Mattekar Effects, whose durable volume is
	// the player's Master Volume (#2811). Volume only: the submix graph below keeps Music and
	// OriginalView as their own roots, so the Original View crossfade and accessibility are unchanged.
	Effects->ChildClasses.Reset();
	USoundClass* const EffectsChildren[] = { World, Ambience, Weather, Interface, Music, OriginalView };
	for (USoundClass* Child : EffectsChildren)
	{
		Effects->ChildClasses.AddUnique(Child);
		Child->ParentClass = Effects;
	}
	// Submix hierarchy (DSP/routing): the four effect submixes route to the Effects submix; Effects,
	// Music, OriginalView route to master (null parent). SetParentSubmix manages both link sides.
	EffectsSmx->SetParentSubmix(nullptr);
	MusicSmx->SetParentSubmix(nullptr);
	OriginalViewSmx->SetParentSubmix(nullptr);
	WorldSmx->SetParentSubmix(EffectsSmx);
	AmbienceSmx->SetParentSubmix(EffectsSmx);
	WeatherSmx->SetParentSubmix(EffectsSmx);
	InterfaceSmx->SetParentSubmix(EffectsSmx);
	WorldReverbSmx->SetParentSubmix(EffectsSmx);
	WorldBinauralSmx->SetParentSubmix(EffectsSmx);
	// Resonance appends its reverb-plugin preset (which renders the binaural mix) to this submix's chain at
	// audio-device init. That preset is transient; never serialize it -- the committed chain stays empty.
	WorldBinauralSmx->SubmixEffectChain.Reset();
	// Bind each class to its submix: FSoundClassProperties::DefaultSubmix is what actually ROUTES a
	// sound played on the class into its submix (rv-19824-17). Without it a class's voices go
	// straight to master, ignoring the submix graph above.
	Effects->Properties.DefaultSubmix      = EffectsSmx;
	World->Properties.DefaultSubmix        = WorldSmx;
	Ambience->Properties.DefaultSubmix     = AmbienceSmx;
	Weather->Properties.DefaultSubmix      = WeatherSmx;
	Interface->Properties.DefaultSubmix    = InterfaceSmx;
	Music->Properties.DefaultSubmix        = MusicSmx;
	OriginalView->Properties.DefaultSubmix = OriginalViewSmx;

	// --- 4. Save both graphs. ---
	USoundClass* const AllClasses[] = { Effects, World, Ambience, Weather, Interface, Music, OriginalView };
	for (USoundClass* Cls : AllClasses)
	{
		if (!Save(Cls))
		{
			UE_LOG(LogAcAudioBusGen, Error, TEXT("failed to save sound class %s"), *Cls->GetName());
			return 2;
		}
	}
	USoundSubmix* const AllSubmixes[] = {
		EffectsSmx, WorldSmx, AmbienceSmx, WeatherSmx, InterfaceSmx, MusicSmx, OriginalViewSmx, WorldReverbSmx,
		WorldBinauralSmx };
	for (USoundSubmix* Smx : AllSubmixes)
	{
		if (!Save(Smx))
		{
			UE_LOG(LogAcAudioBusGen, Error, TEXT("failed to save submix %s"), *Smx->GetName());
			return 4;
		}
	}

	// --- 5. DID -> USoundWave registry (from sound_assets.json). ---
	UAcSoundRegistry* Registry = CreateOrLoad<UAcSoundRegistry>(TEXT("DA_AcSoundRegistry"));
	if (Registry == nullptr)
	{
		UE_LOG(LogAcAudioBusGen, Error, TEXT("failed to create the sound registry"));
		return 5;
	}
	const int32 WaveCount = PopulateRegistry(*Registry);
	if (WaveCount == -2)
	{
		// Manifest missing: leave the existing committed registry untouched (do NOT save an empty one).
		UE_LOG(LogAcAudioBusGen, Display,
			TEXT("Mattekar audio graph generated under %s: 7 sound classes, 9 submixes; registry left untouched (no manifest)"),
			kAudioDir);
		return 0;
	}
	if (WaveCount < 0 || !Save(Registry))
	{
		UE_LOG(LogAcAudioBusGen, Error, TEXT("failed to build/save the sound registry"));
		return 6;
	}

	UE_LOG(LogAcAudioBusGen, Display,
		TEXT("Mattekar audio graph generated under %s: 7 sound classes, 9 submixes, registry=%d wave(s)"),
		kAudioDir, WaveCount);
	return 0;
}
