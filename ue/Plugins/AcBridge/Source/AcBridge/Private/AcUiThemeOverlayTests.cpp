#include "AcUiThemeOverlay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiThemeEvents.h"
#include "AcUiThemeOverlays.h"
#include "AcUiThemeSettings.h"

#include "Dom/JsonObject.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"

namespace AcUiThemeOverlayTests
{
	/** A theme file under the overlays: it sets color.accent and color.text, and nothing else (all readable). */
	const TCHAR* const BaseTheme = TEXT(
		"{\"schema\":\"mattekar.ui.theme\",\"version\":4,"
		"\"color\":{\"accent\":\"#ddccbb\",\"text\":{\"normal\":\"#eeeeee\",\"highContrast\":\"#ffffff\"}}}");

	UAcUiThemeOverlay* MakeOverlay(const TCHAR* Name)
	{
		return NewObject<UAcUiThemeOverlay>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiThemeOverlay::StaticClass(), FName(Name)));
	}

	void SetColor(UAcUiThemeOverlay& Overlay, const TCHAR* Token, const TCHAR* Normal, const TCHAR* HighContrast)
	{
		FAcUiThemeOverlayColor& Color = Overlay.Colors.Add(FName(Token));
		Color.Normal = Normal;
		Color.HighContrast = HighContrast;
	}

	TSharedRef<const FAcUiResolvedTheme> Merge(std::initializer_list<const UAcUiThemeOverlay*> Overlays)
	{
		return AcUiTheme::Resolve(BaseTheme, FString(), TEXT("test.json"),
			TConstArrayView<const UAcUiThemeOverlay*>(Overlays.begin(), static_cast<int32>(Overlays.size())));
	}

	/** The winning source of Token's variant. */
	FString SourceOf(const FAcUiResolvedTheme& Theme, const TCHAR* Token, bool bHighContrast)
	{
		const FAcUiTokenSources* Sources = Theme.ColorSources.Find(Token);
		return Sources == nullptr ? FString() : (bHighContrast ? Sources->HighContrast : Sources->Normal);
	}

	FLinearColor Hex(const TCHAR* Text)
	{
		return FLinearColor(FColor::FromHex(Text));
	}
}

// Values merge per token and variant: the built-in defaults, then theme.json, then each overlay in
// list order (the last wins); every value names the layer it won from.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlayMergeOrderTest,
	"Mattekar.UI.Theme.Overlay.MergeOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlayMergeOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	UAcUiThemeOverlay* First = MakeOverlay(TEXT("FirstOverlay"));
	SetColor(*First, TEXT("color.accent"), TEXT("#ffaaaa"), TEXT("#ffaaaa"));
	SetColor(*First, TEXT("color.info"), TEXT("#aaffaa"), TEXT("#bbffbb"));
	UAcUiThemeOverlay* Second = MakeOverlay(TEXT("SecondOverlay"));
	SetColor(*Second, TEXT("color.accent"), TEXT("#aaaaff"), TEXT("#bbbbff"));

	const TSharedRef<const FAcUiResolvedTheme> Theme = Merge({First, Second});
	TestEqual(TEXT("the last overlay wins a token both set"), Theme->Get(TEXT("color.accent"), false), Hex(TEXT("aaaaff")));
	TestEqual(TEXT("in each variant"), Theme->Get(TEXT("color.accent"), true), Hex(TEXT("bbbbff")));
	TestEqual(TEXT("and names itself"), SourceOf(*Theme, TEXT("color.accent"), false), Second->GetPathName());
	TestEqual(TEXT("a token only the first sets is the first's"), Theme->Get(TEXT("color.info"), true), Hex(TEXT("bbffbb")));
	TestEqual(TEXT("named so"), SourceOf(*Theme, TEXT("color.info"), true), First->GetPathName());
	TestEqual(TEXT("a token only the file sets is the file's"), SourceOf(*Theme, TEXT("color.text"), false),
		FString(TEXT("test.json")));
	TestEqual(TEXT("and one nothing sets is built-in"), SourceOf(*Theme, TEXT("color.lore"), false),
		FString(TEXT("built-in")));
	TestTrue(TEXT("the overlays are listed in merge order"), Theme->Overlays.Num() == 2 &&
		Theme->Overlays[0] == First->GetPathName() && Theme->Overlays[1] == Second->GetPathName());
	TestEqual(TEXT("nothing was rejected"), Theme->Rejected.Num(), 0);

	const TSharedRef<const FAcUiResolvedTheme> Reversed = Merge({Second, First});
	TestEqual(TEXT("reversed, the other overlay wins"), Reversed->Get(TEXT("color.accent"), false), Hex(TEXT("ffaaaa")));

	const TSharedPtr<FJsonObject> Accent = AcUiTheme::ToJson(*Theme)->GetObjectField(TEXT("tokens"))
		->GetObjectField(TEXT("color.accent"));
	TestEqual(TEXT("the dump shows each variant's source"),
		Accent->GetObjectField(TEXT("normal"))->GetStringField(TEXT("source")), Second->GetPathName());
	return true;
}

