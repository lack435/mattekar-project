#include "MattekarPlayerSettings.h"
#include "MattekarPlayerSettingsMigration.h"
#include "MattekarGameUserSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	const TCHAR* ValidV5Profile = TEXT(R"INI(
[/Script/AcBridge.MattekarPlayerSettings]
SettingsSchemaVersion=5
ProfileOriginV1=MigratedPreV5
WorldArtRendition=Classic
CharactersRendition=Restored
AnimationRendition=Classic
EffectsRendition=Classic
InterfaceArtRendition=Classic
AudioSourcesRendition=Classic
EnvironmentRendition=Classic
WaterRendition=Classic
bReduceEnvironmentalMotion=False
	)INI");
	const TCHAR* ValidV6Profile = TEXT(R"INI(
[/Script/AcBridge.MattekarPlayerSettings]
SettingsSchemaVersion=6
ProfileOriginV1=MigratedPreV5
WorldArtRendition=Classic
CharactersRendition=Restored
AnimationRendition=Classic
EffectsRendition=Classic
InterfaceArtRendition=Classic
AudioSourcesRendition=Classic
EnvironmentRendition=Restored
WaterRendition=Classic
bReduceEnvironmentalMotion=False
BiomeDressingQuality=Off
WaterQuality=Ultra
)INI");
	const TCHAR* ValidV7Profile = TEXT(R"INI(
[/Script/AcBridge.MattekarPlayerSettings]
SettingsSchemaVersion=7
ProfileOriginV1=MigratedPreV5
WorldArtRendition=Classic
CharactersRendition=Restored
AnimationRendition=Classic
EffectsRendition=Classic
InterfaceArtRendition=Classic
AudioSourcesRendition=Classic
EnvironmentRendition=Restored
WaterRendition=Classic
bReduceEnvironmentalMotion=False
BiomeDressingQuality=Off
WaterQuality=Ultra
bSurfaceDetailEnabled=False
)INI");

	EMattekarProfileLoadAction ClassifyContents(const FString& Contents)
	{
		return MattekarPlayerSettingsMigration::Classify(
			MattekarPlayerSettingsMigration::ProbeUserLayerContents(
				true, true, Contents));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarPresentationProfileTest,
	"Mattekar.Presentation.Settings.ProfileDerivation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarPresentationProfileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("unset resolution scale persists as the Mattekar default"),
		MattekarResolutionScale::Normalize(0.0f), MattekarResolutionScale::Default);
	TestEqual(TEXT("Classic serialized value"),
		static_cast<uint8>(EMattekarRendition::Classic), uint8{0});
	TestEqual(TEXT("Restored serialized value"),
		static_cast<uint8>(EMattekarRendition::Restored), uint8{1});
	TestEqual(TEXT("Remastered serialized value"),
		static_cast<uint8>(EMattekarRendition::Remastered), uint8{2});

	for (const EMattekarRendition Rendition : {
		EMattekarRendition::Classic,
		EMattekarRendition::Restored,
		EMattekarRendition::Remastered})
	{
		const EMattekarPresentationProfile Expected =
			Rendition == EMattekarRendition::Classic
			? EMattekarPresentationProfile::Classic
			: Rendition == EMattekarRendition::Restored
			? EMattekarPresentationProfile::Restored
			: EMattekarPresentationProfile::Remastered;
		TestEqual(TEXT("uniform children derive their named profile"),
			FMattekarRenditionSelection::Uniform(Rendition).DeriveProfile(), Expected);
	}

	FMattekarRenditionSelection Mixed = FMattekarRenditionSelection::Uniform(
		EMattekarRendition::Classic);
	Mixed.Characters = EMattekarRendition::Restored;
	TestEqual(TEXT("mixed requested children derive Custom"),
		Mixed.DeriveProfile(), EMattekarPresentationProfile::Custom);

	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	TestTrue(TEXT("named Remastered profile is selectable"),
		Settings->ApplyNamedPresentationProfile(
			EMattekarPresentationProfile::Remastered));
	TestEqual(TEXT("named profile writes all eight children"),
		Settings->GetRenditionSelection(),
		FMattekarRenditionSelection::Uniform(EMattekarRendition::Remastered));
	const FMattekarRenditionSelection BeforeCustom = Settings->GetRenditionSelection();
	TestFalse(TEXT("Custom cannot be selected"),
		Settings->ApplyNamedPresentationProfile(
			EMattekarPresentationProfile::Custom));
	TestEqual(TEXT("rejected Custom does not change a child"),
		Settings->GetRenditionSelection(), BeforeCustom);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarPresentationFreshDefaultTest,
	"Mattekar.Presentation.Settings.FreshDefault",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarPresentationFreshDefaultTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// ADR 0027 section 3: new profiles start Remastered. Reset to Defaults and the shipped
	// default layer must agree with it, so a new player and one who pressed Defaults match.
	TestEqual(TEXT("fresh profiles start Remastered"),
		MattekarFreshProfileRendition, EMattekarRendition::Remastered);
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ApplyNamedPresentationProfile(EMattekarPresentationProfile::Classic);
	Settings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("Reset restores the fresh-profile rendition"),
		Settings->GetRenditionSelection(),
		FMattekarRenditionSelection::Uniform(MattekarFreshProfileRendition));

	FConfigFile DefaultLayer;
	DefaultLayer.Read(FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("DefaultMattekarUser.ini")));
	const FString Expected = StaticEnum<EMattekarRendition>()->GetNameStringByValue(
		static_cast<int64>(MattekarFreshProfileRendition));
	for (const TCHAR* Key : {
		TEXT("WorldArtRendition"), TEXT("CharactersRendition"), TEXT("AnimationRendition"),
		TEXT("EffectsRendition"), TEXT("InterfaceArtRendition"), TEXT("AudioSourcesRendition"),
		TEXT("EnvironmentRendition"), TEXT("WaterRendition")})
	{
		FString Shipped;
		DefaultLayer.GetString(TEXT("/Script/AcBridge.MattekarPlayerSettings"), Key, Shipped);
		TestEqual(FString::Printf(TEXT("shipped %s = fresh default"), Key), Shipped, Expected);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarAudioVolumeDefaultsTest,
	"Mattekar.Settings.Audio.VolumeDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarAudioVolumeDefaultsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A new player and one who pressed Defaults must hear the same mix: the shipped default
	// layer and Reset to Defaults agree on every volume (Ambience ships at 0.25).
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->SetAmbienceVolume(0.9f);
	Settings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("Ambience resets to 0.25"), Settings->GetAmbienceVolume(), 0.25f);

	FConfigFile DefaultLayer;
	DefaultLayer.Read(FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("DefaultMattekarUser.ini")));
	const TPair<const TCHAR*, float> Volumes[] = {
		{TEXT("MattekarEffectsVolume"), Settings->GetMattekarEffectsVolume()},
		{TEXT("WorldVolume"), Settings->GetWorldVolume()},
		{TEXT("AmbienceVolume"), Settings->GetAmbienceVolume()},
		{TEXT("WeatherVolume"), Settings->GetWeatherVolume()},
		{TEXT("InterfaceVolume"), Settings->GetInterfaceVolume()},
		{TEXT("MusicVolume"), Settings->GetMusicVolume()}};
	for (const TPair<const TCHAR*, float>& Volume : Volumes)
	{
		FString Shipped;
		const bool bFound = DefaultLayer.GetString(
			TEXT("/Script/AcBridge.MattekarPlayerSettings"), Volume.Key, Shipped);
		TestTrue(FString::Printf(TEXT("shipped layer has %s"), Volume.Key), bFound);
		TestEqual(FString::Printf(TEXT("shipped %s = Reset to Defaults"), Volume.Key),
			FCString::Atof(*Shipped), Volume.Value);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarPresentationMigrationMatrixTest,
	"Mattekar.Presentation.Settings.MigrationMatrix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarPresentationMigrationMatrixTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMattekarProfileProbe FreshProbe;
	TestEqual(TEXT("no destination and no marker is fresh v7"),
		MattekarPlayerSettingsMigration::Classify(FreshProbe),
		EMattekarProfileLoadAction::FreshV7);

	for (int32 Version = 1; Version <= 4; ++Version)
	{
		const FString Existing = FString::Printf(TEXT(
			"[/Script/AcBridge.MattekarPlayerSettings]\n"
			"SettingsSchemaVersion=%d\n"), Version);
		TestEqual(TEXT("readable pre-v5 schemas migrate to Classic"),
			ClassifyContents(Existing),
			EMattekarProfileLoadAction::MigratePreV5);
	}
	TestEqual(TEXT("an existing missing-schema profile migrates to Classic"),
		ClassifyContents(TEXT(
			"[/Script/AcBridge.MattekarPlayerSettings]\nWeatherQuality=Ultra\n")),
		EMattekarProfileLoadAction::MigratePreV5);
	TestEqual(TEXT("a readable file with only another section migrates to Classic"),
		ClassifyContents(TEXT("[Mattekar.HudLayout]\nV2.Map.Anchor=X=0 Y=0\n")),
		EMattekarProfileLoadAction::MigratePreV5);
	TestEqual(TEXT("an unreadable existing profile recovers Classic"),
		MattekarPlayerSettingsMigration::Classify(
			MattekarPlayerSettingsMigration::ProbeUserLayerContents(
				true, false, FStringView())),
		EMattekarProfileLoadAction::RecoverClassic);
	TestEqual(TEXT("a corrupt existing profile recovers Classic"),
		ClassifyContents(TEXT("not an ini file")),
		EMattekarProfileLoadAction::RecoverClassic);
	TestEqual(TEXT("an unsupported future schema recovers Classic"),
		ClassifyContents(TEXT(
			"[/Script/AcBridge.MattekarPlayerSettings]\nSettingsSchemaVersion=8\n")),
		EMattekarProfileLoadAction::RecoverClassic);
	TestEqual(TEXT("a valid v5 profile enters additive v5-to-v7 migration"),
		ClassifyContents(ValidV5Profile),
		EMattekarProfileLoadAction::MigrateV5ToV7);
	TestEqual(TEXT("a valid v6 profile migrates while preserving requested children and qualities"),
		ClassifyContents(ValidV6Profile),
		EMattekarProfileLoadAction::MigrateV6ToV7);
	TestEqual(TEXT("a valid v7 profile preserves Surface Detail off"),
		ClassifyContents(ValidV7Profile),
		EMattekarProfileLoadAction::PreserveV7);
	TestEqual(TEXT("a v5 profile missing its closed origin marker recovers Classic"),
		ClassifyContents(TEXT(
			"[/Script/AcBridge.MattekarPlayerSettings]\nSettingsSchemaVersion=5\n")),
		EMattekarProfileLoadAction::RecoverClassic);
	const EAcBiomeDressingQuality ExpectedBiome[] = {
		EAcBiomeDressingQuality::Low, EAcBiomeDressingQuality::Medium,
		EAcBiomeDressingQuality::High, EAcBiomeDressingQuality::Ultra};
	const EAcWaterQuality ExpectedWater[] = {
		EAcWaterQuality::Low, EAcWaterQuality::Medium,
		EAcWaterQuality::High, EAcWaterQuality::Ultra};
	for (int32 Overall = 0; Overall <= 3; ++Overall)
	{
		const FMattekarV7UserLayer Derived =
			MattekarPlayerSettingsMigration::MigrateV5QualitiesForProof(
				TEXT("[/Script/AcBridge.MattekarPlayerSettings]\n"), Overall);
		TestEqual(TEXT("named Overall derives biome quality without selecting Off"),
			Derived.BiomeDressingQuality, ExpectedBiome[Overall]);
		TestEqual(TEXT("named Overall derives water quality"),
			Derived.WaterQuality, ExpectedWater[Overall]);
	}
	const FMattekarV7UserLayer CustomDerived =
		MattekarPlayerSettingsMigration::MigrateV5QualitiesForProof(
			TEXT("[/Script/AcBridge.MattekarPlayerSettings]\n"), -1);
	TestEqual(TEXT("custom Overall falls back to biome High"),
		CustomDerived.BiomeDressingQuality, EAcBiomeDressingQuality::High);
	TestEqual(TEXT("custom Overall falls back to water High"),
		CustomDerived.WaterQuality, EAcWaterQuality::High);
	const FMattekarV7UserLayer ExplicitDerived =
		MattekarPlayerSettingsMigration::MigrateV5QualitiesForProof(TEXT(
			"[/Script/AcBridge.MattekarPlayerSettings]\n"
			"BiomeDressingQuality=Off\nWaterQuality=Broken\n"), 3);
	TestEqual(TEXT("explicit biome Off survives v5-to-v6 migration"),
		ExplicitDerived.BiomeDressingQuality, EAcBiomeDressingQuality::Off);
	TestEqual(TEXT("invalid water quality repairs to High"),
		ExplicitDerived.WaterQuality, EAcWaterQuality::High);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarPresentationUserLayerRoundTripTest,
	"Mattekar.Presentation.Settings.UserLayerRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarPresentationUserLayerRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Filename = FPaths::CreateTempFilename(
		FPlatformProcess::UserTempDir(), TEXT("MattekarP1AV4"), TEXT(".ini"));
	const FString FreshFilename = FPaths::CreateTempFilename(
		FPlatformProcess::UserTempDir(), TEXT("MattekarP1AFresh"), TEXT(".ini"));
	IFileManager::Get().Delete(*Filename);
	IFileManager::Get().Delete(*FreshFilename);

	const FString V4Profile = TEXT(R"INI(
[/Script/AcBridge.MattekarPlayerSettings]
SettingsSchemaVersion=4
WeatherQuality=Ultra
bReduceLightningFlashes=True
UiScale=1.250000
bHudLayoutLocked=False
TextScale=1.500000
CursorSizePercent=200
bHighContrastUi=True
MattekarEffectsVolume=0.110000
WorldVolume=0.220000
AmbienceVolume=0.330000
WeatherVolume=0.440000
InterfaceVolume=0.550000
MusicVolume=0.660000
AudioFidelity=Faithful
bMonoDownmix=True
bReducedDynamics=True
LookHorizontalSensitivity=2.250000
LookVerticalSensitivity=2.500000
bInvertVerticalLook=True

[Mattekar.HudLayout]
V2.Map.Anchor=X=0.25 Y=0.75
)INI");
	TestTrue(TEXT("v4 fixture writes to a temporary user layer"),
		FFileHelper::SaveStringToFile(V4Profile, *Filename));
	TestEqual(TEXT("the real file probe classifies v4 for migration"),
		MattekarPlayerSettingsMigration::Classify(
			MattekarPlayerSettingsMigration::ProbeUserLayer(Filename)),
		EMattekarProfileLoadAction::MigratePreV5);

	FMattekarV7UserLayer MigratedValues;
	MigratedValues.Renditions = FMattekarRenditionSelection::Uniform(
		EMattekarRendition::Classic);
	MigratedValues.Renditions.Characters = EMattekarRendition::Remastered;
	MigratedValues.bReduceEnvironmentalMotion = true;
	MigratedValues.Origin = EMattekarProfileOriginV1::MigratedPreV5;
	MigratedValues.BiomeDressingQuality = EAcBiomeDressingQuality::Off;
	MigratedValues.WaterQuality = EAcWaterQuality::Ultra;
	MigratedValues.bSurfaceDetailEnabled = false;
	FString PersistError;
	TestTrue(TEXT("v7 user-layer writer succeeds"),
		MattekarPlayerSettingsMigration::PersistUserLayer(
			Filename, MigratedValues, PersistError));
	TestTrue(TEXT("v7 user-layer writer reports no error"), PersistError.IsEmpty());
	TestEqual(TEXT("persisted mixed v7 profile reloads without migration"),
		MattekarPlayerSettingsMigration::Classify(
			MattekarPlayerSettingsMigration::ProbeUserLayer(Filename)),
		EMattekarProfileLoadAction::PreserveV7);
	FMattekarV7UserLayer ReloadedValues;
	TestTrue(TEXT("persisted v7 layer can restore a missing runtime snapshot"),
		MattekarPlayerSettingsMigration::ReadUserLayer(Filename, ReloadedValues));
	TestEqual(TEXT("restored snapshot preserves the mixed child"),
		ReloadedValues.Renditions.Characters, EMattekarRendition::Remastered);
	TestEqual(TEXT("restored snapshot preserves explicit biome Off"),
		ReloadedValues.BiomeDressingQuality, EAcBiomeDressingQuality::Off);
	TestEqual(TEXT("restored snapshot preserves water Ultra"),
		ReloadedValues.WaterQuality, EAcWaterQuality::Ultra);
	TestFalse(TEXT("restored snapshot preserves Surface Detail off"),
		ReloadedValues.bSurfaceDetailEnabled);

	FString FirstWrite;
	TestTrue(TEXT("first v7 user layer can be read"),
		FFileHelper::LoadFileToString(FirstWrite, *Filename));
	TestTrue(TEXT("repeat v7 persistence succeeds"),
		MattekarPlayerSettingsMigration::PersistUserLayer(
			Filename, MigratedValues, PersistError));
	FString SecondWrite;
	TestTrue(TEXT("second v7 user layer can be read"),
		FFileHelper::LoadFileToString(SecondWrite, *Filename));
	TestEqual(TEXT("repeat v7 persistence is byte-idempotent"), SecondWrite, FirstWrite);

	FString InvalidQualityV7 = SecondWrite;
	TestTrue(TEXT("v7 repair fixture replaces explicit biome Off"),
		InvalidQualityV7.ReplaceInline(
			TEXT("BiomeDressingQuality=Off"), TEXT("BiomeDressingQuality=Broken")) == 1);
	TestTrue(TEXT("v7 repair fixture replaces water Ultra"),
		InvalidQualityV7.ReplaceInline(
			TEXT("WaterQuality=Ultra"), TEXT("WaterQuality=Garbage")) == 1);
	TestTrue(TEXT("invalid-quality v7 fixture writes"),
		FFileHelper::SaveStringToFile(InvalidQualityV7, *Filename));
	const FMattekarProfileProbe InvalidQualityProbe =
		MattekarPlayerSettingsMigration::ProbeUserLayer(Filename);
	TestEqual(TEXT("invalid v7 quality fields remain a field-local preserve action"),
		MattekarPlayerSettingsMigration::Classify(InvalidQualityProbe),
		EMattekarProfileLoadAction::PreserveV7);
	TestTrue(TEXT("probe reports biome quality repair"),
		InvalidQualityProbe.bV6BiomeQualityRepaired);
	TestTrue(TEXT("probe reports water quality repair"),
		InvalidQualityProbe.bV6WaterQualityRepaired);
	FMattekarV7UserLayer RepairedValues;
	TestTrue(TEXT("invalid v7 quality fields read with field-local repair"),
		MattekarPlayerSettingsMigration::ReadUserLayer(Filename, RepairedValues));
	TestEqual(TEXT("quality repair preserves the valid mixed rendition child"),
		RepairedValues.Renditions.Characters, EMattekarRendition::Remastered);
	TestTrue(TEXT("quality repair preserves the valid reduced-motion field"),
		RepairedValues.bReduceEnvironmentalMotion);
	TestEqual(TEXT("invalid biome quality repairs to High"),
		RepairedValues.BiomeDressingQuality, EAcBiomeDressingQuality::High);
	TestEqual(TEXT("invalid water quality repairs to High"),
		RepairedValues.WaterQuality, EAcWaterQuality::High);

	FString MissingBiomeQualityV6 = ValidV6Profile;
	TestTrue(TEXT("missing-quality v6 fixture removes only biome quality"),
		MissingBiomeQualityV6.ReplaceInline(
			TEXT("BiomeDressingQuality=Off\n"), TEXT("")) == 1);
	TestTrue(TEXT("missing-quality v6 fixture writes"),
		FFileHelper::SaveStringToFile(MissingBiomeQualityV6, *Filename));
	const FMattekarProfileProbe MissingQualityProbe =
		MattekarPlayerSettingsMigration::ProbeUserLayer(Filename);
	TestEqual(TEXT("missing v6 quality remains a field-local migration action"),
		MattekarPlayerSettingsMigration::Classify(MissingQualityProbe),
		EMattekarProfileLoadAction::MigrateV6ToV7);
	TestTrue(TEXT("probe reports missing biome quality repair"),
		MissingQualityProbe.bV6BiomeQualityRepaired);
	TestFalse(TEXT("probe preserves the present valid water quality"),
		MissingQualityProbe.bV6WaterQualityRepaired);
	FMattekarV7UserLayer MissingQualityValues;
	TestTrue(TEXT("missing v6 biome quality reads with field-local repair"),
		MattekarPlayerSettingsMigration::ReadUserLayer(Filename, MissingQualityValues));
	TestEqual(TEXT("missing quality repair preserves a valid rendition child"),
		MissingQualityValues.Renditions.Characters, EMattekarRendition::Restored);
	TestEqual(TEXT("missing biome quality repairs to High"),
		MissingQualityValues.BiomeDressingQuality, EAcBiomeDressingQuality::High);
	TestEqual(TEXT("present water quality survives missing biome repair"),
		MissingQualityValues.WaterQuality, EAcWaterQuality::Ultra);
	TestTrue(TEXT("v6 migration defaults Surface Detail on"),
		MissingQualityValues.bSurfaceDetailEnabled);

	FConfigFile Reloaded;
	Reloaded.ProcessInputFileContents(SecondWrite, Filename);
	const TPair<const TCHAR*, const TCHAR*> PreservedV4Values[] = {
		{TEXT("WeatherQuality"), TEXT("Ultra")},
		{TEXT("bReduceLightningFlashes"), TEXT("True")},
		{TEXT("UiScale"), TEXT("1.250000")},
		{TEXT("bHudLayoutLocked"), TEXT("False")},
		{TEXT("TextScale"), TEXT("1.500000")},
		{TEXT("CursorSizePercent"), TEXT("200")},
		{TEXT("bHighContrastUi"), TEXT("True")},
		{TEXT("MattekarEffectsVolume"), TEXT("0.110000")},
		{TEXT("WorldVolume"), TEXT("0.220000")},
		{TEXT("AmbienceVolume"), TEXT("0.330000")},
		{TEXT("WeatherVolume"), TEXT("0.440000")},
		{TEXT("InterfaceVolume"), TEXT("0.550000")},
		{TEXT("MusicVolume"), TEXT("0.660000")},
		{TEXT("AudioFidelity"), TEXT("Faithful")},
		{TEXT("bMonoDownmix"), TEXT("True")},
		{TEXT("bReducedDynamics"), TEXT("True")},
		{TEXT("LookHorizontalSensitivity"), TEXT("2.250000")},
		{TEXT("LookVerticalSensitivity"), TEXT("2.500000")},
		{TEXT("bInvertVerticalLook"), TEXT("True")}};
	for (const TPair<const TCHAR*, const TCHAR*>& Expected : PreservedV4Values)
	{
		FString Actual;
		TestTrue(TEXT("v4 value remains present"), Reloaded.GetString(
			TEXT("/Script/AcBridge.MattekarPlayerSettings"), Expected.Key, Actual));
		TestEqual(TEXT("v4 value survives byte-for-meaning"), Actual,
			FString(Expected.Value));
	}
	FString PreservedHudAnchor;
	TestTrue(TEXT("unrelated HUD section survives v7 persistence"), Reloaded.GetString(
		TEXT("Mattekar.HudLayout"), TEXT("V2.Map.Anchor"), PreservedHudAnchor));
	TestEqual(TEXT("unrelated HUD value is unchanged"), PreservedHudAnchor,
		FString(TEXT("X=0.25 Y=0.75")));

	const FString GeneratedDefault = TEXT(R"INI(
[/Script/AcBridge.MattekarPlayerSettings]
  SettingsSchemaVersion=7
WorldArtRendition=Restored
CharactersRendition=Restored
AnimationRendition=Restored
EffectsRendition=Restored
InterfaceArtRendition=Restored
AudioSourcesRendition=Restored
EnvironmentRendition=Restored
WaterRendition=Restored
  bReduceEnvironmentalMotion=False
  BiomeDressingQuality=High
  WaterQuality=High
  bSurfaceDetailEnabled=True
)INI");
	const FMattekarProfileProbe CapturedFreshProbe =
		MattekarPlayerSettingsMigration::ProbeUserLayer(FreshFilename);
	TestEqual(TEXT("freshness is captured before generated Default exists"),
		MattekarPlayerSettingsMigration::Classify(CapturedFreshProbe),
		EMattekarProfileLoadAction::FreshV7);
	TestTrue(TEXT("generated Default destination writes"),
		FFileHelper::SaveStringToFile(GeneratedDefault, *FreshFilename));
	FMattekarV7UserLayer FreshValues;
	FreshValues.Renditions = FMattekarRenditionSelection::Uniform(
		EMattekarRendition::Restored);
	FreshValues.Origin = EMattekarProfileOriginV1::FreshV5;
	TestTrue(TEXT("fresh v7 user layer persists after Default generation"),
		MattekarPlayerSettingsMigration::PersistUserLayer(
			FreshFilename, FreshValues, PersistError));
	TestEqual(TEXT("generated destination remains a valid fresh v7 profile"),
		MattekarPlayerSettingsMigration::Classify(
			MattekarPlayerSettingsMigration::ProbeUserLayer(FreshFilename)),
		EMattekarProfileLoadAction::PreserveV7);

	FConfigFile SimulatedComparisonSource;
	SimulatedComparisonSource.ProcessInputFileContents(
		GeneratedDefault, TEXT("DefaultMattekarUser.ini"));
	FConfigFile SimulatedCache;
	SimulatedCache.ProcessInputFileContents(
		GeneratedDefault, TEXT("MattekarUser.ini"));
	SimulatedComparisonSource.SetString(
		TEXT("/Script/AcBridge.MattekarPlayerSettings"), TEXT("ProfileOriginV1"),
		TEXT("FreshV5"));
	TestTrue(TEXT("cached branch accepts v7 flush protection"),
		MattekarPlayerSettingsMigration::ProtectUserLayerForFlush(
			SimulatedCache, SimulatedComparisonSource, FreshValues));
	for (const TCHAR* DurableField : {
		TEXT("SettingsSchemaVersion"), TEXT("WorldArtRendition"),
		TEXT("CharactersRendition"), TEXT("AnimationRendition"),
		TEXT("EffectsRendition"), TEXT("InterfaceArtRendition"),
		TEXT("AudioSourcesRendition"), TEXT("EnvironmentRendition"),
		TEXT("WaterRendition"), TEXT("bReduceEnvironmentalMotion"),
		TEXT("ProfileOriginV1"), TEXT("BiomeDressingQuality"), TEXT("WaterQuality"),
		TEXT("bSurfaceDetailEnabled")})
	{
		FString CachedValue;
		TestTrue(TEXT("branch-level flush protection keeps every v7 field explicit"),
			SimulatedCache.GetString(TEXT("/Script/AcBridge.MattekarPlayerSettings"),
				DurableField, CachedValue));
		FString DefaultValue;
		TestFalse(TEXT("branch flush comparison cannot prune a durable v7 field"),
			SimulatedComparisonSource.GetString(
				TEXT("/Script/AcBridge.MattekarPlayerSettings"),
				DurableField, DefaultValue));
	}

	IFileManager::Get().Delete(*Filename);
	IFileManager::Get().Delete(*FreshFilename);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarPresentationAdditiveMigrationTest,
	"Mattekar.Presentation.Settings.AdditiveMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarPresentationAdditiveMigrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->SetWeatherQuality(EAcWeatherQuality::Ultra);
	Settings->SetSurfaceDetailEnabled(false);
	Settings->SetBiomeDressingQuality(EAcBiomeDressingQuality::Off);
	Settings->SetWaterQuality(EAcWaterQuality::Ultra);
	Settings->SetReduceLightningFlashes(true);
	Settings->SetUiScale(1.25f);
	Settings->SetHudLayoutLocked(false);
	Settings->SetTextScale(1.5f);
	Settings->SetCursorSizePercent(200);
	Settings->SetHighContrastUi(true);
	Settings->SetMattekarEffectsVolume(0.11f);
	Settings->SetWorldVolume(0.22f);
	Settings->SetAmbienceVolume(0.33f);
	Settings->SetWeatherVolume(0.44f);
	Settings->SetInterfaceVolume(0.55f);
	Settings->SetMusicVolume(0.66f);
	Settings->SetAudioFidelity(EAcAudioFidelity::Faithful);
	Settings->SetHeadphones3D(true);
	Settings->SetMonoDownmix(true);
	Settings->SetReducedDynamics(true);
	Settings->SetNormalizeEffects(false);
	Settings->SetLookHorizontalSensitivity(2.25f);
	Settings->SetLookVerticalSensitivity(2.5f);
	Settings->SetInvertVerticalLook(true);

	TestTrue(TEXT("Classic migration batch is accepted"),
		Settings->ApplyNamedPresentationProfile(
			EMattekarPresentationProfile::Classic));
	TestEqual(TEXT("weather survives"), Settings->GetWeatherQuality(), EAcWeatherQuality::Ultra);
	TestFalse(TEXT("Surface Detail survives"), Settings->GetSurfaceDetailEnabled());
	TestEqual(TEXT("biome quality survives"), Settings->GetBiomeDressingQuality(),
		EAcBiomeDressingQuality::Off);
	TestEqual(TEXT("water quality survives"), Settings->GetWaterQuality(), EAcWaterQuality::Ultra);
	TestTrue(TEXT("lightning accessibility survives"), Settings->GetReduceLightningFlashes());
	TestEqual(TEXT("UI scale survives"), Settings->GetUiScale(), 1.25f);
	TestFalse(TEXT("HUD lock survives"), Settings->GetHudLayoutLocked());
	TestEqual(TEXT("text scale survives"), Settings->GetTextScale(), 1.5f);
	TestEqual(TEXT("cursor size survives"), Settings->GetCursorSizePercent(), 200);
	TestTrue(TEXT("contrast survives"), Settings->GetHighContrastUi());
	TestEqual(TEXT("effects volume survives"), Settings->GetMattekarEffectsVolume(), 0.11f);
	TestEqual(TEXT("world volume survives"), Settings->GetWorldVolume(), 0.22f);
	TestEqual(TEXT("ambience volume survives"), Settings->GetAmbienceVolume(), 0.33f);
	TestEqual(TEXT("weather volume survives"), Settings->GetWeatherVolume(), 0.44f);
	TestEqual(TEXT("interface volume survives"), Settings->GetInterfaceVolume(), 0.55f);
	TestEqual(TEXT("music volume survives"), Settings->GetMusicVolume(), 0.66f);
	TestEqual(TEXT("audio fidelity survives"), Settings->GetAudioFidelity(), EAcAudioFidelity::Faithful);
	TestTrue(TEXT("headphones 3D survives"), Settings->GetHeadphones3D());
	TestTrue(TEXT("mono survives"), Settings->GetMonoDownmix());
	TestTrue(TEXT("reduced dynamics survives"), Settings->GetReducedDynamics());
	TestFalse(TEXT("loud-sound evening survives"), Settings->GetNormalizeEffects());
	TestEqual(TEXT("horizontal look survives"), Settings->GetLookHorizontalSensitivity(), 2.25f);
	TestEqual(TEXT("vertical look survives"), Settings->GetLookVerticalSensitivity(), 2.5f);
	TestTrue(TEXT("invert look survives"), Settings->GetInvertVerticalLook());
	TestEqual(TEXT("only rendition children become Classic"),
		Settings->GetRenditionSelection(),
		FMattekarRenditionSelection::Uniform(EMattekarRendition::Classic));
	return true;
}

#endif
