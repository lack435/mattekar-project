// The durable MattekarUser.ini user-layer codec (keys, enum spellings, v5/v6/v7
// readers and the v7 writer) and the MattekarPlayerSettingsMigration probe,
// classifier and test adapters built on it. The settings owner in
// MattekarPlayerSettings.cpp reaches the codec through MattekarPlayerSettingsMigration.h.
#include "MattekarPlayerSettingsMigration.h"

#include "AcBridgeLog.h"
#include "MattekarSettingsApplyJournal.h"

#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"

namespace MattekarPlayerSettingsCodec
{
	struct FMattekarRenditionConfigEntry
	{
		EMattekarRendition Value;
		const TCHAR* Name;
	};

	constexpr FMattekarRenditionConfigEntry RenditionConfigEntries[] = {
		{EMattekarRendition::Classic, TEXT("Classic")},
		{EMattekarRendition::Restored, TEXT("Restored")},
		{EMattekarRendition::Remastered, TEXT("Remastered")}};

	struct FMattekarRenditionField
	{
		const TCHAR* Key;
		EMattekarRendition FMattekarRenditionSelection::* Member;
	};

	constexpr FMattekarRenditionField RenditionFields[] = {
		{TEXT("WorldArtRendition"), &FMattekarRenditionSelection::WorldArt},
		{TEXT("CharactersRendition"), &FMattekarRenditionSelection::Characters},
		{TEXT("AnimationRendition"), &FMattekarRenditionSelection::Animation},
		{TEXT("EffectsRendition"), &FMattekarRenditionSelection::Effects},
		{TEXT("InterfaceArtRendition"), &FMattekarRenditionSelection::InterfaceArt},
		{TEXT("AudioSourcesRendition"), &FMattekarRenditionSelection::AudioSources},
		{TEXT("EnvironmentRendition"), &FMattekarRenditionSelection::Environment},
		{TEXT("WaterRendition"), &FMattekarRenditionSelection::Water}};

	template <typename VisitorType>
	void ForEachDurableV7Key(VisitorType&& Visitor)
	{
		Visitor(TEXT("SettingsSchemaVersion"));
		for (const FMattekarRenditionField& Field : RenditionFields)
		{
			Visitor(Field.Key);
		}
		Visitor(TEXT("bReduceEnvironmentalMotion"));
		Visitor(TEXT("ProfileOriginV1"));
		Visitor(TEXT("BiomeDressingQuality"));
		Visitor(TEXT("WaterQuality"));
		Visitor(TEXT("bSurfaceDetailEnabled"));
		Visitor(TEXT("CharacterDetail"));
	}

	bool ParseSchemaVersion(const FString& Value, int32& OutVersion)
	{
		FString Normalized = Value;
		Normalized.TrimStartAndEndInline();
		return !Normalized.IsEmpty() && LexTryParseString(OutVersion, *Normalized);
	}

	bool MatchesEnumValue(const FString& Value, const TCHAR* Name)
	{
		FString Normalized = Value;
		Normalized.TrimStartAndEndInline();
		return Normalized.Equals(Name, ESearchCase::CaseSensitive) ||
			Normalized.EndsWith(FString(TEXT("::")) + Name, ESearchCase::CaseSensitive);
	}

	bool ParseRendition(const FString& Value, EMattekarRendition& OutValue)
	{
		for (const FMattekarRenditionConfigEntry& Entry : RenditionConfigEntries)
		{
			if (MatchesEnumValue(Value, Entry.Name))
			{
				OutValue = Entry.Value;
				return true;
			}
		}
		return false;
	}

	bool ParseProfileOrigin(const FString& Value, EMattekarProfileOriginV1& OutValue)
	{
		if (MatchesEnumValue(Value, TEXT("FreshV5")))
		{
			OutValue = EMattekarProfileOriginV1::FreshV5;
			return true;
		}
		if (MatchesEnumValue(Value, TEXT("MigratedPreV5")))
		{
			OutValue = EMattekarProfileOriginV1::MigratedPreV5;
			return true;
		}
		return false;
	}

	const TCHAR* RenditionConfigValue(EMattekarRendition Value)
	{
		for (const FMattekarRenditionConfigEntry& Entry : RenditionConfigEntries)
		{
			if (Entry.Value == Value)
			{
				return Entry.Name;
			}
		}
		return RenditionConfigEntries[0].Name;
	}

