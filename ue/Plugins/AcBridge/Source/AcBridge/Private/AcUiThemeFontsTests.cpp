#include "AcUiThemeFonts.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcTextStyle.h"
#include "AcUiTheme.h"

#include "Fonts/CompositeFont.h"
#include "Fonts/FontCache.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
	using AcUiThemeFonts::ESlot;

	/** A digits-plus-word string, the kind of text the functional face sets mid-play. */
	const TCHAR* const ReferenceText = TEXT("Stamina 1234567890 / Pyreals");

	bool IsDefaultFont(const FSlateFontInfo& Info)
	{
		return Info.GetCompositeFont() == &FCoreStyle::GetDefaultFont().Get();
	}

	bool UsesComposite(const FSlateFontInfo& Info, const TSharedPtr<const FCompositeFont>& Composite)
	{
		return Composite.IsValid() && Info.GetCompositeFont() == Composite.Get();
	}

	float MeasureWidth(const FSlateFontInfo& Info)
	{
		const TSharedRef<FSlateFontMeasure> Measure =
			FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return static_cast<float>(Measure->Measure(ReferenceText, Info).X);
	}

	/** The file Slate would draw a codepoint from, for a font. */
	FString FileForCodepoint(const FSlateFontInfo& Info, UTF32CHAR Codepoint)
	{
		const TSharedRef<FSlateFontCache> Cache = FSlateApplication::Get().GetRenderer()->GetFontCache();
		float Scaling = 1.0f;
		return FPaths::ConvertRelativePathToFull(Cache->GetFontDataForCodepoint(Info, Codepoint, Scaling).GetFontFilename());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeFontsMissingFileTest,
	"Mattekar.UI.Theme.Fonts.MissingFileFallsBackToRoboto",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeFontsMissingFileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A fresh directory each run: a (face, directory) pair is built, and logged, once.
	const FString Missing = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NoFonts"), FGuid::NewGuid().ToString());
	AddExpectedMessage(TEXT("IMFellEnglishSC-Regular.ttf not found; face imFellEnglishSc renders in Roboto"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	TestFalse(TEXT("a face whose file is missing builds no composite"),
		AcUiThemeFonts::GetComposite(TEXT("imFellEnglishSc"), Missing).IsValid());
	const FAcUiThemeFaces Faces;
	const FSlateFontInfo Info = AcUiThemeFonts::MakeFont(Faces, ESlot::Display, 20.0f, 1.0f, TEXT("Regular"), 40, Missing);
	TestTrue(TEXT("and its text is set in Roboto"), IsDefaultFont(Info));
	TestEqual(TEXT("at the requested size"), Info.Size, 20.0f);
	TestEqual(TEXT("with the role's tracking"), Info.LetterSpacing, 40);
	TestTrue(TEXT("the shipped directory still resolves the face"),
		AcUiThemeFonts::GetComposite(TEXT("imFellEnglishSc"), AcUiThemeFonts::FontDirectory()).IsValid());
	TestFalse(TEXT("roboto has no composite of its own"),
		AcUiThemeFonts::GetComposite(TEXT("roboto"), AcUiThemeFonts::FontDirectory()).IsValid());

	// The default functional face (Fira Sans) missing: its text is Roboto at Roboto's size
	// scale, not Fira's.
	AddExpectedMessage(TEXT("face firaSans renders in Roboto"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1, false);
	FAcUiThemeFaces Scaled;
	Scaled.RobotoSizeScale = 1.0f;
	Scaled.FiraSansSizeScale = 1.5f;
	const FSlateFontInfo Functional = AcUiThemeFonts::MakeFont(Scaled, ESlot::Functional, 20.0f, 1.0f,
		TEXT("Regular"), 0, Missing);
	TestTrue(TEXT("a missing functional face is set in Roboto"), IsDefaultFont(Functional));
	TestEqual(TEXT("at Roboto's size scale"), Functional.Size, 20.0f);
	TestEqual(TEXT("while the shipped Fira Sans takes its own"), AcUiThemeFonts::MakeFont(Scaled, ESlot::Functional,
		20.0f, 1.0f, TEXT("Regular"), 0, AcUiThemeFonts::FontDirectory()).Size, 30.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeFontsSizeScaleTest,
	"Mattekar.UI.Theme.Fonts.SizeScaleIsFloatAndProportional",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeFontsSizeScaleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = AcUiThemeFonts::FontDirectory();
	FAcUiThemeFaces Plain;
	Plain.Functional = TEXT("firaSans");
	Plain.FiraSansSizeScale = 1.0f;
	FAcUiThemeFaces Scaled = Plain;
	Scaled.FiraSansSizeScale = 1.06f;

	// Sizes stay float: 10 x 0.75 x 1.06 is 7.95, clamped to the 8-point minimum only after
	// the multiply; 11 x 0.75 x 1.06 is 8.745, not 9.
	TestEqual(TEXT("size x Text Scale x sizeScale is not rounded"),
		AcUiThemeFonts::MakeFont(Scaled, ESlot::Functional, 11.0f, 0.75f, TEXT("Regular"), 0, Directory).Size,
		11.0f * 0.75f * 1.06f);
	TestEqual(TEXT("the 8-point minimum applies after the multiply"),
		AcUiThemeFonts::MakeFont(Scaled, ESlot::Functional, 10.0f, 0.75f, TEXT("Regular"), 0, Directory).Size, 8.0f);
	TestEqual(TEXT("sizeScale reaches only the functional face"),
		AcUiThemeFonts::MakeFont(Scaled, ESlot::Prose, 17.0f, 1.0f, TEXT("Regular"), 0, Directory).Size, 17.0f);

	// Measured at a large size: FreeType renders at whole pixel sizes (Slate rounds the final
	// size after DPI and UI Scale), so at 20 pt a 6% step is a 27 -> 28 px step, about 4%.
	const FSlateFontInfo Base = AcUiThemeFonts::MakeFont(Plain, ESlot::Functional, 60.0f, 1.0f, TEXT("Regular"), 0, Directory);
	const FSlateFontInfo Bigger = AcUiThemeFonts::MakeFont(Scaled, ESlot::Functional, 60.0f, 1.0f, TEXT("Regular"), 0, Directory);
	TestTrue(TEXT("the functional face is Fira"),
		UsesComposite(Base, AcUiThemeFonts::GetComposite(TEXT("firaSans"), Directory)));
	const float BaseWidth = MeasureWidth(Base);
	const float BiggerWidth = MeasureWidth(Bigger);
	if (TestTrue(TEXT("the reference text measures"), BaseWidth > 0.0f))
	{
		TestEqual(TEXT("sizeScale 1.06 widens the measured text by about 6%"), BiggerWidth / BaseWidth, 1.06f, 0.015f);
	}

	// The calibration input for face.firaSansSizeScale: how much wider Roboto sets the same
	// text at the same size (retuned by eye with `ac.Ui theme reload` after this).
	FAcUiThemeFaces Roboto;
	Roboto.Functional = TEXT("roboto");
	for (const float Points : {11.0f, 20.0f, 60.0f})
	{
		const float RobotoWidth = MeasureWidth(
			AcUiThemeFonts::MakeFont(Roboto, ESlot::Functional, Points, 1.0f, TEXT("Regular"), 0, Directory));
		const float FiraWidth = MeasureWidth(
			AcUiThemeFonts::MakeFont(Plain, ESlot::Functional, Points, 1.0f, TEXT("Regular"), 0, Directory));
		AddInfo(FString::Printf(TEXT("'%s' at %.0f pt: Roboto %.1f px, Fira Sans %.1f px, ratio %.3f"),
			ReferenceText, Points, RobotoWidth, FiraWidth, FiraWidth > 0.0f ? RobotoWidth / FiraWidth : 0.0f));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeFontsFloorTest,
	"Mattekar.UI.Theme.Fonts.DisplayFloorFallsBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeFontsFloorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = AcUiThemeFonts::FontDirectory();
	// Roboto as the functional face, so a fallen request is recognisably the engine font at
	// its plain size; the Fira case below covers the size compensation.
	FAcUiThemeFaces Faces;
	Faces.Functional = TEXT("roboto");
	const TSharedPtr<const FCompositeFont> Fell = AcUiThemeFonts::GetComposite(TEXT("imFellEnglishSc"), Directory);
	struct FCase
	{
		float Size;
		float TextScale;
		bool bDisplay;
	};
	// Tab (HUD 13) and WindowTitle (HUD 16) at the Text Scales a player can pick.
	const FCase Cases[] = {
		{13.0f, 1.0f, true},
		{13.0f, 0.75f, false},
		{16.0f, 0.75f, true},
		{15.0f, 0.75f, false},
		{11.0f, 1.0f, false},
		{12.0f, 1.0f, true},
	};
	for (const FCase& Case : Cases)
	{
		const FSlateFontInfo Info =
			AcUiThemeFonts::MakeFont(Faces, ESlot::Display, Case.Size, Case.TextScale, TEXT("Regular"), 30, Directory);
		const FString What = FString::Printf(TEXT("display %.0f pt at Text Scale %.2f"), Case.Size, Case.TextScale);
		if (Case.bDisplay)
		{
			TestTrue(What + TEXT(" is set in IM Fell"), UsesComposite(Info, Fell));
		}
		else
		{
			TestTrue(What + TEXT(" falls back to the functional face"), IsDefaultFont(Info));
		}
		TestEqual(What + TEXT(" keeps its size"), Info.Size, FMath::Max(8.0f, Case.Size * Case.TextScale));
		TestEqual(What + (Case.bDisplay ? TEXT(" keeps the display tracking") : TEXT(" drops the small-caps tracking")),
			Info.LetterSpacing, Case.bDisplay ? 30 : 0);
	}
	// The fallback takes the functional face's size compensation, as any functional text does.
	FAcUiThemeFaces Fira = Faces;
	Fira.Functional = TEXT("firaSans");
	Fira.FiraSansSizeScale = 1.1f;
	const FSlateFontInfo Fallen = AcUiThemeFonts::MakeFont(Fira, ESlot::Display, 13.0f, 0.75f, TEXT("Regular"), 30, Directory);
	TestTrue(TEXT("a fallen display request uses the theme's functional face"),
		UsesComposite(Fallen, AcUiThemeFonts::GetComposite(TEXT("firaSans"), Directory)));
	TestEqual(TEXT("with its sizeScale"), Fallen.Size, 13.0f * 0.75f * 1.1f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeFontsResolveTest,
	"Mattekar.UI.Theme.Fonts.CompositesResolveFromContentSlate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeFontsResolveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = AcUiThemeFonts::FontDirectory();
	struct FExpect
	{
		const TCHAR* Face;
		FName Weight;
		const TCHAR* File;
	};
	const FExpect Expected[] = {
		{TEXT("imFellEnglishSc"), TEXT("Regular"), TEXT("IMFellEnglishSC-Regular.ttf")},
		{TEXT("ebGaramond"), TEXT("Regular"), TEXT("EBGaramond[wght].ttf")},
		{TEXT("firaSans"), TEXT("Regular"), TEXT("FiraSans-Regular.ttf")},
		{TEXT("firaSans"), TEXT("Medium"), TEXT("FiraSans-Medium.ttf")},
		{TEXT("firaSans"), TEXT("Bold"), TEXT("FiraSans-Bold.ttf")},
		// A weight the face lacks resolves to its primary entry.
		{TEXT("imFellEnglishSc"), TEXT("Bold"), TEXT("IMFellEnglishSC-Regular.ttf")},
	};
	for (const FExpect& Row : Expected)
	{
		const TSharedPtr<const FCompositeFont> Composite = AcUiThemeFonts::GetComposite(Row.Face, Directory);
		if (!TestTrue(FString::Printf(TEXT("%s resolves from Content/Slate"), Row.Face), Composite.IsValid()))
		{
			continue;
		}
		const FSlateFontInfo Info(Composite, 16.0f, Row.Weight);
		const FString Drawn = FileForCodepoint(Info, TEXT('M'));
		const FString Want = FPaths::ConvertRelativePathToFull(FPaths::Combine(Directory, Row.File));
		TestTrue(FString::Printf(TEXT("%s %s draws 'M' from %s (got %s)"), Row.Face, *Row.Weight.ToString(),
			Row.File, *Drawn), FPaths::IsSamePath(Drawn, Want));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeFontsFallbackGlyphTest,
	"Mattekar.UI.Theme.Fonts.FallbackTypefaceDrawsMissingGlyphs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeFontsFallbackGlyphTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = AcUiThemeFonts::FontDirectory();
	const TSharedPtr<const FCompositeFont> Fell = AcUiThemeFonts::GetComposite(TEXT("imFellEnglishSc"), Directory);
	if (!TestTrue(TEXT("IM Fell resolves"), Fell.IsValid()))
	{
		return false;
	}
	const FCompositeFallbackFont& EngineFallback = FCoreStyle::GetDefaultFont()->FallbackTypeface;
	if (!TestTrue(TEXT("the engine default font has a fallback typeface"), EngineFallback.Typeface.Fonts.Num() > 0))
	{
		return false;
	}
	const FString FallbackFile = FPaths::ConvertRelativePathToFull(EngineFallback.Typeface.Fonts[0].Font.GetFontFilename());
	const FString FellFile = FPaths::ConvertRelativePathToFull(Fell->DefaultTypeface.Fonts[0].Font.GetFontFilename());
	const FSlateFontInfo Info(Fell, 16.0f, TEXT("Regular"));
	const TSharedRef<FSlateFontCache> Cache = FSlateApplication::Get().GetRenderer()->GetFontCache();
	// U+2192 RIGHTWARDS ARROW: IM Fell English SC has no arrows.
	const UTF32CHAR Arrow = 0x2192;
	const FString ArrowFile = FileForCodepoint(Info, Arrow);
	TestTrue(FString::Printf(TEXT("the arrow is drawn from the engine fallback (got %s)"), *ArrowFile),
		FPaths::IsSamePath(ArrowFile, FallbackFile));
	float Scaling = 1.0f;
	TestTrue(TEXT("and the fallback has the glyph"),
		Cache->CanLoadCodepoint(Cache->GetFontDataForCodepoint(Info, Arrow, Scaling), Arrow));
	TestTrue(TEXT("a letter is still drawn from IM Fell"), FPaths::IsSamePath(FileForCodepoint(Info, TEXT('A')), FellFile));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeFontsTokensTest,
	"Mattekar.UI.Theme.Fonts.FaceTokens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeFontsTokensTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The shipped file mirrors the C++ defaults, the missing-file fallback; Fira Sans is the
	// default functional face.
	const FAcUiThemeFaces Defaults;
	TestEqual(TEXT("the default functional face"), Defaults.Functional, FString(TEXT("firaSans")));
	const TSharedRef<const FAcUiResolvedTheme> Shipped = AcUiTheme::LoadFromDisk();
	TestEqual(TEXT("shipped face.display"), Shipped->Refs.Face.Display, Defaults.Display);
	TestEqual(TEXT("shipped face.prose"), Shipped->Refs.Face.Prose, Defaults.Prose);
	TestEqual(TEXT("shipped face.functional"), Shipped->Refs.Face.Functional, Defaults.Functional);
	TestEqual(TEXT("shipped face.robotoSizeScale"), Shipped->Refs.Face.RobotoSizeScale, Defaults.RobotoSizeScale);
	TestEqual(TEXT("shipped face.firaSansSizeScale"), Shipped->Refs.Face.FiraSansSizeScale, Defaults.FiraSansSizeScale);

	// Roboto stays selectable.
	const TSharedRef<const FAcUiResolvedTheme> Roboto = AcUiTheme::Resolve(TEXT(
		"{\"schema\":\"mattekar.ui.theme\",\"version\":1,"
		"\"face\":{\"functional\":\"roboto\",\"robotoSizeScale\":1.2}}"), FString(), TEXT("roboto.json"));
	TestEqual(TEXT("a face id applies"), Roboto->Refs.Face.Functional, FString(TEXT("roboto")));
	TestEqual(TEXT("a size scale applies"), Roboto->Refs.Face.FunctionalSizeScale(), 1.2f);
	TestEqual(TEXT("an unset face keeps its default"), Roboto->Refs.Face.Display, Defaults.Display);
	TestEqual(TEXT("nothing is rejected"), Roboto->Rejected.Num(), 0);

	AddExpectedMessage(TEXT("Theme: bad.json face.display 'comicSans' rejected: not a face for this slot"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: bad.json face.robotoSizeScale '3.0' rejected"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: bad.json face.prose '<not a string>' rejected"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: bad.json unknown key 'face.mono' ignored"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	const TSharedRef<const FAcUiResolvedTheme> Bad = AcUiTheme::Resolve(TEXT(
		"{\"schema\":\"mattekar.ui.theme\",\"version\":1,\"face\":{\"display\":\"comicSans\","
		"\"robotoSizeScale\":3.0,\"prose\":7,\"mono\":\"roboto\",\"functional\":\"roboto\"}}"),
		FString(), TEXT("bad.json"));
	TestEqual(TEXT("an unknown face keeps the default"), Bad->Refs.Face.Display, Defaults.Display);
	TestEqual(TEXT("an out-of-range scale keeps the default"), Bad->Refs.Face.RobotoSizeScale, Defaults.RobotoSizeScale);
	TestEqual(TEXT("a non-string face keeps the default"), Bad->Refs.Face.Prose, Defaults.Prose);
	TestEqual(TEXT("a good field beside them applies"), Bad->Refs.Face.Functional, FString(TEXT("roboto")));
	TestEqual(TEXT("three are rejected"), Bad->Rejected.Num(), 3);

	// Small caps never reach a runtime name: the prose slot sets character names (Identity)
	// and the functional slot sets HUD titles (creature and player names), so neither takes
	// the small-caps face, and a serif face stays out of the functional slot.
	AddExpectedMessage(TEXT("Theme: caps.json face.prose 'imFellEnglishSc' rejected: not a face for this slot"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Theme: caps.json face.functional 'imFellEnglishSc' rejected: not a face for this slot"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	const TSharedRef<const FAcUiResolvedTheme> Caps = AcUiTheme::Resolve(TEXT(
		"{\"schema\":\"mattekar.ui.theme\",\"version\":1,"
		"\"face\":{\"prose\":\"imFellEnglishSc\",\"functional\":\"imFellEnglishSc\"}}"),
		FString(), TEXT("caps.json"));
	TestEqual(TEXT("small caps in the prose slot keeps the default"), Caps->Refs.Face.Prose, Defaults.Prose);
	TestEqual(TEXT("small caps in the functional slot keeps the default"), Caps->Refs.Face.Functional,
		Defaults.Functional);
	AddExpectedMessage(TEXT("Theme: serif.json face.functional 'ebGaramond' rejected: not a face for this slot"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	const TSharedRef<const FAcUiResolvedTheme> Serif = AcUiTheme::Resolve(TEXT(
		"{\"schema\":\"mattekar.ui.theme\",\"version\":1,"
		"\"face\":{\"functional\":\"ebGaramond\",\"prose\":\"firaSans\",\"display\":\"ebGaramond\"}}"),
		FString(), TEXT("serif.json"));
	TestEqual(TEXT("a serif functional face keeps the default"), Serif->Refs.Face.Functional, Defaults.Functional);
	TestEqual(TEXT("a sans prose face applies"), Serif->Refs.Face.Prose, FString(TEXT("firaSans")));
	TestEqual(TEXT("any shipped face may be the display face"), Serif->Refs.Face.Display, FString(TEXT("ebGaramond")));

	// And the roles that carry runtime names never resolve to the small-caps composite, with
	// that theme in effect.
	const TSharedPtr<const FCompositeFont> Fell =
		AcUiThemeFonts::GetComposite(TEXT("imFellEnglishSc"), AcUiThemeFonts::FontDirectory());
	const TSharedRef<const FAcUiResolvedTheme> Original = AcUiTheme::GetShared();
	AcUiTheme::Apply(Caps);
	TestFalse(TEXT("a character name (Identity, Shell) is not in small caps"), UsesComposite(
		AcTextStyle::Font(AcTextStyle::EAcTextRole::Identity, AcTextStyle::EAcTextSurface::Shell), Fell));
	TestFalse(TEXT("a HUD title (a creature or player name) is not in small caps"), UsesComposite(
		AcTextStyle::Font(AcTextStyle::EAcTextRole::Title, AcTextStyle::EAcTextSurface::Hud), Fell));
	TestFalse(TEXT("a HUD heading is not in small caps"), UsesComposite(
		AcTextStyle::Font(AcTextStyle::EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Hud), Fell));
	AcUiTheme::Apply(Original);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
