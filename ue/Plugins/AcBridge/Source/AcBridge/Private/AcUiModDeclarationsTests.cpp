#include "AcUiModDeclarations.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"

static AcUiModDeclarations::FDeclaration MakeDeclaration(const TCHAR* Name, int32 MinVersion,
	TArray<FString> WidgetClasses)
{
	AcUiModDeclarations::FDeclaration Declaration;
	Declaration.ModName = Name;
	Declaration.MinUiModelVersion = MinVersion;
	Declaration.WidgetClasses = MoveTemp(WidgetClasses);
	return Declaration;
}

// Mods in the order given (FindInstalled sorts by name), each in its own order, then the explicit
// list; a path declared or listed twice is kept once, at its first place; a mod that needs a newer
// UI model contributes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModDeclarationsMergeTest,
	"Mattekar.UI.Mods.Declarations.MergeOrderDuplicatesAndVersion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiModDeclarationsMergeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiModDeclarations::FDeclaration;
	const TArray<FDeclaration> Declarations = {
		MakeDeclaration(TEXT("Alpha"), 14, {TEXT("/Alpha/A2.A2_C"), TEXT("/Alpha/A1.A1_C")}),
		MakeDeclaration(TEXT("Future"), 99, {TEXT("/Future/F.F_C")}),
		MakeDeclaration(TEXT("Zulu"), 0, {TEXT("/Zulu/Z.Z_C"), TEXT("/alpha/a1.A1_C")}),
	};
	const TArray<FString> Explicit = {TEXT("/Dev/D.D_C"), TEXT("/Zulu/Z.Z_C")};

	AddExpectedMessage(TEXT("UI mod Future needs UI model v99 (this build has v14); its widget classes are left out"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Exact, 1, false);
	const TArray<FString> Merged = AcUiModDeclarations::Merge(Declarations, &FDeclaration::WidgetClasses,
		Explicit, 14, TEXT("widget classes"));

	const TArray<FString> Expected = {
		TEXT("/Alpha/A2.A2_C"), TEXT("/Alpha/A1.A1_C"), TEXT("/Zulu/Z.Z_C"), TEXT("/Dev/D.D_C")};
	TestEqual(TEXT("mods in order, then the explicit list, each path once"), Merged, Expected);

	// A mod with nothing in this list is not warned about, whatever version it needs.
	const TArray<FString> Overlays = AcUiModDeclarations::Merge(Declarations, &FDeclaration::ThemeOverlays,
		{}, 14, TEXT("theme overlays"));
	TestEqual(TEXT("no overlays declared, none merged"), Overlays.Num(), 0);
	return true;
}

// The in-repo sample lives in ue/Mods and declares itself, but the editor leaves a Mods/ plugin
// to the developer's explicit lists (ADR 0050 section 3), so PIE does not always show it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModDeclarationsEditorSampleTest,
	"Mattekar.UI.Mods.Declarations.EditorLeavesTheSampleOut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiModDeclarationsEditorSampleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The declaration itself is readable from the plugin's config branch, so leaving it out is the
	// editor rule, not a missing file.
	const FConfigFile* Config = GConfig->FindConfigFileWithBaseName(FName(TEXT("AcSampleUiMod")));
	if (!TestNotNull(TEXT("the sample's config branch is loaded"), Config))
	{
		return false;
	}
	TArray<FString> Declared;
	Config->GetArray(TEXT("UiMod"), TEXT("WidgetClasses"), Declared);
	TestTrue(TEXT("the sample declares its widget"), Declared.Num() > 0);
	for (const AcUiModDeclarations::FDeclaration& Declaration : AcUiModDeclarations::FindInstalled())
	{
		TestNotEqual(TEXT("the in-repo sample does not self-register"), Declaration.ModName,
			FString(TEXT("AcSampleUiMod")));
	}
	return true;
}

#endif