	const TCHAR* ProfileOriginConfigValue(EMattekarProfileOriginV1 Value)
	{
		return Value == EMattekarProfileOriginV1::FreshV5
			? TEXT("FreshV5") : TEXT("MigratedPreV5");
	}

	const TCHAR* BiomeQualityConfigValue(EAcBiomeDressingQuality Value)
	{
		switch (Value)
		{
		case EAcBiomeDressingQuality::Off: return TEXT("Off");
		case EAcBiomeDressingQuality::Low: return TEXT("Low");
		case EAcBiomeDressingQuality::Medium: return TEXT("Medium");
		case EAcBiomeDressingQuality::Ultra: return TEXT("Ultra");
		default: return TEXT("High");
		}
	}

	bool ParseBiomeQuality(const FString& Value, EAcBiomeDressingQuality& OutValue)
	{
		for (uint8 Raw = static_cast<uint8>(EAcBiomeDressingQuality::Off);
			Raw <= static_cast<uint8>(EAcBiomeDressingQuality::Ultra); ++Raw)
		{
			const EAcBiomeDressingQuality Candidate =
				static_cast<EAcBiomeDressingQuality>(Raw);
			if (MatchesEnumValue(Value, BiomeQualityConfigValue(Candidate)))
			{
				OutValue = Candidate;
				return true;
			}
		}
		return false;
	}

	const TCHAR* WaterQualityConfigValue(EAcWaterQuality Value)
	{
		switch (Value)
		{
		case EAcWaterQuality::Low: return TEXT("Low");
		case EAcWaterQuality::Medium: return TEXT("Medium");
		case EAcWaterQuality::Ultra: return TEXT("Ultra");
		default: return TEXT("High");
		}
	}

	bool ParseWaterQuality(const FString& Value, EAcWaterQuality& OutValue)
	{
		for (uint8 Raw = static_cast<uint8>(EAcWaterQuality::Low);
			Raw <= static_cast<uint8>(EAcWaterQuality::Ultra); ++Raw)
		{
			const EAcWaterQuality Candidate = static_cast<EAcWaterQuality>(Raw);
			if (MatchesEnumValue(Value, WaterQualityConfigValue(Candidate)))
			{
				OutValue = Candidate;
				return true;
			}
		}
		return false;
	}

	const TCHAR* CharacterDetailConfigValue(EAcCharacterDetail Value)
	{
		switch (Value)
		{
		case EAcCharacterDetail::Low: return TEXT("Low");
		case EAcCharacterDetail::Medium: return TEXT("Medium");
		case EAcCharacterDetail::Ultra: return TEXT("Ultra");
		default: return TEXT("High");
		}
	}

	bool ParseCharacterDetail(const FString& Value, EAcCharacterDetail& OutValue)
	{
		for (uint8 Raw = static_cast<uint8>(EAcCharacterDetail::Low);
			Raw <= static_cast<uint8>(EAcCharacterDetail::Ultra); ++Raw)
		{
			const EAcCharacterDetail Candidate = static_cast<EAcCharacterDetail>(Raw);
			if (MatchesEnumValue(Value, CharacterDetailConfigValue(Candidate)))
			{
				OutValue = Candidate;
				return true;
			}
		}
		return false;
	}

	void ApplyDurableV7Keys(
		FConfigFile& Config,
		const FMattekarV7UserLayer& Values)
	{
		Config.SetString(SettingsSection, TEXT("SettingsSchemaVersion"),
			*FString::FromInt(UMattekarPlayerSettings::CurrentSchemaVersion));
		for (const FMattekarRenditionField& Field : RenditionFields)
		{
			Config.SetString(SettingsSection, Field.Key,
				RenditionConfigValue(Values.Renditions.*Field.Member));
		}
		Config.SetBool(SettingsSection, TEXT("bReduceEnvironmentalMotion"),
			Values.bReduceEnvironmentalMotion);
		Config.SetString(SettingsSection, TEXT("ProfileOriginV1"),
			ProfileOriginConfigValue(Values.Origin));
		Config.SetString(SettingsSection, TEXT("BiomeDressingQuality"),
			BiomeQualityConfigValue(Values.BiomeDressingQuality));
		Config.SetString(SettingsSection, TEXT("WaterQuality"),
			WaterQualityConfigValue(Values.WaterQuality));
		Config.SetBool(SettingsSection, TEXT("bSurfaceDetailEnabled"),
			Values.bSurfaceDetailEnabled);
		Config.SetString(SettingsSection, TEXT("CharacterDetail"),
			CharacterDetailConfigValue(Values.CharacterDetail));
	}