// A value an overlay gets wrong is rejected for that token alone, tagged with the overlay; the value
// beneath it stays and the overlay's other values still apply.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlayRejectionTest,
	"Mattekar.UI.Theme.Overlay.PerFieldRejectionTagged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlayRejectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	UAcUiThemeOverlay* Overlay = MakeOverlay(TEXT("BadOverlay"));
	SetColor(*Overlay, TEXT("color.accent"), TEXT("#zzzzzz"), TEXT("#ccddee"));
	SetColor(*Overlay, TEXT("color.info"), TEXT("#aaffaa"), TEXT(""));
	AddExpectedMessage(FString::Printf(TEXT("Theme: %s color.accent (normal) '#zzzzzz' rejected"),
		*Overlay->GetPathName()), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);

	const TSharedRef<const FAcUiResolvedTheme> Theme = Merge({Overlay});
	TestEqual(TEXT("the rejected variant keeps the file's value"), Theme->Get(TEXT("color.accent"), false),
		Hex(TEXT("ddccbb")));
	TestEqual(TEXT("named as the file's"), SourceOf(*Theme, TEXT("color.accent"), false), FString(TEXT("test.json")));
	TestEqual(TEXT("the same token's other variant still applies"), Theme->Get(TEXT("color.accent"), true),
		Hex(TEXT("ccddee")));
	TestEqual(TEXT("and the overlay's other tokens"), Theme->Get(TEXT("color.info"), false), Hex(TEXT("aaffaa")));
	TestTrue(TEXT("the rejection is tagged with the overlay"), Theme->Rejected.Contains(
		FString::Printf(TEXT("color.accent (normal) [%s]"), *Overlay->GetPathName())));
	TestEqual(TEXT("and it is the only one"), Theme->Rejected.Num(), 1);
	return true;
}

// An empty variant sets nothing: the value beneath it (the file's, or the built-in) stays.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlayUnsetVariantTest,
	"Mattekar.UI.Theme.Overlay.UnsetVariantKeepsBase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlayUnsetVariantTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	UAcUiThemeOverlay* Overlay = MakeOverlay(TEXT("NormalOnly"));
	SetColor(*Overlay, TEXT("color.text"), TEXT("#dddddd"), TEXT(""));
	SetColor(*Overlay, TEXT("color.lore"), TEXT(""), TEXT("#fefefe"));
	const TSharedRef<const FAcUiResolvedTheme> Base = Merge({});
	const TSharedRef<const FAcUiResolvedTheme> Theme = Merge({Overlay});
	TestEqual(TEXT("the set variant applies"), Theme->Get(TEXT("color.text"), false), Hex(TEXT("dddddd")));
	TestEqual(TEXT("the empty one keeps the file's"), Theme->Get(TEXT("color.text"), true), Hex(TEXT("ffffff")));
	TestEqual(TEXT("named as the file's"), SourceOf(*Theme, TEXT("color.text"), true), FString(TEXT("test.json")));
	TestEqual(TEXT("an empty variant over a built-in keeps the built-in"), Theme->Get(TEXT("color.lore"), false),
		Base->Get(TEXT("color.lore"), false));
	TestEqual(TEXT("and its set variant applies"), Theme->Get(TEXT("color.lore"), true), Hex(TEXT("fefefe")));
	TestEqual(TEXT("an empty variant is not a rejection"), Theme->Rejected.Num(), 0);
	return true;
}

