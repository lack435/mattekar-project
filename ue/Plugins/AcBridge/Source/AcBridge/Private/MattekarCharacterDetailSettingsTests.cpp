// #4534: Character Detail, an Overall Quality child persisted as CharacterDetail in MattekarUser.ini and pushed to
// UAcCharacterLodDomain on apply.
#include "AcBridgeSubsystem.h"
#include "AcCharacterLodDomain.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetTestAccess.h"
#include "MattekarPlayerSettings.h"
#include "MattekarPlayerSettingsMigration.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace
{
	const TCHAR* CharacterDetailV7Profile = TEXT(R"INI(
[/Script/AcBridge.MattekarPlayerSettings]
SettingsSchemaVersion=7
ProfileOriginV1=FreshV5
WorldArtRendition=Remastered
CharactersRendition=Remastered
AnimationRendition=Remastered
EffectsRendition=Remastered
InterfaceArtRendition=Remastered
AudioSourcesRendition=Remastered
EnvironmentRendition=Remastered
WaterRendition=Remastered
bReduceEnvironmentalMotion=False
BiomeDressingQuality=Medium
WaterQuality=Medium
bSurfaceDetailEnabled=True
CharacterDetail=Low
)INI");

	FMattekarProfileProbe ProbeContents(const FString& Contents)
	{
		return MattekarPlayerSettingsMigration::ProbeUserLayerContents(true, true, Contents);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarCharacterDetailPersistenceTest,
	"Mattekar.Settings.CharacterDetail.Persistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarCharacterDetailPersistenceTest::RunTest(const FString&)
{
	using MattekarPlayerSettingsCodec::ResolveLoadedCharacterDetail;
	const FString Present(CharacterDetailV7Profile);
	const FMattekarProfileProbe PresentProbe = ProbeContents(Present);
	TestEqual(TEXT("a v7 profile with the key is preserved"),
		MattekarPlayerSettingsMigration::Classify(PresentProbe), EMattekarProfileLoadAction::PreserveV7);
	TestFalse(TEXT("a valid key needs no derivation"), PresentProbe.bCharacterDetailDerived);
	TestEqual(TEXT("a valid key keeps its loaded value whatever Overall says"),
		ResolveLoadedCharacterDetail(PresentProbe, EAcCharacterDetail::Low, 3), EAcCharacterDetail::Low);

	// A profile written before the key existed: still a current profile, and it takes Overall's tier.
	FString Missing = Present;
	TestTrue(TEXT("the missing-key fixture drops only the key"),
		Missing.ReplaceInline(TEXT("CharacterDetail=Low\n"), TEXT("")) == 1);
	const FMattekarProfileProbe MissingProbe = ProbeContents(Missing);
	TestEqual(TEXT("a v7 profile without the key is still preserved"),
		MattekarPlayerSettingsMigration::Classify(MissingProbe), EMattekarProfileLoadAction::PreserveV7);
	TestTrue(TEXT("the missing key asks for derivation"), MissingProbe.bCharacterDetailDerived);
	TestFalse(TEXT("and is not reported as a water or biome repair"),
		MissingProbe.bV6WaterQualityRepaired || MissingProbe.bV6BiomeQualityRepaired);
	const EAcCharacterDetail ExpectedTier[] = {EAcCharacterDetail::Low, EAcCharacterDetail::Medium,
		EAcCharacterDetail::High, EAcCharacterDetail::Ultra};
	for (int32 Overall = 0; Overall <= 3; ++Overall)
	{
		TestEqual(FString::Printf(TEXT("a missing key takes Overall %d's tier, not the High default"), Overall),
			ResolveLoadedCharacterDetail(MissingProbe, EAcCharacterDetail::High, Overall), ExpectedTier[Overall]);
	}
	TestEqual(TEXT("a missing key under a Custom Overall is High"),
		ResolveLoadedCharacterDetail(MissingProbe, EAcCharacterDetail::Low, -1), EAcCharacterDetail::High);

	FString Invalid = Present;
	TestTrue(TEXT("the invalid fixture replaces the value"),
		Invalid.ReplaceInline(TEXT("CharacterDetail=Low"), TEXT("CharacterDetail=Garbage")) == 1);
	const FMattekarProfileProbe InvalidProbe = ProbeContents(Invalid);
	TestEqual(TEXT("an invalid value stays a field-local repair"),
		MattekarPlayerSettingsMigration::Classify(InvalidProbe), EMattekarProfileLoadAction::PreserveV7);
	TestEqual(TEXT("an invalid value repairs to Overall's tier"),
		ResolveLoadedCharacterDetail(InvalidProbe, EAcCharacterDetail::High, 1), EAcCharacterDetail::Medium);

	FString V6 = Missing;
	TestTrue(TEXT("the v6 fixture lowers the schema"),
		V6.ReplaceInline(TEXT("SettingsSchemaVersion=7"), TEXT("SettingsSchemaVersion=6")) == 1);
	const FMattekarProfileProbe V6Probe = ProbeContents(V6);
	TestEqual(TEXT("a v6 profile migrates"), MattekarPlayerSettingsMigration::Classify(V6Probe),
		EMattekarProfileLoadAction::MigrateV6ToV7);
	TestTrue(TEXT("and derives Character Detail from Overall"), V6Probe.bCharacterDetailDerived);

	// v5 profiles seed every preset child from Overall, then honour an explicit key.
	for (int32 Overall = 0; Overall <= 3; ++Overall)
	{
		TestEqual(FString::Printf(TEXT("v5 migration seeds Overall %d's tier"), Overall),
			MattekarPlayerSettingsMigration::MigrateV5QualitiesForProof(
				TEXT("[/Script/AcBridge.MattekarPlayerSettings]\n"), Overall).CharacterDetail,
			ExpectedTier[Overall]);
	}
	TestEqual(TEXT("v5 migration keeps an explicit value"),
		MattekarPlayerSettingsMigration::MigrateV5QualitiesForProof(
			TEXT("[/Script/AcBridge.MattekarPlayerSettings]\nCharacterDetail=Ultra\n"), 0).CharacterDetail,
		EAcCharacterDetail::Ultra);
	TestEqual(TEXT("v5 migration repairs an invalid value to Overall's tier"),
		MattekarPlayerSettingsMigration::MigrateV5QualitiesForProof(
			TEXT("[/Script/AcBridge.MattekarPlayerSettings]\nCharacterDetail=Broken\n"), 1).CharacterDetail,
		EAcCharacterDetail::Medium);

	// The durable writer always writes the key, so a written profile never reads as missing.
	const FString Filename = FPaths::CreateTempFilename(
		FPlatformProcess::UserTempDir(), TEXT("MattekarCharacterDetail"), TEXT(".ini"));
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Filename); };
	if (!TestTrue(TEXT("the fixture writes"), FFileHelper::SaveStringToFile(Missing, *Filename)))
	{
		return false;
	}
	FMattekarV7UserLayer Values;
	TestTrue(TEXT("the fixture reads"), MattekarPlayerSettingsMigration::ReadUserLayer(Filename, Values));
	for (const EAcCharacterDetail Detail : ExpectedTier)
	{
		Values.CharacterDetail = Detail;
		FString Error;
		TestTrue(TEXT("the durable layer persists"),
			MattekarPlayerSettingsMigration::PersistUserLayer(Filename, Values, Error));
		FMattekarV7UserLayer Reloaded;
		TestTrue(TEXT("and reloads"), MattekarPlayerSettingsMigration::ReadUserLayer(Filename, Reloaded));
		TestEqual(TEXT("Character Detail round-trips"), Reloaded.CharacterDetail, Detail);
		TestFalse(TEXT("and is present, not derived"),
			MattekarPlayerSettingsMigration::ProbeUserLayer(Filename).bCharacterDetailDerived);
	}

	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->SetCharacterDetail(static_cast<EAcCharacterDetail>(9));
	Settings->ValidateValues();
	TestEqual(TEXT("an out-of-range value validates to High"), Settings->GetCharacterDetail(), EAcCharacterDetail::High);
	Settings->SetCharacterDetail(EAcCharacterDetail::Low);
	Settings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("Reset to defaults is High"), Settings->GetCharacterDetail(), EAcCharacterDetail::High);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarCharacterDetailPresetTest,
	"Mattekar.Settings.CharacterDetail.OverallPreset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarCharacterDetailPresetTest::RunTest(const FString&)
{
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues());
	for (int32 Tier = 0; Tier <= 3; ++Tier)
	{
		Model->SetDraftOverallPreset(Tier);
		TestEqual(FString::Printf(TEXT("Overall %d sets its Character Detail tier"), Tier),
			static_cast<int32>(Model->GetDraft().CharacterDetail), Tier);
		TestEqual(FString::Printf(TEXT("Overall %d reads back"), Tier), Model->GetDraftOverallPreset(), Tier);
	}
	Model->SetDraftOverallPreset(1);
	Model->EditDraft().CharacterDetail = EAcCharacterDetail::Ultra;
	Model->RefreshDirty();
	TestEqual(TEXT("a Character Detail off the tier reports Custom"), Model->GetDraftOverallPreset(), -1);

	Model->SetDraftOverallPreset(2);
	Model->SetCommitted(Model->GetDraft());
	Model->SetEngineCommitted(Model->GetDraftEngine());
	TestFalse(TEXT("a committed draft is clean"), Model->IsDirty());
	Model->EditDraft().CharacterDetail = EAcCharacterDetail::Low;
	Model->RefreshDirty();
	TestTrue(TEXT("a Character Detail change dirties the draft"), Model->IsDirty());
	FMattekarLocalSettingsValues Broken = Model->GetDraft();
	Broken.CharacterDetail = static_cast<EAcCharacterDetail>(7);
	Broken.Validate();
	TestEqual(TEXT("an unknown value validates to High"), Broken.CharacterDetail, EAcCharacterDetail::High);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarCharacterDetailApplyTest,
	"Mattekar.Settings.CharacterDetail.ApplyReachesCharacterLod",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarCharacterDetailApplyTest::RunTest(const FString&)
{
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const EAcCharacterDetail Original = Settings->GetCharacterDetail();
	ON_SCOPE_EXIT { Settings->SetCharacterDetail(Original); };

	Settings->SetCharacterDetail(EAcCharacterDetail::Medium);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcCharacterLodDomain* CharacterLod = Bridge ? Bridge->GetDomain<UAcCharacterLodDomain>() : nullptr;
	if (!TestNotNull(TEXT("a game world has the character LOD domain"), CharacterLod))
	{
		return false;
	}
	TestEqual(TEXT("the domain starts on the committed Character Detail"),
		CharacterLod->GetCharacterDetail(), EAcCharacterDetail::Medium);

	Settings->SetCharacterDetail(EAcCharacterDetail::Ultra);
	FAcSettingsWidgetTestAccess::ApplyBridgeValues(*Bridge);
	TestEqual(TEXT("an apply pushes the new tier to the domain"),
		CharacterLod->GetCharacterDetail(), EAcCharacterDetail::Ultra);
	return true;
}

#endif