	bool ReadDurableV5Keys(FConfigFile& Config, FMattekarV5UserLayer& OutValues)
	{
		FString SchemaValue;
		int32 SchemaVersion = 0;
		if (!Config.GetString(SettingsSection, TEXT("SettingsSchemaVersion"), SchemaValue) ||
			!ParseSchemaVersion(SchemaValue, SchemaVersion) ||
			SchemaVersion != 5)
		{
			return false;
		}
		for (const FMattekarRenditionField& Field : RenditionFields)
		{
			FString Value;
			EMattekarRendition Parsed = EMattekarRendition::Classic;
			if (!Config.GetString(SettingsSection, Field.Key, Value) ||
				!ParseRendition(Value, Parsed))
			{
				return false;
			}
			OutValues.Renditions.*Field.Member = Parsed;
		}
		if (!Config.GetBool(SettingsSection, TEXT("bReduceEnvironmentalMotion"),
			OutValues.bReduceEnvironmentalMotion))
		{
			return false;
		}
		FString OriginValue;
		return Config.GetString(SettingsSection, TEXT("ProfileOriginV1"), OriginValue) &&
			ParseProfileOrigin(OriginValue, OutValues.Origin);
	}

	bool ReadDurableProfileKeys(
		FConfigFile& Config,
		int32 ExpectedSchemaVersion,
		FMattekarV7UserLayer& OutValues,
		bool* OutBiomeQualityRepaired = nullptr,
		bool* OutWaterQualityRepaired = nullptr,
		bool* OutCharacterDetailDerived = nullptr)
	{
		if (OutCharacterDetailDerived)
		{
			*OutCharacterDetailDerived = false;
		}
		if (OutBiomeQualityRepaired)
		{
			*OutBiomeQualityRepaired = false;
		}
		if (OutWaterQualityRepaired)
		{
			*OutWaterQualityRepaired = false;
		}
		FMattekarV5UserLayer V5Values;
		FString SchemaValue;
		int32 SchemaVersion = 0;
		if (!Config.GetString(SettingsSection, TEXT("SettingsSchemaVersion"), SchemaValue) ||
			!ParseSchemaVersion(SchemaValue, SchemaVersion) ||
			SchemaVersion != ExpectedSchemaVersion)
		{
			return false;
		}
		for (const FMattekarRenditionField& Field : RenditionFields)
		{
			FString Value;
			EMattekarRendition Parsed = EMattekarRendition::Classic;
			if (!Config.GetString(SettingsSection, Field.Key, Value) ||
				!ParseRendition(Value, Parsed))
			{
				return false;
			}
			V5Values.Renditions.*Field.Member = Parsed;
		}
		if (!Config.GetBool(SettingsSection, TEXT("bReduceEnvironmentalMotion"),
			V5Values.bReduceEnvironmentalMotion))
		{
			return false;
		}
		FString OriginValue;
		FString BiomeValue;
		FString WaterValue;
		if (!Config.GetString(SettingsSection, TEXT("ProfileOriginV1"), OriginValue) ||
			!ParseProfileOrigin(OriginValue, V5Values.Origin))
		{
			return false;
		}
		if (!Config.GetString(SettingsSection, TEXT("BiomeDressingQuality"), BiomeValue) ||
			!ParseBiomeQuality(BiomeValue, OutValues.BiomeDressingQuality))
		{
			OutValues.BiomeDressingQuality = EAcBiomeDressingQuality::High;
			if (OutBiomeQualityRepaired)
			{
				*OutBiomeQualityRepaired = true;
			}
		}
		if (!Config.GetString(SettingsSection, TEXT("WaterQuality"), WaterValue) ||
			!ParseWaterQuality(WaterValue, OutValues.WaterQuality))
		{
			OutValues.WaterQuality = EAcWaterQuality::High;
			if (OutWaterQualityRepaired)
			{
				*OutWaterQualityRepaired = true;
			}
		}
		// #4534: additive, so a missing key is not a repair to report. This reader has no Overall Quality to derive
		// it from: it reads High and says so, and the settings owner takes the tier of the committed Overall.
		FString CharacterDetailValue;
		if (!Config.GetString(SettingsSection, TEXT("CharacterDetail"), CharacterDetailValue) ||
			!ParseCharacterDetail(CharacterDetailValue, OutValues.CharacterDetail))
		{
			OutValues.CharacterDetail = EAcCharacterDetail::High;
			if (OutCharacterDetailDerived)
			{
				*OutCharacterDetailDerived = true;
			}
		}
		OutValues.Renditions = V5Values.Renditions;
		OutValues.bReduceEnvironmentalMotion = V5Values.bReduceEnvironmentalMotion;
		OutValues.Origin = V5Values.Origin;
		if (ExpectedSchemaVersion >= 7 &&
			!Config.GetBool(SettingsSection, TEXT("bSurfaceDetailEnabled"),
				OutValues.bSurfaceDetailEnabled))
		{
			return false;
		}
		if (ExpectedSchemaVersion < 7)
		{
			OutValues.bSurfaceDetailEnabled = true;
		}
		return true;
	}