// An overlay written for a later schema loads the tokens this build knows and only notes the rest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlayNewerVersionTest,
	"Mattekar.UI.Theme.Overlay.HigherVersionLoadsKnownKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlayNewerVersionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	UAcUiThemeOverlay* Overlay = MakeOverlay(TEXT("LaterOverlay"));
	Overlay->SchemaVersion = AcUiTheme::SchemaVersion + 3;
	SetColor(*Overlay, TEXT("color.accent"), TEXT("#abcdef"), TEXT("#abcdef"));
	SetColor(*Overlay, TEXT("color.later"), TEXT("#010101"), TEXT("#010101"));
	Overlay->Faces.Add(TEXT("face.mono"), TEXT("firaSans"));
	AddExpectedMessage(FString::Printf(TEXT("Theme: overlay %s is schema version %d"), *Overlay->GetPathName(),
		Overlay->SchemaVersion), ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("unknown token 'color.later' ignored"), ELogVerbosity::Display,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("unknown key 'face.mono' ignored"), ELogVerbosity::Display,
		EAutomationExpectedMessageFlags::Contains, 1, false);

	const TSharedRef<const FAcUiResolvedTheme> Theme = Merge({Overlay});
	TestEqual(TEXT("a known token applies"), Theme->Get(TEXT("color.accent"), false), Hex(TEXT("abcdef")));
	TestEqual(TEXT("an unknown one is not a rejection"), Theme->Rejected.Num(), 0);

	UAcUiThemeOverlay* Invalid = MakeOverlay(TEXT("NoVersion"));
	Invalid->SchemaVersion = 0;
	SetColor(*Invalid, TEXT("color.accent"), TEXT("#abcdef"), TEXT("#abcdef"));
	AddExpectedMessage(TEXT("has schema version 0; it needs 1 or more"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	const TSharedRef<const FAcUiResolvedTheme> Skipped = Merge({Invalid});
	TestEqual(TEXT("an overlay with no version is left out"), Skipped->Get(TEXT("color.accent"), false),
		Hex(TEXT("ddccbb")));
	TestEqual(TEXT("and tagged"), Skipped->Rejected.Num(), 1);
	return true;
}

// ac.Ui.PanelOpacity still has the last word on the panel's alpha, over an overlay's panel.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlayPanelOpacityTest,
	"Mattekar.UI.Theme.Overlay.PanelOpacityStillWins",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlayPanelOpacityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.PanelOpacity"));
	if (!TestNotNull(TEXT("ac.Ui.PanelOpacity exists"), Variable))
	{
		return false;
	}
	const float PlayerValue = Variable->GetFloat();
	ON_SCOPE_EXIT
	{
		Variable->Set(PlayerValue, ECVF_SetByConsole);
		AcUiTheme::Reload();
	};
	UAcUiThemeOverlay* Overlay = MakeOverlay(TEXT("PanelOverlay"));
	// The shipped panel colours at another alpha, so only the alpha is in question.
	SetColor(*Overlay, TEXT("color.panel"), TEXT("#2a2017@0.95"), TEXT("#0d0a07@0.98"));
	Variable->Set(0.8f, ECVF_SetByConsole);
	AcUiTheme::Apply(Merge({Overlay}));
	const FLinearColor Panel = AcUiTheme::Get().Get(TEXT("color.panel"), false);
	TestEqual(TEXT("the overlay's colour"), FLinearColor(Panel.R, Panel.G, Panel.B, 1.0f), Hex(TEXT("2a2017")));
	TestTrue(TEXT("at the console variable's alpha"), FMath::IsNearlyEqual(Panel.A, 0.8f));
	TestTrue(TEXT("in both variants"), FMath::IsNearlyEqual(AcUiTheme::Get().Get(TEXT("color.panel"), true).A, 0.8f));
	return true;
}

