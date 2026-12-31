#include "AcSeasonDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcSeasonAssets.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidget.h"
#include "AcSettingsWidgetTestAccess.h"
#include "MattekarPlayerSettings.h"
#include "MattekarPlayerSettingsMigration.h"
#include "MattekarSeasonChoice.h"
#include "MattekarSettingsSubsystem.h"
#include "Util/AcConsoleVariableOverride.h"
#include "Util/AcSeasonTerrainCover.h"

#include "Blueprint/WidgetTree.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// ADR 0062 / #7911: the seasons foundation -- the test-channel switch, the season resolver, the winter cover
// table and the persisted Winter setting.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonAvailabilityTest,
	"Mattekar.Seasons.Availability.TestBetaAndEditor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonAvailabilityTest::RunTest(const FString&)
{
	IConsoleManager& Console = IConsoleManager::Get();
	const TCHAR* const FreshName = TEXT("Mattekar.Test.SeasonsAvailable.Fresh");
	const TCHAR* const PlayerName = TEXT("Mattekar.Test.SeasonsAvailable.Player");
	ON_SCOPE_EXIT
	{
		Console.UnregisterConsoleObject(FreshName, false);
		Console.UnregisterConsoleObject(PlayerName, false);
	};

	struct FCase
	{
		const TCHAR* Channel;
		bool bIsEditor;
		bool bExpectedOn;
	};
	const FCase Cases[] = {
		{TEXT("test"), false, true},
		{TEXT("beta"), false, true},
		{TEXT("Beta"), false, false},
		{TEXT("stable"), false, false},
		{TEXT(""), false, false},
		{TEXT("Test"), false, false},
		{TEXT("stable"), true, true},
		{TEXT(""), true, true},
	};
	for (const FCase& Case : Cases)
	{
		const FString What = FString::Printf(TEXT("channel '%s' editor=%d"), Case.Channel, Case.bIsEditor ? 1 : 0);
		IConsoleVariable* Fresh = Console.RegisterConsoleVariable(FreshName, 0, TEXT("test only"), ECVF_Default);
		if (!TestNotNull(TEXT("registered"), Fresh))
		{
			return false;
		}
		TestEqual(What + TEXT(": the default applied"),
			AcSeason::ApplyAvailabilityDefault(*Fresh, Case.Channel, Case.bIsEditor), Case.bExpectedOn);
		TestEqual(What + TEXT(": the switch"), Fresh->GetInt() != 0, Case.bExpectedOn);
		Console.UnregisterConsoleObject(FreshName, false);

		// The player's own setting wins both ways: read before the default, and read after it.
		for (const int32 PlayerValue : {0, 1})
		{
			IConsoleVariable* Player =
				Console.RegisterConsoleVariable(PlayerName, 0, TEXT("test only"), ECVF_Default);
			Player->Set(*FString::FromInt(PlayerValue), ECVF_SetBySystemSettingsIni);
			TestFalse(What + TEXT(": not applied over the player's setting"),
				AcSeason::ApplyAvailabilityDefault(*Player, Case.Channel, Case.bIsEditor));
			TestEqual(What + TEXT(": the player's value kept"), Player->GetInt(), PlayerValue);
			Console.UnregisterConsoleObject(PlayerName, false);
		}
		IConsoleVariable* Later = Console.RegisterConsoleVariable(FreshName, 0, TEXT("test only"), ECVF_Default);
		AcSeason::ApplyAvailabilityDefault(*Later, Case.Channel, Case.bIsEditor);
		Later->Set(TEXT("0"), ECVF_SetByConsole);
		TestEqual(What + TEXT(": a console set after the default wins"), Later->GetInt(), 0);
		Console.UnregisterConsoleObject(FreshName, false);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonResolveTest,
	"Mattekar.Seasons.Resolve.EffectiveSeason",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonResolveTest::RunTest(const FString&)
{
	FAcSeasonInputs Island;
	Island.bAvailable = true;
	Island.bRemasteredWorldArt = true;
	Island.bTropicalIsland = true;
	Island.Setting = EAcSeason::Winter;
	TestEqual(TEXT("tropical island suppresses the chosen season"), AcSeason::Resolve(Island), EAcSeason::Default);
	Island.ForceSpring = 1;
	TestEqual(TEXT("island stays green under overrides"), AcSeason::Resolve(Island), EAcSeason::Default);
	Island.bTropicalIsland = false;
	TestEqual(TEXT("leaving restores the request"), AcSeason::Resolve(Island), EAcSeason::Spring);

	for (int32 Bits = 0; Bits < 16; ++Bits)
	{
		FAcSeasonInputs Inputs;
		Inputs.Setting = (Bits & 1) != 0 ? EAcSeason::Winter : EAcSeason::Default;
		Inputs.bAvailable = (Bits & 2) != 0;
		Inputs.bOriginalView = (Bits & 4) != 0;
		Inputs.bRemasteredWorldArt = (Bits & 8) != 0;
		const FString What = FString::Printf(TEXT("setting=%d available=%d ov=%d remastered=%d"),
			Inputs.Setting == EAcSeason::Winter ? 1 : 0, Inputs.bAvailable ? 1 : 0, Inputs.bOriginalView ? 1 : 0,
			Inputs.bRemasteredWorldArt ? 1 : 0);

		Inputs.ForceWinter = -1;
		const bool bAuthoredWinter = Inputs.Setting == EAcSeason::Winter && Inputs.bAvailable && !Inputs.bOriginalView &&
			Inputs.bRemasteredWorldArt;
		TestEqual(What + TEXT(": authored"), AcSeason::Resolve(Inputs),
			bAuthoredWinter ? EAcSeason::Winter : EAcSeason::Default);

		Inputs.ForceWinter = 1;
		TestEqual(What + TEXT(": forced on still honours Original View and the switch"), AcSeason::Resolve(Inputs),
			!Inputs.bOriginalView && Inputs.bAvailable ? EAcSeason::Winter : EAcSeason::Default);

		Inputs.ForceWinter = 0;
		TestEqual(What + TEXT(": forced off"), AcSeason::Resolve(Inputs), EAcSeason::Default);

		const EAcSeason Offered = !Inputs.bOriginalView && Inputs.bAvailable ? EAcSeason::Spring : EAcSeason::Default;
		Inputs.ForceSpring = 1;
		TestEqual(What + TEXT(": forced Spring honours Original View and the switch"), AcSeason::Resolve(Inputs),
			Offered);
		Inputs.ForceWinter = 1;
		TestEqual(What + TEXT(": forced Spring takes precedence over forced Winter"), AcSeason::Resolve(Inputs),
			Offered);
		Inputs.ForceAutumn = 1;
		TestEqual(What + TEXT(": forced Autumn honours Original View and the switch"),
			AcSeason::Resolve(Inputs), Inputs.bAvailable && !Inputs.bOriginalView ? EAcSeason::Autumn : EAcSeason::Default);
		Inputs.ForceAutumn = -1;
		Inputs.ForceWinter = -1;
		Inputs.ForceSpring = 0;
		TestEqual(What + TEXT(": ForceSpring 0 forces Default"), AcSeason::Resolve(Inputs), EAcSeason::Default);
		Inputs.ForceSpring = -1;
		Inputs.Setting = EAcSeason::Spring;
		TestEqual(What + TEXT(": a Spring setting resolves like Winter's"), AcSeason::Resolve(Inputs),
			Inputs.bAvailable && !Inputs.bOriginalView && Inputs.bRemasteredWorldArt ? EAcSeason::Spring
				: EAcSeason::Default);
		Inputs.Setting = EAcSeason::Autumn;
		TestEqual(What + TEXT(": an Autumn setting resolves like Winter's"), AcSeason::Resolve(Inputs),
			Inputs.bAvailable && !Inputs.bOriginalView && Inputs.bRemasteredWorldArt ? EAcSeason::Autumn
				: EAcSeason::Default);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonPreloadGateTest,
	"Mattekar.Seasons.Resolve.PreloadGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonPreloadGateTest::RunTest(const FString&)
{
	FAcSeasonInputs Inputs;
	Inputs.bRemasteredWorldArt = true;
	TestFalse(TEXT("seasons not offered: nothing preloads"), AcSeason::ShouldPreloadAssets(Inputs));
	Inputs.bAvailable = true;
	TestTrue(TEXT("offered on a Remastered world: seasons can be picked, so assets preload even while Default"),
		AcSeason::ShouldPreloadAssets(Inputs));
	Inputs.bOriginalView = true;
	TestTrue(TEXT("Original View is not gated: leaving it brings the chosen season back"),
		AcSeason::ShouldPreloadAssets(Inputs));
	Inputs.bRemasteredWorldArt = false;
	TestFalse(TEXT("retail world art never shows seasons"), AcSeason::ShouldPreloadAssets(Inputs));
	Inputs.ForceWinter = 1;
	TestTrue(TEXT("forced Winter preloads on any world art"), AcSeason::ShouldPreloadAssets(Inputs));
	Inputs.ForceWinter = -1;
	Inputs.ForceAutumn = 1;
	TestTrue(TEXT("forced Autumn preloads on any world art"), AcSeason::ShouldPreloadAssets(Inputs));
	Inputs.bAvailable = false;
	TestFalse(TEXT("the availability switch wins over the force"), AcSeason::ShouldPreloadAssets(Inputs));
	TestTrue(TEXT("seasonal preload includes the Autumn leaf material"),
		AcSeasonAssets::PreloadPaths().Contains(FSoftObjectPath(AcSeasonAssets::AutumnLeaves)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonTerrainCoverTest,
	"Mattekar.Seasons.TerrainCover.WinterTable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonTerrainCoverTest::RunTest(const FString&)
{
	const TSet<int32> Full = {1, 3, 9, 14, 21};
	const TSet<int32> Partial = {4, 5, 7, 8, 13};
	const TSet<int32> BareRockAndClay = {0, 24}; // #8575
	for (int32 Type = 0; Type < AcSeasonTerrainCover::TerrainTypeCount; ++Type)
	{
		const float Expected = Full.Contains(Type) ? 1.0f : Partial.Contains(Type) ? 0.5f :
			BareRockAndClay.Contains(Type) ? 0.4f : 0.0f;
		TestEqual(FString::Printf(TEXT("winter cover of terrain type %d"), Type),
			AcSeasonTerrainCover::Winter(static_cast<uint8>(Type)), Expected);
	}
	for (const int32 SnowOrIce : {2, 15, 27})
	{
		TestEqual(FString::Printf(TEXT("existing snow/ice type %d takes no added cover"), SnowOrIce),
			AcSeasonTerrainCover::Winter(static_cast<uint8>(SnowOrIce)), 0.0f);
	}
	TestEqual(TEXT("a type past the Region's 32 takes none"), AcSeasonTerrainCover::Winter(32), 0.0f);
	TestEqual(TEXT("nor does 255"), AcSeasonTerrainCover::Winter(255), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonDomainPublishTest,
	"Mattekar.Seasons.Domain.PublishesChanges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonDomainPublishTest::RunTest(const FString&)
{
	UAcSeasonDomain* Domain = NewObject<UAcSeasonDomain>();
	int32 Broadcasts = 0;
	EAcSeason Broadcast = EAcSeason::Default;
	Domain->OnSeasonChanged().AddLambda([&Broadcasts, &Broadcast](EAcSeason Season)
	{
		++Broadcasts;
		Broadcast = Season;
	});

	TestEqual(TEXT("starts Default"), Domain->GetEffectiveSeason(), EAcSeason::Default);
	TestEqual(TEXT("Default has no winter weight"), Domain->GetWinterWeight(), 0.0f);
	TestTrue(TEXT("Default leaves lighting alone"), Domain->GetLightingOverlay().IsIdentity());
	const FAcSeasonLightingOverlay SceneInDefault = Domain->GetCharacterSceneLighting();
	for (int32 Type = 0; Type < 256; ++Type)
	{
		if (Domain->GetTerrainCoverAffinity(static_cast<uint8>(Type)) != 0.0f)
		{
			AddError(FString::Printf(TEXT("Default gives terrain type %d cover"), Type));
		}
	}

	FAcSeasonInputs Winter;
	Winter.Setting = EAcSeason::Winter;
	Winter.bAvailable = true;
	Winter.bRemasteredWorldArt = true;
	Domain->PublishInputsForTesting(Winter);
	TestEqual(TEXT("Winter resolves"), Domain->GetEffectiveSeason(), EAcSeason::Winter);
	TestEqual(TEXT("the revision moves"), Domain->GetSeasonRevision(), 1u);
	TestEqual(TEXT("one broadcast"), Broadcasts, 1);
	TestEqual(TEXT("it names Winter"), Broadcast, EAcSeason::Winter);
	TestEqual(TEXT("full winter weight"), Domain->GetWinterWeight(), 1.0f);
	FAcConsoleVariableOverride Grade;
	if (!TestTrue(TEXT("winter lighting strength"), Grade.Apply(TEXT("ac.Seasons.Grade"), TEXT("1"))))
	{
		return false;
	}
	ON_SCOPE_EXIT { Grade.Restore(); };
	const FAcSeasonLightingOverlay Overlay = Domain->GetLightingOverlay();
	TestEqual(TEXT("winter grade is active"), Overlay.GradeStrength, 1.0f);
	TestTrue(TEXT("a character scene has Winter's light in Default too (#9476)"),
		SceneInDefault.GradeStrength == Overlay.GradeStrength && SceneInDefault.AmbientTint == Overlay.AmbientTint &&
		SceneInDefault.AmbientTintNight == Overlay.AmbientTintNight && SceneInDefault.AmbientScale == Overlay.AmbientScale &&
		SceneInDefault.AmbientScaleNight == Overlay.AmbientScaleNight);
	TestTrue(TEXT("winter bounce is cool and stronger by day"), Overlay.AmbientTint.B > Overlay.AmbientTint.R &&
		Overlay.AmbientScale > Overlay.AmbientScaleNight && Overlay.AmbientScaleNight >= 1.0f);
	TestTrue(TEXT("winter night sky-light tint lifts green over day to cancel purple night ambient"),
		Overlay.AmbientTintNight.G > Overlay.AmbientTint.G &&
		Overlay.AmbientTintNight.B >= Overlay.AmbientTintNight.G &&
		Overlay.AmbientTintNight.G > Overlay.AmbientTintNight.R);
	// Representative retail clear-night ambient (sRGB 170, 136, 189 -> purple) becomes neutral moonlit blue (#8395).
	const FLinearColor RetailNightAmbient(0.402f, 0.246f, 0.509f);
	const FLinearColor TintedNightAmbient = RetailNightAmbient * Overlay.AmbientTintNight;
	TestTrue(TEXT("winter night ambient tint balances purple retail night ambient without turning green"),
		FMath::Abs(TintedNightAmbient.R - TintedNightAmbient.G) < 0.02f &&
		TintedNightAmbient.B > TintedNightAmbient.G);
	Grade.Set(TEXT("0"));
	TestTrue(TEXT("zero strength restores the entire lighting baseline"), Domain->GetLightingOverlay().IsIdentity());
	Grade.Set(TEXT("1"));
	TestEqual(TEXT("grassland takes the table's cover"), Domain->GetTerrainCoverAffinity(1),
		AcSeasonTerrainCover::Winter(1));
	TestEqual(TEXT("packed dirt takes partial cover"), Domain->GetTerrainCoverAffinity(7), 0.5f);
	TestEqual(TEXT("sand takes none"), Domain->GetTerrainCoverAffinity(10), 0.0f);

	Winter.ForceWinter = 1;
	Domain->PublishInputsForTesting(Winter);
	TestEqual(TEXT("an input change with the same result publishes nothing"), Domain->GetSeasonRevision(), 1u);
	TestEqual(TEXT("no second broadcast"), Broadcasts, 1);

	FAcSeasonInputs OriginalView = Winter;
	OriginalView.bOriginalView = true;
	Domain->PublishInputsForTesting(OriginalView);
	TestEqual(TEXT("Original View reads Default"), Domain->GetEffectiveSeason(), EAcSeason::Default);
	TestEqual(TEXT("the revision moves again"), Domain->GetSeasonRevision(), 2u);
	TestEqual(TEXT("a second broadcast"), Broadcasts, 2);
	TestEqual(TEXT("it names Default"), Broadcast, EAcSeason::Default);
	TestEqual(TEXT("no cover in Original View"), Domain->GetTerrainCoverAffinity(1), 0.0f);
	TestTrue(TEXT("Original View clears winter lighting"), Domain->GetLightingOverlay().IsIdentity());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonEaseTest,
	"Mattekar.Seasons.Domain.EasesALiveToggle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonEaseTest::RunTest(const FString&)
{
	IConsoleVariable* EaseSeconds = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Seasons.EaseSeconds"));
	if (!TestNotNull(TEXT("ac.Seasons.EaseSeconds"), EaseSeconds))
	{
		return false;
	}
	const float SavedEaseSeconds = EaseSeconds->GetFloat();
	EaseSeconds->Set(4.0f, ECVF_SetByCode);
	ON_SCOPE_EXIT
	{
		EaseSeconds->Set(SavedEaseSeconds, ECVF_SetByCode);
	};
	FAcConsoleVariableOverride Grade;
	if (!TestTrue(TEXT("winter lighting strength"), Grade.Apply(TEXT("ac.Seasons.Grade"), TEXT("1"))))
	{
		return false;
	}
	ON_SCOPE_EXIT { Grade.Restore(); };

	UAcSeasonDomain* Domain = NewObject<UAcSeasonDomain>();
	int32 Broadcasts = 0;
	Domain->OnSeasonChanged().AddLambda([&Broadcasts](EAcSeason) { ++Broadcasts; });
	Domain->ArmEaseForTesting();
	FAcSeasonInputs Winter;
	Winter.Setting = EAcSeason::Winter;
	Winter.bAvailable = true;
	Winter.bRemasteredWorldArt = true;
	FAcSeasonInputs Off = Winter;
	Off.Setting = EAcSeason::Default;

	// The first publish brings the switch and the rendition on, which snaps; the toggle after it eases.
	Domain->PublishInputsForTesting(Off);
	TestEqual(TEXT("no broadcast while Default stays Default"), Broadcasts, 0);
	Domain->PublishInputsForTesting(Winter);
	TestEqual(TEXT("Winter's content stands up as the ease starts"), Domain->GetEffectiveSeason(), EAcSeason::Winter);
	TestEqual(TEXT("one broadcast at the start"), Broadcasts, 1);
	TestEqual(TEXT("the weight starts at 0"), Domain->GetWinterWeight(), 0.0f);
	Domain->AdvanceEaseForTesting(1.0f);
	const float Quarter = Domain->GetWinterWeight();
	Domain->AdvanceEaseForTesting(1.0f);
	const float Half = Domain->GetWinterWeight();
	TestTrue(TEXT("the weight rises through the ease"), Quarter > 0.0f && Quarter < Half && Half < 1.0f);
	TestEqual(TEXT("winter's light follows the eased weight"), Domain->GetLightingOverlay().GradeStrength, Half);
	Domain->AdvanceEaseForTesting(2.0f);
	TestEqual(TEXT("full Winter is exactly 1"), Domain->GetWinterWeight(), 1.0f);
	TestEqual(TEXT("no broadcast while easing in"), Broadcasts, 1);

	Domain->PublishInputsForTesting(Off);
	TestEqual(TEXT("toggling off targets Default"), Domain->GetTargetSeason(), EAcSeason::Default);
	TestEqual(TEXT("Winter's content stays while it fades"), Domain->GetEffectiveSeason(), EAcSeason::Winter);
	TestEqual(TEXT("its cover stays while it fades"), Domain->GetTerrainCoverAffinity(1), AcSeasonTerrainCover::Winter(1));
	Domain->AdvanceEaseForTesting(2.0f);
	TestTrue(TEXT("the weight falls"), Domain->GetWinterWeight() > 0.0f && Domain->GetWinterWeight() < 1.0f);
	TestEqual(TEXT("still Winter mid-fade"), Domain->GetEffectiveSeason(), EAcSeason::Winter);
	Domain->AdvanceEaseForTesting(2.0f);
	TestEqual(TEXT("Default is exactly 0"), Domain->GetWinterWeight(), 0.0f);
	TestEqual(TEXT("Winter comes down once faded"), Domain->GetEffectiveSeason(), EAcSeason::Default);
	TestEqual(TEXT("one broadcast at the end"), Broadcasts, 2);

	// Turning back mid-ease continues from where the weight is; it never jumps.
	Domain->PublishInputsForTesting(Winter);
	Domain->AdvanceEaseForTesting(2.0f);
	const float Turned = Domain->GetWinterWeight();
	Domain->PublishInputsForTesting(Off);
	Domain->AdvanceEaseForTesting(0.1f);
	TestTrue(TEXT("a reversal falls from where it was"),
		Domain->GetWinterWeight() < Turned && Domain->GetWinterWeight() > Turned - 0.1f);

	Domain->AdvanceEaseForTesting(4.0f);
	TestEqual(TEXT("the reversal ends at Default"), Domain->GetEffectiveSeason(), EAcSeason::Default);

	// Turning back before the ease takes a step leaves nothing of Winter standing.
	Domain->PublishInputsForTesting(Winter);
	TestEqual(TEXT("Winter stands up at once"), Domain->GetEffectiveSeason(), EAcSeason::Winter);
	Domain->PublishInputsForTesting(Off);
	TestEqual(TEXT("an untaken ease reverses to Default at once"), Domain->GetEffectiveSeason(), EAcSeason::Default);
	TestEqual(TEXT("at no weight"), Domain->GetWinterWeight(), 0.0f);

	// Original View snaps: it is exact from its first frame, and so is Winter on leaving it.
	Domain->PublishInputsForTesting(Winter);
	FAcSeasonInputs OriginalView = Winter;
	OriginalView.bOriginalView = true;
	Domain->PublishInputsForTesting(OriginalView);
	TestEqual(TEXT("Original View is at 0 at once"), Domain->GetWinterWeight(), 0.0f);
	TestEqual(TEXT("Original View reads Default at once"), Domain->GetEffectiveSeason(), EAcSeason::Default);
	Domain->PublishInputsForTesting(Winter);
	TestEqual(TEXT("leaving Original View restores full Winter at once"), Domain->GetWinterWeight(), 1.0f);

	// Out of a world (unarmed) a toggle snaps, as at startup.
	UAcSeasonDomain* Startup = NewObject<UAcSeasonDomain>();
	Startup->PublishInputsForTesting(Winter);
	TestEqual(TEXT("an unarmed toggle is full Winter at once"), Startup->GetWinterWeight(), 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonMaterialDriverTest,
	"Mattekar.Seasons.Domain.MaterialDriverSurvivesInstanceRecreation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonMaterialDriverTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	UMaterialParameterCollection* Collection = NewObject<UMaterialParameterCollection>(GetTransientPackage());
	FCollectionScalarParameter SeasonWinter;
	SeasonWinter.ParameterName = TEXT("SeasonWinter");
	SeasonWinter.DefaultValue = 0.0f;
	Collection->ScalarParameters.Add(SeasonWinter);
	FCollectionScalarParameter SeasonSpring;
	SeasonSpring.ParameterName = TEXT("SeasonSpring");
	SeasonSpring.DefaultValue = 0.0f;
	Collection->ScalarParameters.Add(SeasonSpring);
	FCollectionScalarParameter SeasonAutumn;
	SeasonAutumn.ParameterName = TEXT("SeasonAutumn");
	SeasonAutumn.DefaultValue = 0.0f;
	Collection->ScalarParameters.Add(SeasonAutumn);
	World->AddParameterCollectionInstance(Collection, false);

	auto HeldValue = [World, Collection](const TCHAR* Parameter)
	{
		float Value = -1.0f;
		const UMaterialParameterCollectionInstance* Instance = World->GetParameterCollectionInstance(Collection);
		return Instance && Instance->GetScalarParameterValue(Parameter, Value) ? Value : -1.0f;
	};
	auto HeldWeight = [&HeldValue]() { return HeldValue(TEXT("SeasonWinter")); };

	UAcSeasonDomain* Domain = NewObject<UAcSeasonDomain>();
	FAcSeasonInputs Winter;
	Winter.Setting = EAcSeason::Winter;
	Winter.bAvailable = true;
	Winter.bRemasteredWorldArt = true;
	Domain->PublishInputsForTesting(Winter);
	Domain->WriteMaterialDriverForTesting(*World, *Collection);
	TestEqual(TEXT("Winter writes SeasonWinter"), HeldWeight(), 1.0f);

	// The world replaces the instance (a collection load or edit does this live); the new one holds the default.
	const UMaterialParameterCollectionInstance* Before = World->GetParameterCollectionInstance(Collection);
	World->AddParameterCollectionInstance(Collection, false);
	TestTrue(TEXT("the instance was recreated"), World->GetParameterCollectionInstance(Collection) != Before);
	TestEqual(TEXT("the recreated instance holds the default"), HeldWeight(), 0.0f);
	Domain->WriteMaterialDriverForTesting(*World, *Collection);
	TestEqual(TEXT("the next tick writes Winter again"), HeldWeight(), 1.0f);

	FAcSeasonInputs Spring = Winter;
	Spring.Setting = EAcSeason::Spring;
	Domain->PublishInputsForTesting(Spring);
	Domain->WriteMaterialDriverForTesting(*World, *Collection);
	TestEqual(TEXT("Spring writes SeasonSpring"), HeldValue(TEXT("SeasonSpring")), 1.0f);
	TestEqual(TEXT("and SeasonWinter goes back to 0"), HeldWeight(), 0.0f);

	FAcSeasonInputs Preview = Spring;
	Preview.ForceAutumn = 1;
	Domain->PublishInputsForTesting(Preview);
	Domain->WriteMaterialDriverForTesting(*World, *Collection);
	TestEqual(TEXT("Autumn writes its own weight"), HeldValue(TEXT("SeasonAutumn")), 1.0f);
	TestEqual(TEXT("Autumn clears Spring"), HeldValue(TEXT("SeasonSpring")), 0.0f);
	TestEqual(TEXT("Autumn leaves Winter off"), HeldWeight(), 0.0f);
	TestEqual(TEXT("Autumn keeps the default climate"), Domain->GetSnowClimateSeason(), EAcSeason::Default);
	TestTrue(TEXT("Autumn adds no light or snow"), Domain->GetLightingOverlay().IsIdentity() &&
		Domain->GetTerrainCoverAffinity(1) == 0.0f);

	Domain->PublishInputsForTesting(FAcSeasonInputs{});
	Domain->WriteMaterialDriverForTesting(*World, *Collection);
	TestEqual(TEXT("Default writes 0 back"), HeldWeight(), 0.0f);
	TestEqual(TEXT("Default clears Spring"), HeldValue(TEXT("SeasonSpring")), 0.0f);
	TestEqual(TEXT("Default clears Autumn"), HeldValue(TEXT("SeasonAutumn")), 0.0f);
	return true;
}

static FAcSeasonSetting SeasonOf(EAcSeasonMode Mode, EAcCalendarSeason Chosen = EAcCalendarSeason::Winter)
{
	FAcSeasonSetting Setting;
	Setting.Mode = Mode;
	Setting.Chosen = Chosen;
	return Setting;
}

static FAcSeasonSetting Chose(EAcCalendarSeason Season)
{
	return SeasonOf(EAcSeasonMode::Choose, Season);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonSettingTest,
	"Mattekar.Seasons.Settings.TransactionAndPersistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonSettingTest::RunTest(const FString&)
{
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestTrue(TEXT("Season defaults to Automatic at the real seasons' pace"),
		Settings->GetSeasonSetting() == FAcSeasonSetting{});
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->EditDraft().Season = Chose(EAcCalendarSeason::Winter);
	Model->RefreshDirty();
	TestTrue(TEXT("a change marks the draft dirty"), Model->IsDirty());
	Model->RestoreDraft();
	TestTrue(TEXT("cancel restores Automatic"), Model->GetDraft().Season == FAcSeasonSetting{});

	Model->EditDraft().Season = Chose(EAcCalendarSeason::Spring);
	for (const int32 Preset : {0, 3})
	{
		Model->SetDraftOverallPreset(Preset);
		TestTrue(FString::Printf(TEXT("Overall Quality %d leaves the Season"), Preset),
			Model->GetDraft().Season == Chose(EAcCalendarSeason::Spring));
	}
	Model->GetDraft().ApplyTo(*Settings);
	TestTrue(TEXT("apply reaches the settings"), Settings->GetSeasonSetting() == Chose(EAcCalendarSeason::Spring));
	Settings->ApplyNamedPresentationProfile(EMattekarPresentationProfile::Classic);
	TestTrue(TEXT("a presentation profile leaves the Season"),
		Settings->GetSeasonSetting() == Chose(EAcCalendarSeason::Spring));

	// An unknown saved choice presents Off and survives an Apply that leaves Season alone.
	FAcSeasonPreservedTokens Unknown;
	Unknown.Choice = TEXT("Monsoon");
	Settings->SetSeasonSetting(SeasonOf(EAcSeasonMode::Off), Unknown);
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->RestoreDraft();
	TestTrue(TEXT("an unknown token presents Off"), Model->GetDraft().Season == SeasonOf(EAcSeasonMode::Off));
	Model->GetDraft().ApplyTo(*Settings);
	TestEqual(TEXT("an untouched Apply keeps the unknown token"), Settings->GetPreservedSeasonTokens().Choice,
		FString(TEXT("Monsoon")));
	Model->SetDefaultsDraft();
	TestTrue(TEXT("Reset to defaults restores Automatic"), Model->GetDraft().Season == FAcSeasonSetting{});
	TestTrue(TEXT("and drops the unknown token"), Model->GetDraft().PreservedSeasonTokens.IsEmpty());
	Model->RefreshDirty();
	TestTrue(TEXT("so the reset is a change to save"), Model->IsDirty());
	Settings->SetSeasonSetting(Chose(EAcCalendarSeason::Winter), Unknown);
	TestTrue(TEXT("choosing a season drops the unknown token"), Settings->GetPreservedSeasonTokens().IsEmpty());

	// The switch off presents Default whatever is saved, and the saved choice is kept.
	FAcSeasonInputs Unavailable;
	Unavailable.Setting = EAcSeason::Winter;
	Unavailable.bRemasteredWorldArt = true;
	TestEqual(TEXT("off the switch the world is Default"), AcSeason::Resolve(Unavailable), EAcSeason::Default);
	TestTrue(TEXT("and the saved choice is untouched"), Settings->GetSeasonSetting() == Chose(EAcCalendarSeason::Winter));
	return true;
}

/** A MattekarUser layer holding Lines (each "Key=Value") in the settings section, as read from disk. */
static FConfigFile SeasonProfile(std::initializer_list<const TCHAR*> Lines)
{
	FString Text = FString::Printf(TEXT("[%s]\n"), MattekarPlayerSettingsCodec::SettingsSection);
	for (const TCHAR* Line : Lines)
	{
		Text += Line;
		Text += TEXT("\n");
	}
	FConfigFile File;
	File.ProcessInputFileContents(Text, TEXT("SeasonProfile.ini"));
	return File;
}

/** Whether Profile's legacy checkbox reads true. */
static bool LegacyWinter(const FConfigFile& Profile)
{
	FString Value;
	return Profile.GetString(MattekarPlayerSettingsCodec::SettingsSection, TEXT("bWinterEnabled"), Value) &&
		FCString::ToBool(*Value);
}

/** Write Setting (and Preserved) into Profile, serialize it as the settings commit does, and parse the bytes. */
static FConfigFile SaveAndReread(FAutomationTestBase& Test, FConfigFile Profile, const FAcSeasonSetting& Setting,
	const FAcSeasonPreservedTokens& Preserved = {})
{
	MattekarSeasonChoice::Write(Profile, MattekarPlayerSettingsCodec::SettingsSection, Setting, Preserved);
	TArray<uint8> Bytes;
	FString Error;
	Test.TestTrue(TEXT("the candidate serializes"), MattekarPlayerSettingsCodec::SerializeConfigCandidate(
		Profile, TEXT("SeasonProfile.ini"), nullptr, Bytes, Error));
	const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FString Text(Converted.Length(), Converted.Get());
	FConfigFile Reread;
	Reread.ProcessInputFileContents(Text, TEXT("SeasonProfile.ini"));
	return Reread;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonChoiceProfileTest,
	"Mattekar.Seasons.Settings.SavedProfileCompatibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonChoiceProfileTest::RunTest(const FString&)
{
	const TCHAR* Section = MattekarPlayerSettingsCodec::SettingsSection;
	auto Resolve = [Section](const FConfigFile& Profile)
	{
		return MattekarSeasonChoice::Resolve(Profile, Section, LegacyWinter(Profile));
	};
	auto SettingOf = [&Resolve](std::initializer_list<const TCHAR*> Lines)
	{
		return Resolve(SeasonProfile(Lines)).Setting;
	};
	auto Token = [Section](const FConfigFile& Profile, const TCHAR* Key)
	{
		FString Value;
		return Profile.GetString(Section, Key, Value) ? Value : FString(TEXT("<absent>"));
	};
	const FAcSeasonSetting Automatic{};
	const FAcSeasonSetting Off = SeasonOf(EAcSeasonMode::Off);

	// Profiles written before the schedule (ADR 0062 section 11): the old checkbox, then SeasonChoice.
	TestTrue(TEXT("an old true is Choose Winter"),
		SettingOf({TEXT("bWinterEnabled=True")}) == Chose(EAcCalendarSeason::Winter));
	TestTrue(TEXT("an old false is Automatic"), SettingOf({TEXT("bWinterEnabled=False")}) == Automatic);
	TestTrue(TEXT("a profile without any key is Automatic"), SettingOf({}) == Automatic);
	TestFalse(TEXT("and is not explicit"), Resolve(SeasonProfile({})).bExplicit);
	TestTrue(TEXT("an explicit Off stays Off, over an old true"),
		SettingOf({TEXT("bWinterEnabled=True"), TEXT("SeasonChoice=Off")}) == Off);
	TestTrue(TEXT("a chosen Spring is Choose Spring, without regard to case"),
		SettingOf({TEXT("SeasonChoice=spring")}) == Chose(EAcCalendarSeason::Spring));

	// Saving writes all three tokens; SeasonChoice and the checkbox speak only for Choose, so an older build falls back.
	const FConfigFile SpringSaved = SaveAndReread(*this, SeasonProfile({TEXT("bWinterEnabled=True")}),
		Chose(EAcCalendarSeason::Spring));
	TestTrue(TEXT("Choose Spring survives a restart"), Resolve(SpringSaved).Setting == Chose(EAcCalendarSeason::Spring));
	TestEqual(TEXT("as Manual"), Token(SpringSaved, TEXT("SeasonSchedule")), FString(TEXT("Manual")));
	TestFalse(TEXT("an older build reads Spring as its checkbox off"), LegacyWinter(SpringSaved));
	const FConfigFile SummerSaved = SaveAndReread(*this, SeasonProfile({TEXT("bWinterEnabled=True")}),
		Chose(EAcCalendarSeason::Summer));
	TestTrue(TEXT("Choose Summer survives a restart"), Resolve(SummerSaved).Setting == Chose(EAcCalendarSeason::Summer));
	TestEqual(TEXT("Summer saves as Manual"), Token(SummerSaved, TEXT("SeasonSchedule")), FString(TEXT("Manual")));
	TestEqual(TEXT("Summer writes SeasonChoice=Summer"), Token(SummerSaved, TEXT("SeasonChoice")),
		FString(TEXT("Summer")));
	TestFalse(TEXT("an older build reads Summer as its checkbox off"), LegacyWinter(SummerSaved));
	const FConfigFile AutumnSaved = SaveAndReread(*this, SeasonProfile({TEXT("bWinterEnabled=True")}),
		Chose(EAcCalendarSeason::Autumn));
	TestTrue(TEXT("Choose Autumn survives a restart"), Resolve(AutumnSaved).Setting == Chose(EAcCalendarSeason::Autumn));
	TestEqual(TEXT("Autumn saves as Manual"), Token(AutumnSaved, TEXT("SeasonSchedule")), FString(TEXT("Manual")));
	TestEqual(TEXT("Autumn writes SeasonChoice=Autumn"), Token(AutumnSaved, TEXT("SeasonChoice")), FString(TEXT("Autumn")));
	TestFalse(TEXT("an older build reads Autumn as its checkbox off"), LegacyWinter(AutumnSaved));
	const FConfigFile WinterSaved = SaveAndReread(*this, SeasonProfile({}), Chose(EAcCalendarSeason::Winter));
	TestTrue(TEXT("an older build reads a chosen Winter as its checkbox on"), LegacyWinter(WinterSaved));
	FAcSeasonSetting Daily = Automatic;
	Daily.Pace = EAcSeasonPace::Day;
	const FConfigFile DailySaved = SaveAndReread(*this, SeasonProfile({TEXT("bWinterEnabled=True")}), Daily);
	TestTrue(TEXT("Automatic every day survives a restart"), Resolve(DailySaved).Setting == Daily);
	TestEqual(TEXT("an older build reads it as an unknown choice, so Off"), Token(DailySaved, TEXT("SeasonChoice")),
		FString(TEXT("Auto")));
	TestFalse(TEXT("with its checkbox off"), LegacyWinter(DailySaved));
	const FConfigFile OffSaved = SaveAndReread(*this, SeasonProfile({TEXT("bWinterEnabled=True")}), Off);
	TestTrue(TEXT("Off survives a restart"), Resolve(OffSaved).Setting == Off);

	// An older build's later edit wins over the schedule it does not know.
	FConfigFile OlderChose = DailySaved;
	OlderChose.SetString(Section, TEXT("SeasonChoice"), TEXT("Winter"));
	OlderChose.SetString(Section, TEXT("bWinterEnabled"), TEXT("True"));
	TestTrue(TEXT("an older build's Winter is Choose Winter"), Resolve(OlderChose).Setting.Mode == EAcSeasonMode::Choose);
	TestEqual(TEXT("and keeps the pace for Automatic"), Resolve(OlderChose).Setting.Pace, EAcSeasonPace::Day);
	FConfigFile OlderOff = SpringSaved;
	OlderOff.SetString(Section, TEXT("SeasonChoice"), TEXT("Off"));
	TestTrue(TEXT("an older build's Off beside Manual is Off"), Resolve(OlderOff).Setting.Mode == EAcSeasonMode::Off);
	FConfigFile OlderOffAutomatic = DailySaved;
	OlderOffAutomatic.SetString(Section, TEXT("SeasonChoice"), TEXT("Off"));
	TestTrue(TEXT("an older build's explicit Off beside Auto is Off"),
		Resolve(OlderOffAutomatic).Setting.Mode == EAcSeasonMode::Off);
	FConfigFile OlderCheckbox = OffSaved;
	OlderCheckbox.SetString(Section, TEXT("bWinterEnabled"), TEXT("True"));
	TestTrue(TEXT("the tokens outlive an older build's checkbox"), Resolve(OlderCheckbox).Setting == Off);

	// Unknown tokens present their part's fallback and are kept verbatim until the player changes that part.
	const MattekarSeasonChoice::FResolved UnknownChoice = Resolve(SeasonProfile({TEXT("SeasonChoice=Monsoon")}));
	TestTrue(TEXT("an unknown choice presents Off"), UnknownChoice.Setting == Off);
	const FConfigFile KeptChoice = SaveAndReread(*this, SeasonProfile({TEXT("SeasonChoice=Monsoon")}),
		UnknownChoice.Setting, UnknownChoice.Preserved);
	TestEqual(TEXT("a save that leaves Season alone writes it back"), Token(KeptChoice, TEXT("SeasonChoice")),
		FString(TEXT("Monsoon")));
	const FConfigFile ChangedChoice = SaveAndReread(*this, SeasonProfile({TEXT("SeasonChoice=Monsoon")}),
		Chose(EAcCalendarSeason::Winter), UnknownChoice.Preserved);
	TestTrue(TEXT("choosing a season replaces it"), Resolve(ChangedChoice).Setting == Chose(EAcCalendarSeason::Winter));
	const MattekarSeasonChoice::FResolved UnknownSchedule = Resolve(SeasonProfile(
		{TEXT("SeasonSchedule=Festival"), TEXT("SeasonPace=Tidal"), TEXT("SeasonChoice=Auto")}));
	TestTrue(TEXT("an unknown schedule and pace present Automatic at the real seasons"),
		UnknownSchedule.Setting == Automatic);
	const FConfigFile KeptSchedule = SaveAndReread(*this, SeasonProfile({}), UnknownSchedule.Setting,
		UnknownSchedule.Preserved);
	TestEqual(TEXT("both are written back"), Token(KeptSchedule, TEXT("SeasonSchedule")) + Token(KeptSchedule,
		TEXT("SeasonPace")), FString(TEXT("FestivalTidal")));
	const MattekarSeasonChoice::FResolved NoChoice = Resolve(SeasonProfile({TEXT("SeasonSchedule=Festival")}));
	TestTrue(TEXT("without SeasonChoice an unknown schedule presents Automatic"), NoChoice.Setting == Automatic);
	TestEqual(TEXT("and is kept"), NoChoice.Preserved.Schedule, FString(TEXT("Festival")));

	// A legacy-only profile (a fresh object: no token, checkbox off) saves tokens only while the setting differs
	// from its checkbox, so a failed Apply's rollback to the committed setting leaves it token-free again.
	UMattekarPlayerSettings* Legacy = NewObject<UMattekarPlayerSettings>();
	TestFalse(TEXT("a legacy-only profile is not explicit"), Legacy->HasExplicitSeasonChoice());
	Legacy->SetSeasonSetting(Chose(EAcCalendarSeason::Spring));
	TestTrue(TEXT("a changed setting is explicit"), Legacy->HasExplicitSeasonChoice());
	Legacy->SetSeasonSetting(Automatic);
	TestFalse(TEXT("rolled back to the checkbox's setting, it is not"), Legacy->HasExplicitSeasonChoice());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonSettingsRowTest,
	"Mattekar.UI.Settings.SeasonRowFollowsSwitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonSettingsRowTest::RunTest(const FString&)
{
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FAcConsoleVariableOverride Available;
	if (!TestTrue(TEXT("the switch exists"), Available.Apply(TEXT("ac.Seasons.Available"), TEXT("0"))))
	{
		return false;
	}
	ON_SCOPE_EXIT { Available.Restore(); };

	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the Settings shell is built"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Widget);
	// A settings subsystem of the test's own, its preview held so nothing reaches this editor's settings.
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Settings->SetPreviewSuspended(true);
	Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		Widget->SetSettingsSubsystem(nullptr);
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Settings->SetPreviewSuspended(false);
	};

	Widget->ShowSettings(true, TEXT("Graphics"));
	TestNull(TEXT("the Graphics page no longer has the Season row"), Widget->WidgetTree->FindWidget(TEXT("Season")));

	Widget->ShowSettings(true, TEXT("Presentation"));
	UWidget* Row = Widget->WidgetTree->FindWidget(TEXT("Season"));
	UWidget* Pace = Widget->WidgetTree->FindWidget(TEXT("SeasonPace"));
	UWidget* Status = Widget->WidgetTree->FindWidget(TEXT("SeasonStatus"));
	if (!TestNotNull(TEXT("the Presentation page has the Season row"), Row) ||
		!TestNotNull(TEXT("its pace row"), Pace) || !TestNotNull(TEXT("and its status line"), Status))
	{
		return false;
	}
	TestTrue(TEXT("off the switch every Season row is collapsed"), Row->GetVisibility() == ESlateVisibility::Collapsed &&
		Pace->GetVisibility() == ESlateVisibility::Collapsed && Status->GetVisibility() == ESlateVisibility::Collapsed);
	Available.Set(TEXT("1"));
	FAcSettingsWidgetTestAccess::FollowSeasonAvailability(*Widget);
	TestEqual(TEXT("on the switch it shows, while the page is open"), Row->GetVisibility(), ESlateVisibility::Visible);
	TestTrue(TEXT("with Automatic's pace and the status line"), Pace->GetVisibility() == ESlateVisibility::Visible &&
		Status->GetVisibility() == ESlateVisibility::Visible);
	Model->EditDraft().PreservedSeasonTokens.Pace = TEXT("Tidal");
	Settings->AdjustDraftChoice(TEXT("Season"), 1);
	TestTrue(TEXT("the first step from Automatic is Winter"), Model->GetDraft().Season == Chose(EAcCalendarSeason::Winter));
	TestEqual(TEXT("a step that leaves the pace alone keeps its unknown token"),
		Model->GetDraft().PreservedSeasonTokens.Pace, FString(TEXT("Tidal")));
	Settings->AdjustDraftChoice(TEXT("Season"), 1);
	TestTrue(TEXT("Spring follows Winter"), Model->GetDraft().Season == Chose(EAcCalendarSeason::Spring));
	Settings->AdjustDraftChoice(TEXT("Season"), 1);
	TestTrue(TEXT("Summer follows Spring"), Model->GetDraft().Season == Chose(EAcCalendarSeason::Summer));
	Settings->AdjustDraftChoice(TEXT("Season"), 1);
	TestTrue(TEXT("Autumn follows Summer"), Model->GetDraft().Season == Chose(EAcCalendarSeason::Autumn));
	Settings->AdjustDraftChoice(TEXT("Season"), 1);
	TestTrue(TEXT("Autumn holds the upper end"), Model->GetDraft().Season == Chose(EAcCalendarSeason::Autumn));
	TestTrue(TEXT("stepping leaves the applied setting alone"), Model->GetCommitted().Season == FAcSeasonSetting{});

	Available.Set(TEXT("0"));
	FAcSettingsWidgetTestAccess::FollowSeasonAvailability(*Widget);
	TestTrue(TEXT("turned off again it collapses while the page is open"), Row->GetVisibility() ==
		ESlateVisibility::Collapsed && Status->GetVisibility() == ESlateVisibility::Collapsed);
	Settings->AdjustDraftChoice(TEXT("Season"), -1);
	TestTrue(TEXT("a hidden row cannot change the draft"), Model->GetDraft().Season == Chose(EAcCalendarSeason::Autumn));
	Available.Set(TEXT("1"));
	Settings->AdjustDraftChoice(TEXT("Season"), -1);
	TestTrue(TEXT("stepping back from Autumn reaches Summer"), Model->GetDraft().Season == Chose(EAcCalendarSeason::Summer));
	Settings->AdjustDraftChoice(TEXT("Season"), -1);
	TestTrue(TEXT("then Spring"), Model->GetDraft().Season == Chose(EAcCalendarSeason::Spring));
	Settings->AdjustDraftChoice(TEXT("Season"), -1);
	TestTrue(TEXT("stepping back from Spring reaches Winter"), Model->GetDraft().Season == Chose(EAcCalendarSeason::Winter));
	Settings->AdjustDraftChoice(TEXT("Season"), -1);
	TestTrue(TEXT("then Automatic"), Model->GetDraft().Season == FAcSeasonSetting{});
	Settings->AdjustDraftChoice(TEXT("Season"), -1);
	TestTrue(TEXT("and then Off"), Model->GetDraft().Season == SeasonOf(EAcSeasonMode::Off));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonSpringPreloadTest,
	"Mattekar.Seasons.SpringPreload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonSpringPreloadTest::RunTest(const FString&)
{
	const TArray<FSoftObjectPath> Paths = AcSeasonAssets::SpringPreloadPaths();
	TestEqual(TEXT("spring preload includes all flower meshes plus blossom and festive posy"),
		Paths.Num(), AcSeasonAssets::SpringFlowerNames().Num() + 2);
	for (const FSoftObjectPath& Path : Paths)
	{
		TestTrue(FString::Printf(TEXT("valid soft path: %s"), *Path.ToString()), Path.IsValid());
	}
	TestEqual(TEXT("out-of-range flower slot returns empty path"),
		AcSeasonAssets::SpringFlowerMeshPath(-1), FString());
	TestEqual(TEXT("past-end flower slot returns empty path"),
		AcSeasonAssets::SpringFlowerMeshPath(AcSeasonAssets::SpringFlowerNames().Num()), FString());

	FAcConsoleVariableOverride ScheduleEase;
	ScheduleEase.Apply(TEXT("ac.Seasons.ScheduleEaseSeconds"), TEXT("300"));
	ON_SCOPE_EXIT { ScheduleEase.Restore(); };

	UAcSeasonDomain* Domain = NewObject<UAcSeasonDomain>();
	FAcSeasonInputs Winter;
	Winter.bAvailable = true;
	Winter.bRemasteredWorldArt = true;
	Winter.Setting = EAcSeason::Winter;
	Domain->PublishInputsForTesting(Winter);
	Domain->UpdatePreloadsForTesting();
	TestFalse(TEXT("Winter alone does not request Spring preload"), Domain->IsSpringPreloadRequestedForTesting());

	// Arm ease and hand off Winter -> Default -> Spring: Spring preload must begin at t=0 while Winter still stands.
	Domain->ArmEaseForTesting();
	FAcSeasonInputs Spring = Winter;
	Spring.Setting = EAcSeason::Spring;
	Domain->PublishInputsForTesting(Spring, true);
	Domain->UpdatePreloadsForTesting();
	TestEqual(TEXT("Winter still stands during the outgoing half"), Domain->GetEffectiveSeason(), EAcSeason::Winter);
	TestTrue(TEXT("Spring preload starts as soon as Spring is targeted"),
		Domain->IsSpringPreloadRequestedForTesting());

	// Complete the ease into Spring, then hand off back to Winter and confirm Spring preload releases once Spring leaves.
	Domain->AdvanceEaseForTesting(300.0f);
	Domain->UpdatePreloadsForTesting();
	TestEqual(TEXT("Spring now stands"), Domain->GetEffectiveSeason(), EAcSeason::Spring);
	TestTrue(TEXT("Spring preload stays held while Spring stands"), Domain->IsSpringPreloadRequestedForTesting());

	Domain->PublishInputsForTesting(Winter, true);
	Domain->AdvanceEaseForTesting(75.0f);
	Domain->UpdatePreloadsForTesting();
	TestEqual(TEXT("Spring still stands during its outgoing half"), Domain->GetEffectiveSeason(), EAcSeason::Spring);
	TestTrue(TEXT("Spring preload stays held until Spring finishes easing out"),
		Domain->IsSpringPreloadRequestedForTesting());

	Domain->AdvanceEaseForTesting(100.0f);
	Domain->UpdatePreloadsForTesting();
	TestEqual(TEXT("Winter now stands"), Domain->GetEffectiveSeason(), EAcSeason::Winter);
	TestFalse(TEXT("Spring preload releases once Spring is neither targeted nor effective"),
		Domain->IsSpringPreloadRequestedForTesting());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonLightingInteriorScaleTest,
	"Mattekar.Seasons.Lighting.InteriorScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonLightingInteriorScaleTest::RunTest(const FString&)
{
	UAcSeasonDomain* Domain = NewObject<UAcSeasonDomain>();
	FAcSeasonInputs Inputs;
	Inputs.bAvailable = true;
	Inputs.bRemasteredWorldArt = true;

	for (const EAcSeason Season : {EAcSeason::Winter, EAcSeason::Spring})
	{
		Inputs.Setting = Season;
		Domain->PublishInputsForTesting(Inputs);
		const FAcSeasonLightingOverlay Full = Domain->GetLightingOverlay();
		TestFalse(TEXT("outdoor seasonal overlay is non-identity"), Full.IsIdentity());

		// Building interior (OutdoorShadowGradeWeight == 0) and Dungeon sentinel (-1) both reduce to Default.
		TestTrue(TEXT("weight 0 reduces overlay to identity"), Full.Scaled(0.0f).IsIdentity());
		TestTrue(TEXT("negative dungeon sentinel reduces overlay to identity"), Full.Scaled(-1.0f).IsIdentity());

		// Outdoors (weight 1) and clamped > 1 preserve the full seasonal overlay.
		const FAcSeasonLightingOverlay Clamped = Full.Scaled(2.0f);
		TestEqual(TEXT("clamped grade matches full"), Clamped.GradeStrength, Full.GradeStrength);
		TestTrue(TEXT("clamped day tint matches full"), Clamped.AmbientTint.Equals(Full.AmbientTint, 1.0e-4f));
		TestTrue(TEXT("clamped night tint matches full"),
			Clamped.AmbientTintNight.Equals(Full.AmbientTintNight, 1.0e-4f));
		TestEqual(TEXT("clamped day scale matches full"), Clamped.AmbientScale, Full.AmbientScale);
		TestEqual(TEXT("clamped night scale matches full"), Clamped.AmbientScaleNight, Full.AmbientScaleNight);

		// Doorway transition (weight 0.5) blends smoothly halfway between identity and full.
		const FAcSeasonLightingOverlay Half = Full.Scaled(0.5f);
		TestTrue(TEXT("halfway grade is half of full"),
			FMath::IsNearlyEqual(Half.GradeStrength, Full.GradeStrength * 0.5f, 1.0e-4f));
		TestTrue(TEXT("halfway day tint is midpoint"),
			Half.AmbientTint.Equals(FMath::Lerp(FLinearColor::White, Full.AmbientTint, 0.5f), 1.0e-4f));
		TestTrue(TEXT("halfway night tint is midpoint"),
			Half.AmbientTintNight.Equals(FMath::Lerp(FLinearColor::White, Full.AmbientTintNight, 0.5f), 1.0e-4f));
		TestTrue(TEXT("halfway day scale is midpoint"),
			FMath::IsNearlyEqual(Half.AmbientScale, 0.5f * (1.0f + Full.AmbientScale), 1.0e-4f));
		TestTrue(TEXT("halfway night scale is midpoint"),
			FMath::IsNearlyEqual(Half.AmbientScaleNight, 0.5f * (1.0f + Full.AmbientScaleNight), 1.0e-4f));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonWinterNightGradeNeutralTest,
	"Mattekar.Seasons.Lighting.WinterNightGradeNeutral",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonWinterNightGradeNeutralTest::RunTest(const FString&)
{
	UMaterialInterface* Grade = LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::WinterGradeMaterial);
	if (!TestNotNull(TEXT("M_AcWinterGrade loads"), Grade))
	{
		return false;
	}
	FLinearColor NightCool = FLinearColor::Black;
	if (!TestTrue(TEXT("M_AcWinterGrade exposes NightCool"),
		Grade->GetVectorParameterValue(FMaterialParameterInfo(TEXT("NightCool")), NightCool)))
	{
		return false;
	}
	// NightCool stays neutral (1, 1, 1) so the post-process grade does not shift unlit snowflakes, moonlight or
	// town lamps green (#8395). Purple night ambient cancellation belongs on the SkyLight tint instead.
	TestTrue(TEXT("NightCool is neutral white (1, 1, 1)"),
		FMath::IsNearlyEqual(NightCool.R, 1.0f, 1.0e-4f) &&
		FMath::IsNearlyEqual(NightCool.G, 1.0f, 1.0e-4f) &&
		FMath::IsNearlyEqual(NightCool.B, 1.0f, 1.0e-4f));
	return true;
}

#endif