	FMattekarV7UserLayer CaptureV7UserLayer(
		const UMattekarPlayerSettings& Settings)
	{
		FMattekarV7UserLayer Values;
		Values.Renditions = Settings.GetRenditionSelection();
		Values.bReduceEnvironmentalMotion = Settings.GetReduceEnvironmentalMotion();
		Values.Origin = Settings.GetProfileOrigin();
		Values.BiomeDressingQuality = Settings.GetBiomeDressingQuality();
		Values.WaterQuality = Settings.GetWaterQuality();
		Values.bSurfaceDetailEnabled = Settings.GetSurfaceDetailEnabled();
		Values.CharacterDetail = Settings.GetCharacterDetail();
		return Values;
	}

	bool SerializeConfigCandidate(
		const FConfigFile& Config,
		const FString& Filename,
		const FMattekarV7UserLayer* RequiredV7Values,
		TArray<uint8>& OutBytes,
		FString& OutError)
	{
		FString Text;
		// Retain Branch for the first pass so UE elides values inherited unchanged from
		// Default*.ini. For MattekarUser.ini, parse that user-layer delta into a branchless
		// file and add the durable v7 provenance before the final write. This keeps shipped
		// defaults elided while guaranteeing that a standalone next-start probe sees v7.
		FConfigFile Standalone = Config;
		Standalone.WriteToString(
			Text, Filename, TEXT("; Published by the Mattekar settings owner\n"));
		if (RequiredV7Values != nullptr)
		{
			FConfigFile UserLayer;
			UserLayer.ProcessInputFileContents(Text, Filename);
			ApplyDurableV7Keys(UserLayer, *RequiredV7Values);
			Text.Reset();
			UserLayer.WriteToString(
				Text, Filename, TEXT("; Published by the Mattekar settings owner\n"));

			FConfigFile RoundTrip;
			RoundTrip.ProcessInputFileContents(Text, Filename);
			FMattekarV7UserLayer RoundTripValues;
			if (!ReadDurableProfileKeys(RoundTrip,
				UMattekarPlayerSettings::CurrentSchemaVersion, RoundTripValues))
			{
				OutError = FString::Printf(
					TEXT("serialized v7 user layer did not round-trip: %s"), *Filename);
				return false;
			}
		}
		FTCHARToUTF8 Utf8(*Text);
		if (Utf8.Length() <= 0 ||
			static_cast<uint64>(Utf8.Length()) >
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes)
		{
			OutError = FString::Printf(
				TEXT("settings candidate is empty or exceeds the v1 bound: %s"),
				*Filename);
			return false;
		}
		OutBytes.Reset(Utf8.Length());
		OutBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		return true;
	}

	bool HasValidV5Payload(FConfigFile& Config)
	{
		FMattekarV5UserLayer Values;
		return ReadDurableV5Keys(Config, Values);
	}

	bool HasValidV6Payload(
		FConfigFile& Config,
		bool& OutBiomeQualityRepaired,
		bool& OutWaterQualityRepaired,
		bool& OutCharacterDetailDerived)
	{
		FMattekarV7UserLayer Values;
		return ReadDurableProfileKeys(Config, 6, Values, &OutBiomeQualityRepaired,
			&OutWaterQualityRepaired, &OutCharacterDetailDerived);
	}