// A face an overlay names must be one this build ships, for its slot: a mod cannot bring a typeface.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlayFaceTest,
	"Mattekar.UI.Theme.Overlay.FaceLimitedToShipped",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlayFaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	UAcUiThemeOverlay* Overlay = MakeOverlay(TEXT("FaceOverlay"));
	Overlay->Faces.Add(TEXT("face.display"), TEXT("comicSans"));
	Overlay->Faces.Add(TEXT("face.functional"), TEXT("imFellEnglishSc"));
	Overlay->Faces.Add(TEXT("face.prose"), TEXT("firaSans"));
	Overlay->Faces.Add(TEXT("face.firaSansSizeScale"), TEXT("1.2"));
	Overlay->Faces.Add(TEXT("face.robotoSizeScale"), TEXT("big"));
	for (const TCHAR* Expected : {TEXT("face.display 'comicSans' rejected"),
		TEXT("face.functional 'imFellEnglishSc' rejected"), TEXT("face.robotoSizeScale '<not a number>' rejected")})
	{
		AddExpectedMessage(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	}
	const TSharedRef<const FAcUiResolvedTheme> Base = Merge({});
	const TSharedRef<const FAcUiResolvedTheme> Theme = Merge({Overlay});
	TestEqual(TEXT("a face this build does not ship is rejected"), Theme->Refs.Face.Display, Base->Refs.Face.Display);
	TestEqual(TEXT("so is a shipped face outside its slot"), Theme->Refs.Face.Functional, Base->Refs.Face.Functional);
	TestEqual(TEXT("a shipped face in its slot applies"), Theme->Refs.Face.Prose, FString(TEXT("firaSans")));
	TestTrue(TEXT("and a size scale written as a number"), FMath::IsNearlyEqual(Theme->Refs.Face.FiraSansSizeScale, 1.2f));
	TestEqual(TEXT("named as the overlay's"), Theme->FaceSources.FindRef(TEXT("face.prose")), Overlay->GetPathName());
	TestTrue(TEXT("each rejection is tagged"), Theme->Rejected.Contains(
		FString::Printf(TEXT("face.display [%s]"), *Overlay->GetPathName())));
	TestEqual(TEXT("three were rejected"), Theme->Rejected.Num(), 3);
	return true;
}

