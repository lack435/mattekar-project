#include "AcLightingPresets.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// #1965: the lighting menu's presets over its console variables. The tests use cvars of their own,
// so they never move the live look.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLightingPresetsRoundTripTest,
	"Mattekar.Lighting.Presets.SaveParseApplyReset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLightingPresetsRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLightingPresets;
	IConsoleManager& Console = IConsoleManager::Get();
	const TCHAR* const NameA = TEXT("ac.test.LightingPresetA");
	const TCHAR* const NameB = TEXT("ac.test.LightingPresetB");
	const TCHAR* const NameForce = TEXT("ac.weather.ForceLightingPresetTest");
	IConsoleVariable* A = Console.RegisterConsoleVariable(NameA, 1.0f, TEXT("test"));
	IConsoleVariable* B = Console.RegisterConsoleVariable(NameB, 0, TEXT("test"));
	IConsoleVariable* Force = Console.RegisterConsoleVariable(NameForce, -1.0f, TEXT("test"));
	ON_SCOPE_EXIT
	{
		Console.UnregisterConsoleObject(NameA, false);
		Console.UnregisterConsoleObject(NameB, false);
		Console.UnregisterConsoleObject(NameForce, false);
	};
	if (!TestTrue(TEXT("test cvars registered"), A && B && Force))
	{
		return false;
	}
	const TArray<FString> Names = {NameA, NameB, NameForce};

	// A project setting or code sets A below the console; the menu sees that as its baseline.
	A->Set(4.0f, ECVF_SetByCode);
	FBaselines Baselines;
	Baselines.Observe(Names);
	TestFalse(TEXT("a value no console set is not changed"), IsChanged(*A));
	TestTrue(TEXT("a test override is recognised"), IsTestOverride(NameForce));
	TestFalse(TEXT("a look cvar is not a test override"), IsTestOverride(NameA));

	A->Set(2.5f, ECVF_SetByConsole);
	Force->Set(0.25f, ECVF_SetByConsole);
	TestTrue(TEXT("a console-set value is changed"), IsChanged(*A));
	TestEqual(TEXT("save lists only the changed look values, with the baseline as the default"),
		Format(Names, Baselines, false), FString(TEXT("ac.test.LightingPresetA 2.5 ; default 4\n")));
	TestTrue(TEXT("test overrides are saved only when asked for"),
		Format(Names, Baselines, true).Contains(TEXT("ac.weather.ForceLightingPresetTest 0.25 ; default -1")));

	const FParsed Parsed = Parse(TEXT(
		"; saved by hand\n"
		"\n"
		"# a note\n"
		"ac.test.LightingPresetA 3 ; default 4\n"
		"AC.TEST.LIGHTINGPRESETB\t7\n"
		"ac.weather.ForceLightingPresetTest 0.5\n"
		"ac.test.NotInTheMenu 1\n"
		"ac.test.LightingPresetB\n"), Names);
	TestEqual(TEXT("comments, blank lines and a line without a value are skipped"), Parsed.Values.Num(), 3);
	TestEqual(TEXT("a name matches whatever its case"), Parsed.Values[1].Key, FString(NameB));
	TestEqual(TEXT("a tab separates the value"), Parsed.Values[1].Value, FString(TEXT("7")));
	TestEqual(TEXT("an unknown name is reported"), Parsed.Unknown, TArray<FString>{TEXT("ac.test.NotInTheMenu")});
	TestEqual(TEXT("the line without a value is counted"), Parsed.Malformed, 1);

	// The console's display form (what typing a cvar's name prints) loads as its value.
	const FParsed Dump = Parse(TEXT(
		"ac.test.LightingPresetA = \"1.25\"      LastSetBy: Console\n"
		"ac.test.LightingPresetB = 3 LastSetBy: Code\n"
		"ac.test.LightingPresetA = \"\"\n"), Names);
	TestEqual(TEXT("both display lines read"), Dump.Values.Num(), 2);
	TestEqual(TEXT("a quoted display value is unquoted"), Dump.Values[0].Value, FString(TEXT("1.25")));
	TestEqual(TEXT("the LastSetBy note is not part of the value"), Dump.Values[1].Value, FString(TEXT("3")));
	TestEqual(TEXT("an empty quoted value is malformed"), Dump.Malformed, 1);

	// Load: the preset is the whole look, so what it does not list goes back to its baseline, and
	// the test overrides are left as they are.
	B->Set(9, ECVF_SetByConsole);
	const FParsed JustA = Parse(TEXT("ac.test.LightingPresetA 3\n"), Names);
	TestEqual(TEXT("load sets the preset's value"), Apply(JustA, Names), 1);
	TestEqual(TEXT("A takes the preset's value"), A->GetFloat(), 3.0f);
	TestTrue(TEXT("and shows as changed"), IsChanged(*A));
	TestEqual(TEXT("B, not in the preset, is back at its baseline"), B->GetInt(), 0);
	TestFalse(TEXT("and no longer changed"), IsChanged(*B));
	TestEqual(TEXT("a test override is not touched by a load"), Force->GetFloat(), 0.25f);
	TestEqual(TEXT("a test override in a preset is not applied"), Apply(Parsed, Names), 2);
	TestEqual(TEXT("so the override keeps its value"), Force->GetFloat(), 0.25f);

	// Reset returns to what set it before the console, not the constructed default.
	TestEqual(TEXT("reset all leaves test overrides unless asked"), ResetAll(Names, false), 2);
	TestEqual(TEXT("A is back at its code value"), A->GetFloat(), 4.0f);
	TestFalse(TEXT("and not changed"), IsChanged(*A));
	TestEqual(TEXT("the override is still set"), Force->GetFloat(), 0.25f);
	TestEqual(TEXT("reset all with test overrides resets it"), ResetAll(Names, true), 1);
	TestEqual(TEXT("the override is back at its default"), Force->GetFloat(), -1.0f);
	TestEqual(TEXT("nothing changed saves nothing"), Format(Names, Baselines, true), FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLightingPresetsFilesTest,
	"Mattekar.Lighting.Presets.Files",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLightingPresetsFilesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLightingPresets;
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("LightingPresets"));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	TestEqual(TEXT("a name keeps letters, digits, spaces, - and _"),
		SafePresetName(TEXT("../Night_look-2: moody!")), FString(TEXT("Night_look-2 moody")));
	TestFalse(TEXT("a name with nothing usable is refused"), SavePreset(Directory, TEXT("../:"), TEXT("x 1\n")));
	TestTrue(TEXT("no presets yet"), ListPresets(Directory).IsEmpty());
	const FString Text = TEXT("ac.ExposureEV 1.5 ; default 0\n");
	TestTrue(TEXT("a preset saves"), SavePreset(Directory, TEXT("Dusk: warm"), Text));
	TestEqual(TEXT("it lists by its safe name"), ListPresets(Directory), TArray<FString>{TEXT("Dusk warm")});
	FString Loaded;
	TestTrue(TEXT("it loads by that name"), LoadPreset(Directory, TEXT("Dusk warm"), Loaded));
	TestEqual(TEXT("with the text it was saved with"), Loaded, Text);
	TestFalse(TEXT("a missing preset does not load"), LoadPreset(Directory, TEXT("Dawn"), Loaded));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLightingPresetsTableTest,
	"Mattekar.Lighting.Presets.EveryRowIsARegisteredCVar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLightingPresetsTableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLightingPresets;
	TSet<FString> Seen;
	for (const FSection& Section : Sections())
	{
		TestTrue(FString::Printf(TEXT("section %s has rows"), Section.Title), Section.Rows.Num() > 0);
		for (const FRow& Row : Section.Rows)
		{
			// A renamed or removed cvar would leave a dead row and a preset line that cannot load.
			TestNotNull(FString::Printf(TEXT("%s is registered"), Row.Name),
				IConsoleManager::Get().FindConsoleVariable(Row.Name));
			bool bAlreadySeen = false;
			Seen.Add(Row.Name, &bAlreadySeen);
			TestFalse(FString::Printf(TEXT("%s is listed once"), Row.Name), bAlreadySeen);
			TestTrue(FString::Printf(TEXT("%s has a drag span"), Row.Name), Row.Kind == ERowKind::Check || Row.Max > Row.Min);
		}
	}
	TestEqual(TEXT("RowNames covers every row"), RowNames().Num(), Seen.Num());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