	bool HasValidV7Payload(FConfigFile& Config, bool& OutBiomeQualityRepaired,
		bool& OutWaterQualityRepaired, bool& OutCharacterDetailDerived)
	{
		FMattekarV7UserLayer Values;
		return ReadDurableProfileKeys(
			Config, UMattekarPlayerSettings::CurrentSchemaVersion, Values,
			&OutBiomeQualityRepaired, &OutWaterQualityRepaired, &OutCharacterDetailDerived);
	}

	EAcBiomeDressingQuality BiomeQualityFromOverall(int32 Overall)
	{
		return Overall >= 0 && Overall <= 3
			? static_cast<EAcBiomeDressingQuality>(Overall + 1)
			: EAcBiomeDressingQuality::High;
	}

	EAcWaterQuality WaterQualityFromOverall(int32 Overall)
	{
		return Overall >= 0 && Overall <= 3
			? static_cast<EAcWaterQuality>(Overall)
			: EAcWaterQuality::High;
	}

	EAcCharacterDetail CharacterDetailFromOverall(int32 Overall)
	{
		return Overall >= 0 && Overall <= 3
			? static_cast<EAcCharacterDetail>(Overall)
			: EAcCharacterDetail::High;
	}

	EAcCharacterDetail ResolveLoadedCharacterDetail(
		const FMattekarProfileProbe& Probe, EAcCharacterDetail Loaded, int32 Overall)
	{
		return Probe.bCharacterDetailDerived ? CharacterDetailFromOverall(Overall) : Loaded;
	}

	void ApplyV5QualityMigrationContents(
		const FString& Contents, const FString& FileHint, int32 Overall,
		UMattekarPlayerSettings& Settings)
	{
		Settings.SetBiomeDressingQuality(BiomeQualityFromOverall(Overall));
		Settings.SetWaterQuality(WaterQualityFromOverall(Overall));
		Settings.SetCharacterDetail(CharacterDetailFromOverall(Overall));
		FConfigFile UserLayer;
		UserLayer.ProcessInputFileContents(Contents, FileHint);
		FString Value;
		if (UserLayer.GetString(SettingsSection, TEXT("BiomeDressingQuality"), Value))
		{
			EAcBiomeDressingQuality Parsed = EAcBiomeDressingQuality::High;
			Settings.SetBiomeDressingQuality(
				ParseBiomeQuality(Value, Parsed) ? Parsed : EAcBiomeDressingQuality::High);
		}
		if (UserLayer.GetString(SettingsSection, TEXT("WaterQuality"), Value))
		{
			EAcWaterQuality Parsed = EAcWaterQuality::High;
			Settings.SetWaterQuality(
				ParseWaterQuality(Value, Parsed) ? Parsed : EAcWaterQuality::High);
		}
		if (UserLayer.GetString(SettingsSection, TEXT("CharacterDetail"), Value))
		{
			EAcCharacterDetail Parsed = EAcCharacterDetail::High;
			Settings.SetCharacterDetail(ParseCharacterDetail(Value, Parsed)
				? Parsed : CharacterDetailFromOverall(Overall));
		}
	}

	void ApplyV5QualityMigration(
		const FString& Filename, int32 Overall, UMattekarPlayerSettings& Settings)
	{
		FString Contents;
		if (!FFileHelper::LoadFileToString(Contents, *Filename))
		{
			Settings.SetBiomeDressingQuality(BiomeQualityFromOverall(Overall));
			Settings.SetWaterQuality(WaterQualityFromOverall(Overall));
			Settings.SetCharacterDetail(CharacterDetailFromOverall(Overall));
			return;
		}
		ApplyV5QualityMigrationContents(Contents, Filename, Overall, Settings);
	}
}

#if WITH_DEV_AUTOMATION_TESTS