// A legibility shortfall an overlay causes is a warning naming it, never a rejection: the value applies.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlayLegibilityTest,
	"Mattekar.UI.Theme.Overlay.LegibilityWarnsOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlayLegibilityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	UAcUiThemeOverlay* Overlay = MakeOverlay(TEXT("DarkText"));
	SetColor(*Overlay, TEXT("color.textMuted"), TEXT("#2a2017"), TEXT(""));
	AddExpectedMessage(TEXT("Theme: legibility: color.textMuted (normal) on color.panel"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	// The same dark mark is lost on a toggled button's plate too (the Map's Follow crosshair).
	AddExpectedMessage(TEXT("Theme: legibility: color.textMuted (normal) on color.accentPlate"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	const TSharedRef<const FAcUiResolvedTheme> Theme = Merge({Overlay});
	TestEqual(TEXT("the unreadable value still applies"), Theme->Get(TEXT("color.textMuted"), false), Hex(TEXT("2a2017")));
	TestEqual(TEXT("it is not a rejection"), Theme->Rejected.Num(), 0);
	const FString OverlayTag = FString::Printf(TEXT("[%s]"), *Overlay->GetPathName());
	TestTrue(TEXT("it is a warning naming the overlay, one per ground it is lost on"), Theme->Warnings.Num() == 2 &&
		Theme->Warnings.ContainsByPredicate([](const FString& Entry)
			{ return Entry.StartsWith(TEXT("color.textMuted (normal) on color.panel")); }) &&
		Theme->Warnings.ContainsByPredicate([](const FString& Entry)
			{ return Entry.StartsWith(TEXT("color.textMuted (normal) on color.accentPlate")); }) &&
		!Theme->Warnings.ContainsByPredicate([&OverlayTag](const FString& Entry) { return !Entry.EndsWith(OverlayTag); }));
	TestEqual(TEXT("a theme with no overlay is not checked"), Merge({})->Warnings.Num(), 0);

	// Beyond text: a vital meter's fill that vanishes into its track is warned about too.
	UAcUiThemeOverlay* Meter = MakeOverlay(TEXT("DarkMana"));
	SetColor(*Meter, TEXT("meter.mana"), TEXT(""), TEXT("#1a140e"));
	AddExpectedMessage(TEXT("Theme: legibility: meter.mana (highContrast) on control.trackFill"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	const TSharedRef<const FAcUiResolvedTheme> Meters = Merge({Meter});
	TestTrue(TEXT("a meter lost in its track is a warning"), Meters->Warnings.Num() == 1 &&
		Meters->Warnings[0].StartsWith(TEXT("meter.mana (highContrast) on control.trackFill")));

	// And a toggled button's hover edge lost on its plate.
	UAcUiThemeOverlay* Hover = MakeOverlay(TEXT("DarkHoverEdge"));
	SetColor(*Hover, TEXT("color.accentStrong"), TEXT("#5c4521"), TEXT(""));
	AddExpectedMessage(TEXT("Theme: legibility: color.accentStrong (normal) on color.accentPlate"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: legibility: color.accentStrong (normal) on color.panel"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	const TSharedRef<const FAcUiResolvedTheme> Edges = Merge({Hover});
	TestTrue(TEXT("a toggled hover edge lost on its plate is a warning"), Edges->Warnings.ContainsByPredicate(
		[](const FString& Entry) { return Entry.StartsWith(TEXT("color.accentStrong (normal) on color.accentPlate")); }));

	// And a row ground the selection plate no longer stands out from, in high contrast.
	UAcUiThemeOverlay* Inset = MakeOverlay(TEXT("SelectionInset"));
	SetColor(*Inset, TEXT("color.panelInset"), TEXT(""), TEXT("#57421f"));
	AddExpectedMessage(TEXT("Theme: legibility: "), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0,
		false);
	const TSharedRef<const FAcUiResolvedTheme> Rows = Merge({Inset});
	TestTrue(TEXT("a selection plate lost on the row ground is a warning"), Rows->Warnings.ContainsByPredicate(
		[](const FString& Entry) { return Entry.StartsWith(TEXT("color.selection (highContrast) on color.panelInset")); }));
	return true;
}

// The settings list is read at the explicit load point (a reload), not while resolving; a listed
// path that is not an overlay is left out and tagged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlaySettingsTest,
	"Mattekar.UI.Theme.Overlay.SettingsListRead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlaySettingsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	UAcUiThemeSettings* Settings = GetMutableDefault<UAcUiThemeSettings>();
	const TArray<FSoftObjectPath> Saved = Settings->ThemeOverlays;
	ON_SCOPE_EXIT
	{
		Settings->ThemeOverlays = Saved;
		AcUiThemeOverlays::Load();
	};
	UAcUiThemeOverlay* Overlay = MakeOverlay(TEXT("ListedOverlay"));
	SetColor(*Overlay, TEXT("color.info"), TEXT("#aaffaa"), TEXT("#aaffaa"));
	// Any object that is not an overlay: a spare settings object will do.
	UObject* NotAnOverlay = NewObject<UAcUiThemeSettings>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiThemeSettings::StaticClass(), TEXT("NotAnOverlay")));
	Settings->ThemeOverlays = {FSoftObjectPath(Overlay), FSoftObjectPath(NotAnOverlay)};
	TestFalse(TEXT("before the load point the list is not in effect"), AcUiThemeOverlays::Get().Contains(Overlay));
	AddExpectedMessage(TEXT("is of class AcUiThemeSettings, not UAcUiThemeOverlay"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	AcUiThemeOverlays::Load();
	TestTrue(TEXT("the load point reads the list"), AcUiThemeOverlays::Get().Contains(Overlay));
	TestEqual(TEXT("and records what it could not use"), AcUiThemeOverlays::GetLoadProblems().Num(), 1);
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::LoadFromDisk();
	TestTrue(TEXT("the theme merges it"), Theme->Overlays.Contains(Overlay->GetPathName()) &&
		SourceOf(*Theme, TEXT("color.info"), false) == Overlay->GetPathName());
	TestTrue(TEXT("and tags the one that did not load"), Theme->Rejected.ContainsByPredicate(
		[](const FString& Entry) { return Entry.Contains(TEXT("not UAcUiThemeOverlay")); }));
	return true;
}

// ac.UiMods 0 leaves the settings list out, as it does the mod widgets.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlayUiModsTest,
	"Mattekar.UI.Theme.Overlay.DisabledByUiMods",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlayUiModsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	IConsoleVariable* UiMods = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.UiMods"));
	if (!TestNotNull(TEXT("ac.UiMods exists"), UiMods))
	{
		return false;
	}
	UAcUiThemeSettings* Settings = GetMutableDefault<UAcUiThemeSettings>();
	const TArray<FSoftObjectPath> Saved = Settings->ThemeOverlays;
	const int32 SavedMods = UiMods->GetInt();
	ON_SCOPE_EXIT
	{
		UiMods->Set(SavedMods, ECVF_SetByConsole);
		Settings->ThemeOverlays = Saved;
		AcUiThemeOverlays::Load();
	};
	UAcUiThemeOverlay* Overlay = MakeOverlay(TEXT("ModOverlay"));
	Settings->ThemeOverlays = {FSoftObjectPath(Overlay)};
	UiMods->Set(0, ECVF_SetByConsole);
	AddExpectedMessage(TEXT("ac.UiMods is 0; 1 listed overlay(s) left out"), ELogVerbosity::Display,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	AcUiThemeOverlays::Load();
	TestFalse(TEXT("ac.UiMods 0 leaves the list out"), AcUiThemeOverlays::Get().Contains(Overlay));
	TestFalse(TEXT("and the dump says mods are off"),
		AcUiTheme::ToJson(*AcUiTheme::LoadFromDisk())->GetBoolField(TEXT("mods_enabled")));
	UiMods->Set(1, ECVF_SetByConsole);
	AcUiThemeOverlays::Load();
	TestTrue(TEXT("ac.UiMods 1 lets it in"), AcUiThemeOverlays::Get().Contains(Overlay));
	return true;
}

// A null entry in the settings list is reported, not silently dropped, while the overlays around
// it still load (the mod declarations merge skips empty paths, so Load reports them first).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlayNullListedPathTest,
	"Mattekar.UI.Theme.Overlay.NullListedPathReported",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlayNullListedPathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	UAcUiThemeSettings* Settings = GetMutableDefault<UAcUiThemeSettings>();
	const TArray<FSoftObjectPath> Saved = Settings->ThemeOverlays;
	ON_SCOPE_EXIT
	{
		Settings->ThemeOverlays = Saved;
		AcUiThemeOverlays::Load();
	};
	UAcUiThemeOverlay* Overlay = MakeOverlay(TEXT("BesideNull"));
	Settings->ThemeOverlays = {FSoftObjectPath(), FSoftObjectPath(Overlay)};
	AddExpectedMessage(TEXT(": empty path; left out"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	AcUiThemeOverlays::Load();
	TestTrue(TEXT("the null entry is reported"),
		AcUiThemeOverlays::GetLoadProblems().ContainsByPredicate([](const FString& Problem)
		{
			return Problem.EndsWith(TEXT(": empty path"));
		}));
	TestTrue(TEXT("the listed overlay beside it still loads"), AcUiThemeOverlays::Get().Contains(Overlay));
	return true;
}

// The sample mod's overlay (an authoring reference, not listed in shipped config) loads, merges with
// nothing rejected, and keeps the shipped legibility rules.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeOverlaySampleTest,
	"Mattekar.UI.Theme.Overlay.SampleAssetLoadsAndMerges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeOverlaySampleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiThemeOverlayTests;
	const FSoftObjectPath Path(TEXT("/AcSampleUiMod/UI/DA_AcSampleThemeOverlay.DA_AcSampleThemeOverlay"));
	const UAcUiThemeOverlay* Sample = Cast<UAcUiThemeOverlay>(Path.TryLoad());
	if (!TestNotNull(TEXT("the sample overlay loads"), Sample))
	{
		return false;
	}
	TestTrue(TEXT("it is not in the shipped list"),
		!GetDefault<UAcUiThemeSettings>()->ThemeOverlays.Contains(Path));
	const TSharedRef<const FAcUiResolvedTheme> Shipped = AcUiTheme::LoadFromDisk();
	FString ThemeJson;
	FString PaletteJson;
	const FString Directory = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Mattekar/UI/Theme"));
	FFileHelper::LoadFileToString(ThemeJson, *FPaths::Combine(Directory, TEXT("theme.json")));
	FFileHelper::LoadFileToString(PaletteJson, *FPaths::Combine(Directory, TEXT("codex_palette.json")));
	const TArray<const UAcUiThemeOverlay*> Overlays = {Sample};
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::Resolve(ThemeJson, PaletteJson,
		TEXT("theme.json"), Overlays);
	TestEqual(TEXT("nothing in it is rejected"), Theme->Rejected.Num(), 0);
	TestEqual(TEXT("and it keeps the legibility rules"), Theme->Warnings.Num(), 0);
	TestEqual(TEXT("it recolours the accent"), SourceOf(*Theme, TEXT("color.accent"), true), Path.GetAssetPathString());
	TestNotEqual(TEXT("away from the shipped one"), Theme->Get(TEXT("color.accent"), false),
		Shipped->Get(TEXT("color.accent"), false));
	TestEqual(TEXT("and leaves the rest"), Theme->Get(TEXT("color.text"), false), Shipped->Get(TEXT("color.text"), false));
	return true;
}

// OnThemeChanged fires after every repaint: a theme applied, and a High Contrast or Text Scale change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeChangedEventTest,
	"Mattekar.UI.Theme.ThemeChangedEventFires",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeChangedEventTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiThemeEvents* Events = UAcUiThemeEvents::Get();
	if (!TestNotNull(TEXT("the theme events subsystem is up"), Events))
	{
		return false;
	}
	ON_SCOPE_EXIT { AcUiPresentation::ClearSessionOverride(); };
	const int32 Before = Events->GetChangeCount();
	AcUiTheme::Apply(AcUiTheme::GetShared());
	TestEqual(TEXT("applying a theme fires it"), Events->GetChangeCount(), Before + 1);
	AcUiPresentation::SetHighContrastOverride(!AcUiPresentation::IsHighContrast());
	TestEqual(TEXT("so does a High Contrast change"), Events->GetChangeCount(), Before + 2);
	AcUiPresentation::SetTextScaleOverride(AcUiPresentation::GetTextScale() > 1.2f ? 1.0f : 1.25f);
	TestEqual(TEXT("and a Text Scale change"), Events->GetChangeCount(), Before + 3);
	AcUiPresentation::SetTextScaleOverride(AcUiPresentation::GetTextScaleOverride());
	TestEqual(TEXT("but not a setting that changed nothing"), Events->GetChangeCount(), Before + 3);

	// A listener that reloads on every change is told twice (its own change folds into one more
	// broadcast) and never called back into, so it cannot loop.
	int32 Told = 0;
	const FDelegateHandle Handle = Events->OnThemeChangedNative().AddLambda([&Told]()
	{
		++Told;
		AcUiTheme::Apply(AcUiTheme::GetShared());
	});
	ON_SCOPE_EXIT { Events->OnThemeChangedNative().Remove(Handle); };
	const int32 BeforeReload = Events->GetChangeCount();
	AcUiTheme::Apply(AcUiTheme::GetShared());
	TestEqual(TEXT("a reloading listener is told twice"), Told, 2);
	TestEqual(TEXT("and every change is counted"), Events->GetChangeCount(), BeforeReload + 3);
	return true;
}

#endif
