#include "MattekarModernBehaviours.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSettingsModel.h"
#include "MattekarPlayerSettings.h"
#include "MattekarPlayerSettingsMigration.h"

#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"

// ADR 0060: the modern behaviour switches' resolver, their MattekarUser.ini keys, and the settings owner's change
// notification. The tests register their own behaviours; the shipped list may be empty.

namespace MattekarModernBehavioursTests
{
	static TArray<FMattekarModernBehaviour> TestBehaviours()
	{
		return {
			{TEXT("gameplay.modern.test_alpha"), TEXT("TestAlpha"), FText::FromString(TEXT("Alpha")),
				FText::FromString(TEXT("Alpha."))},
			{TEXT("gameplay.modern.test_beta"), TEXT("TestBeta"), FText::FromString(TEXT("Beta")),
				FText::FromString(TEXT("Beta."))},
			{TEXT("gameplay.modern.test_gamma"), TEXT("TestGamma"), FText::FromString(TEXT("Gamma")),
				FText::FromString(TEXT("Gamma."))}};
	}

	static const FName Alpha(TEXT("gameplay.modern.test_alpha"));
	static const FName Beta(TEXT("gameplay.modern.test_beta"));
	static const FName Gamma(TEXT("gameplay.modern.test_gamma"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarModernBehavioursResolveTest,
	"Mattekar.Settings.ModernBehaviours.Resolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarModernBehavioursResolveTest::RunTest(const FString& Parameters)
{
	using MattekarModernBehaviours::Resolve;
	TestTrue(TEXT("Original View is Faithful with the box ticked"), Resolve(true, true) == EMattekarModernMode::Faithful);
	TestTrue(TEXT("Original View is Faithful with the box clear"), Resolve(false, true) == EMattekarModernMode::Faithful);
	TestTrue(TEXT("a ticked box is Modern outside Original View"), Resolve(true, false) == EMattekarModernMode::Modern);
	TestTrue(TEXT("a clear box is Faithful outside Original View"), Resolve(false, false) == EMattekarModernMode::Faithful);

	const MattekarModernBehaviours::FScopedRegistryForTest Registry(MattekarModernBehavioursTests::TestBehaviours());
	TestTrue(TEXT("an unregistered behaviour is Faithful"),
		MattekarModernBehaviours::GetMode(TEXT("gameplay.modern.unregistered"), nullptr) ==
			EMattekarModernMode::Faithful);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarModernBehavioursConfigTest,
	"Mattekar.Settings.ModernBehaviours.Config",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarModernBehavioursConfigTest::RunTest(const FString& Parameters)
{
	using namespace MattekarModernBehavioursTests;
	const TCHAR* Section = MattekarPlayerSettingsCodec::SettingsSection;
	const TArray<FMattekarModernBehaviour> Behaviours = TestBehaviours();
	const FName Delta(TEXT("gameplay.modern.test_delta"));
	TArray<FMattekarModernBehaviour> WithDelta = Behaviours;
	WithDelta.Add({Delta, TEXT("TestDelta"), FText::FromString(TEXT("Delta")), FText::FromString(TEXT("Delta."))});

	// The three-way values the switches stored before they were boxes migrate once: Auto and Modern tick, Faithful
	// clears; an unknown value ticks.
	FConfigFile Loaded;
	Loaded.ProcessInputFileContents(TEXT(R"INI(
[/Script/AcBridge.MattekarPlayerSettings]
SettingsSchemaVersion=7
Modern.TestAlpha=faithful
Modern.TestBeta=Auto
Modern.TestGamma=Sideways
Modern.TestDelta=Modern
Modern.Retired=Modern
	)INI"), TEXT("MattekarUser.ini"));
	bool bRepaired = false;
	FMattekarModernSettings Read = MattekarModernBehaviours::ReadFromConfig(Loaded, Section, WithDelta, bRepaired);
	TestFalse(TEXT("Faithful migrates to a clear box, in any case"), Read.FindRef(Alpha));
	TestTrue(TEXT("Auto migrates to a ticked box"), Read.FindRef(Beta));
	TestTrue(TEXT("an unknown value reads ticked"), Read.FindRef(Gamma));
	TestTrue(TEXT("Modern migrates to a ticked box"), Read.FindRef(Delta));
	TestTrue(TEXT("an old or unknown value is reported for publication"), bRepaired);
	TestFalse(TEXT("an unregistered key is not read"), Read.Contains(TEXT("Retired")));

	bool bCleanRepaired = true;
	FConfigFile Empty;
	const FMattekarModernSettings Missing = MattekarModernBehaviours::ReadFromConfig(Empty, Section, Behaviours,
		bCleanRepaired);
	TestTrue(TEXT("a missing key reads ticked"), Missing.Contains(Gamma) && Missing.FindRef(Gamma));
	TestFalse(TEXT("missing keys are not a repair"), bCleanRepaired);

	MattekarModernBehaviours::WriteToConfig(Loaded, Section, WithDelta, Read);
	FString Text;
	Loaded.WriteToString(Text, TEXT("MattekarUser.ini"));
	FConfigFile RoundTrip;
	RoundTrip.ProcessInputFileContents(Text, TEXT("MattekarUser.ini"));
	FString Value;
	TestTrue(TEXT("the same key keeps a clear box as False"),
		RoundTrip.GetString(Section, TEXT("Modern.TestAlpha"), Value) && Value == TEXT("False"));
	TestTrue(TEXT("the same key keeps a ticked box as True"),
		RoundTrip.GetString(Section, TEXT("Modern.TestBeta"), Value) && Value == TEXT("True"));
	TestTrue(TEXT("an unregistered key is left as it was"),
		RoundTrip.GetString(Section, TEXT("Modern.Retired"), Value) && Value == TEXT("Modern"));
	TestTrue(TEXT("other keys are left as they were"),
		RoundTrip.GetString(Section, TEXT("SettingsSchemaVersion"), Value) && Value == TEXT("7"));
	bool bRoundTripRepaired = true;
	const FMattekarModernSettings Again =
		MattekarModernBehaviours::ReadFromConfig(RoundTrip, Section, WithDelta, bRoundTripRepaired);
	TestFalse(TEXT("the migration runs once: the written file needs none"), bRoundTripRepaired);
	TestTrue(TEXT("the written values read back"), Again.OrderIndependentCompareEqual(Read));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarModernBehavioursSettingsTest,
	"Mattekar.Settings.ModernBehaviours.SettingsOwner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarModernBehavioursSettingsTest::RunTest(const FString& Parameters)
{
	using namespace MattekarModernBehavioursTests;
	using MattekarModernBehaviours::IsTicked;
	const MattekarModernBehaviours::FScopedRegistryForTest Registry(TestBehaviours());
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	int32 Broadcasts = 0;
	const FDelegateHandle Handle = MattekarModernBehaviours::OnSettingsChanged().AddLambda([&Broadcasts]()
	{
		++Broadcasts;
	});

	TestTrue(TEXT("a fresh owner reads ticked"), IsTicked(Settings->GetModernSettings(), Alpha));
	FMattekarLocalSettingsValues Values = FMattekarLocalSettingsValues::FromSettings(*Settings);
	Values.ModernSettings.Add(Alpha, false);
	TestFalse(TEXT("a changed switch makes the draft differ"),
		Values.Equals(FMattekarLocalSettingsValues::FromSettings(*Settings)));
	Values.ApplyTo(*Settings);
	// Apply broadcasts after the save; putting values on the owner (a preview, a rollback) never does.
	TestEqual(TEXT("putting values on the owner does not broadcast"), Broadcasts, 0);
	TestFalse(TEXT("the owner keeps the cleared box"), IsTicked(Settings->GetModernSettings(), Alpha));
	TestTrue(TEXT("the values round-trip through the owner"),
		Values.Equals(FMattekarLocalSettingsValues::FromSettings(*Settings)));

	Settings->ResetPlayerFacingDefaults();
	TestTrue(TEXT("Reset to Defaults ticks a switch again"), IsTicked(Settings->GetModernSettings(), Alpha));
	FMattekarModernSettings Sparse;
	FMattekarModernSettings Full = {{Alpha, true}, {Beta, true}, {TEXT("gameplay.modern.unregistered"), false}};
	TestTrue(TEXT("a missing switch equals ticked, and unregistered ones do not count"),
		MattekarModernBehaviours::SettingsEqual(Sparse, Full));
	Full.Add(Gamma, false);
	TestFalse(TEXT("a clear box differs from ticked"), MattekarModernBehaviours::SettingsEqual(Sparse, Full));
	MattekarModernBehaviours::OnSettingsChanged().Remove(Handle);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