bool MattekarPlayerSettingsMigration::PersistUserLayer(
	const FString& Filename,
	const FMattekarV7UserLayer& Values,
	FString& OutError)
{
	OutError.Reset();
	FString Contents;
	if (!FFileHelper::LoadFileToString(Contents, *Filename))
	{
		OutError = FString::Printf(TEXT("could not read writable user layer: %s"),
			*Filename);
		UE_LOG(LogAcUi, Error, TEXT("%s"), *OutError);
		return false;
	}
	FConfigFile UserLayer;
	UserLayer.ProcessInputFileContents(Contents, Filename);
	MattekarPlayerSettingsCodec::ApplyDurableV7Keys(UserLayer, Values);
	// Do not supply an IniRootName: this is the writable user layer itself,
	// and these durable v6 keys must not be diffed away against staged defaults.
	UserLayer.UpdateSections(*Filename);
	if (Classify(ProbeUserLayer(Filename)) !=
		EMattekarProfileLoadAction::PreserveV7)
	{
		OutError = FString::Printf(TEXT("v7 user layer did not round-trip: %s"),
			*Filename);
		UE_LOG(LogAcUi, Error, TEXT("%s"), *OutError);
		return false;
	}
	return true;
}

bool MattekarPlayerSettingsMigration::ReadUserLayer(
	const FString& Filename,
	FMattekarV7UserLayer& OutValues)
{
	FString Contents;
	if (!FFileHelper::LoadFileToString(Contents, *Filename))
	{
		return false;
	}
	FConfigFile UserLayer;
	UserLayer.ProcessInputFileContents(Contents, Filename);
	FString SchemaText;
	int32 SchemaVersion = 0;
	if (!UserLayer.GetString(MattekarPlayerSettingsCodec::SettingsSection,
			TEXT("SettingsSchemaVersion"), SchemaText) ||
		!MattekarPlayerSettingsCodec::ParseSchemaVersion(SchemaText, SchemaVersion))
	{
		return false;
	}
	return MattekarPlayerSettingsCodec::ReadDurableProfileKeys(UserLayer, SchemaVersion, OutValues);
}

FMattekarV7UserLayer MattekarPlayerSettingsMigration::MigrateV5QualitiesForProof(
	FStringView Contents, int32 Overall)
{
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	MattekarPlayerSettingsCodec::ApplyV5QualityMigrationContents(
		FString(Contents), TEXT("MattekarPlayerSettingsMigrationProof.ini"), Overall, *Settings);
	return MattekarPlayerSettingsCodec::CaptureV7UserLayer(*Settings);
}

bool MattekarPlayerSettingsMigration::ProtectUserLayerInConfigCache(
	FConfigFile& CachedUserLayer,
	const FMattekarV7UserLayer& Values)
{
	if (CachedUserLayer.Branch == nullptr)
	{
		return false;
	}
	return ProtectUserLayerForFlush(
		CachedUserLayer, CachedUserLayer.Branch->FinalCombinedLayers, Values);
}

bool MattekarPlayerSettingsMigration::ProtectUserLayerForFlush(
	FConfigFile& CachedUserLayer,
	FConfigFile& ComparisonSource,
	const FMattekarV7UserLayer& Values)
{
	MattekarPlayerSettingsCodec::ApplyDurableV7Keys(CachedUserLayer, Values);
	// FConfigFile::WriteToStringInternal compares InMemoryFile values against
	// FConfigBranch::FinalCombinedLayers. The branch can recombine, so every
	// owner flush re-applies this protection before writing.
	MattekarPlayerSettingsCodec::ForEachDurableV7Key([&ComparisonSource](const TCHAR* Key)
	{
		ComparisonSource.RemoveKeyFromSection(MattekarPlayerSettingsCodec::SettingsSection, FName(Key));
	});
	bool bProtected = true;
	MattekarPlayerSettingsCodec::ForEachDurableV7Key([&](const TCHAR* Key)
	{
		FString CachedValue;
		FString ComparisonValue;
		bProtected = CachedUserLayer.GetString(
			MattekarPlayerSettingsCodec::SettingsSection, Key, CachedValue) && bProtected;
		bProtected = !ComparisonSource.GetString(
			MattekarPlayerSettingsCodec::SettingsSection, Key, ComparisonValue) && bProtected;
	});
	return bProtected;
}

#endif

FMattekarProfileProbe MattekarPlayerSettingsMigration::ProbeUserLayerContents(
	bool bWritableUserFileExisted,
	bool bReadSucceeded,
	FStringView Contents,
	const FString& FileHint)
{
	FMattekarProfileProbe Probe;
	Probe.bWritableUserFileExisted = bWritableUserFileExisted;
	Probe.bReadable = bReadSucceeded;
	if (!bWritableUserFileExisted || !bReadSucceeded)
	{
		return Probe;
	}

	FString Buffer(Contents.Len(), Contents.GetData());
	FString TrimmedBuffer = Buffer;
	TrimmedBuffer.TrimStartAndEndInline();
	Probe.bHasNonWhitespaceInput = !TrimmedBuffer.IsEmpty();
	FConfigFile Config;
	Config.ProcessInputFileContents(Buffer, FileHint);
	Probe.bAnySectionPresent = Config.Num() > 0;
	Probe.bSettingsSectionPresent = Config.Contains(MattekarPlayerSettingsCodec::SettingsSection);
	if (!Probe.bSettingsSectionPresent)
	{
		return Probe;
	}

	FString SchemaValue;
	Probe.bSchemaPresent = Config.GetString(
		MattekarPlayerSettingsCodec::SettingsSection, TEXT("SettingsSchemaVersion"), SchemaValue);
	if (Probe.bSchemaPresent)
	{
		Probe.bSchemaValid =
			MattekarPlayerSettingsCodec::ParseSchemaVersion(SchemaValue, Probe.SchemaVersion);
	}

	Probe.bV5PayloadValid = MattekarPlayerSettingsCodec::HasValidV5Payload(Config);
	Probe.bV6PayloadValid = MattekarPlayerSettingsCodec::HasValidV6Payload(Config,
		Probe.bV6BiomeQualityRepaired, Probe.bV6WaterQualityRepaired, Probe.bCharacterDetailDerived);
	if (Probe.SchemaVersion == UMattekarPlayerSettings::CurrentSchemaVersion)
	{
		Probe.bV7PayloadValid = MattekarPlayerSettingsCodec::HasValidV7Payload(Config,
			Probe.bV6BiomeQualityRepaired, Probe.bV6WaterQualityRepaired, Probe.bCharacterDetailDerived);
	}
	return Probe;
}

FMattekarProfileProbe MattekarPlayerSettingsMigration::ProbeUserLayer(
	const FString& Filename)
{
	const bool bExists = IFileManager::Get().FileExists(*Filename);
	FString Contents;
	const bool bRead = bExists && FFileHelper::LoadFileToString(Contents, *Filename);
	return ProbeUserLayerContents(bExists, bRead, Contents, Filename);
}

EMattekarProfileLoadAction MattekarPlayerSettingsMigration::Classify(
	const FMattekarProfileProbe& Probe)
{
	if (!Probe.bWritableUserFileExisted)
	{
		return EMattekarProfileLoadAction::FreshV7;
	}
	if (!Probe.bReadable)
	{
		return EMattekarProfileLoadAction::RecoverClassic;
	}
	if (!Probe.bSettingsSectionPresent)
	{
		return Probe.bAnySectionPresent || !Probe.bHasNonWhitespaceInput
			? EMattekarProfileLoadAction::MigratePreV5
			: EMattekarProfileLoadAction::RecoverClassic;
	}
	if (!Probe.bSchemaPresent)
	{
		return EMattekarProfileLoadAction::MigratePreV5;
	}
	if (!Probe.bSchemaValid || Probe.SchemaVersion < 1 ||
		Probe.SchemaVersion > UMattekarPlayerSettings::CurrentSchemaVersion)
	{
		return EMattekarProfileLoadAction::RecoverClassic;
	}
	if (Probe.SchemaVersion == 5)
	{
		return Probe.bV5PayloadValid
			? EMattekarProfileLoadAction::MigrateV5ToV7
			: EMattekarProfileLoadAction::RecoverClassic;
	}
	if (Probe.SchemaVersion == 6)
	{
		return Probe.bV6PayloadValid
			? EMattekarProfileLoadAction::MigrateV6ToV7
			: EMattekarProfileLoadAction::RecoverClassic;
	}
	if (Probe.SchemaVersion < UMattekarPlayerSettings::CurrentSchemaVersion)
	{
		return EMattekarProfileLoadAction::MigratePreV5;
	}
	return Probe.bV7PayloadValid
		? EMattekarProfileLoadAction::PreserveV7
		: EMattekarProfileLoadAction::RecoverClassic;
}
