#include "AcTextStyle.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// #8845: ACUI high contrast gives color.text and color.accentStrong the same RGB. A legacy (MakeText) block keeps the
// palette role it was painted in through that ambiguous snapshot, so a Body label never turns into a gold accent on a
// later theme, and a caller's accent or custom tint is not lost.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTextStylePaletteRoleRoundTripTest,
	"Mattekar.UI.TextStyle.PaletteRoleSurvivesContrastRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTextStylePaletteRoleRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcTextStyle::Color;
	using AcTextStyle::EAcPaletteRole;
	using AcTextStyle::EAcTextRole;
	using AcTextStyle::EAcTextSurface;

	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	if (!TestNotNull(TEXT("ac.Ui.Style exists"), Forced))
	{
		return false;
	}
	const int32 ForcedBefore = Forced->GetInt();
	const EConsoleVariableFlags ForcedSetBy = static_cast<EConsoleVariableFlags>(Forced->GetFlags() & ECVF_SetByMask);
	const TOptional<EAcUiStyle> StyleBefore = AcUiPresentation::GetUiStyleOverride();
	const TOptional<bool> ContrastBefore = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetHighContrastOverride(ContrastBefore);
		Forced->Set(ForcedBefore, ForcedSetBy);
		AcUiPresentation::SetUiStyleOverride(StyleBefore);
		AcUiTheme::Reload();
	};
	Forced->Set(-1, ForcedSetBy);
	AcUiPresentation::SetHighContrastOverride(false);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiTheme::Reload();
	if (AcUiPresentation::GetUiStyle() != EAcUiStyle::Acui)
	{
		AddWarning(TEXT("The ACUI theme is not available here; nothing to check."));
		return true;
	}
	if (!TestEqual(TEXT("ACUI high contrast shares the text and accentStrong RGB (the ambiguity under test)"),
		AcTextStyle::PaletteColor(EAcPaletteRole::Text, true),
		AcTextStyle::PaletteColor(EAcPaletteRole::AccentStrong, true)))
	{
		return false;
	}

	TStrongObjectPtr<UWidgetTree> Tree(NewObject<UWidgetTree>(GetTransientPackage()));
	TArray<TStrongObjectPtr<UTextBlock>> Keep;
	const auto Make = [&Tree, &Keep](const TCHAR* Name)
	{
		UTextBlock* Block = AcTextStyle::MakeText(Tree.Get(), FName(Name), FText::FromString(Name), EAcTextRole::Body,
			EAcTextSurface::Hud);
		Keep.Emplace(Block);
		return Block;
	};

	// Built in normal contrast: an ordinary label, a label its caller made the strong accent, the same through the
	// role registration, a half-alpha label, and a custom tint no role has.
	UTextBlock* Body = Make(TEXT("Body"));
	UTextBlock* Accent = Make(TEXT("AccentStrong"));
	Accent->SetColorAndOpacity(FSlateColor(Color(EAcPaletteRole::AccentStrong)));
	UTextBlock* Registered = Make(TEXT("Registered"));
	AcTextStyle::RegisterTextColor(Registered, EAcPaletteRole::AccentStrong);
	UTextBlock* Faded = Make(TEXT("Faded"));
	Faded->SetColorAndOpacity(FSlateColor(Color(EAcPaletteRole::Text, 0.5f)));
	UTextBlock* Tinted = Make(TEXT("Tinted"));
	const FLinearColor Custom(0.21f, 0.47f, 0.93f, 0.8f);
	Tinted->SetColorAndOpacity(FSlateColor(Custom));

	const auto ColorOf = [](const UTextBlock* Block) { return Block->GetColorAndOpacity().GetSpecifiedColor(); };
	TArray<UTextBlock*> BuiltInHighContrast;
	const auto Expect = [&](const FString& Step)
	{
		UTextBlock* Fresh = Make(*FString::Printf(TEXT("Fresh%d"), Keep.Num()));
		TestEqual(Step + TEXT(": a fresh Body label is the text colour"), ColorOf(Fresh), Color(EAcPaletteRole::Text));
		TestEqual(Step + TEXT(": the Body label matches a fresh one"), ColorOf(Body), ColorOf(Fresh));
		TestEqual(Step + TEXT(": the caller's strong accent stays the strong accent"), ColorOf(Accent),
			Color(EAcPaletteRole::AccentStrong));
		TestEqual(Step + TEXT(": the registered strong accent stays the strong accent"), ColorOf(Registered),
			Color(EAcPaletteRole::AccentStrong));
		TestEqual(Step + TEXT(": the half-alpha label keeps its role and alpha"), ColorOf(Faded),
			Color(EAcPaletteRole::Text, 0.5f));
		TestEqual(Step + TEXT(": the custom tint is left alone"), ColorOf(Tinted), Custom);
		for (UTextBlock* Block : BuiltInHighContrast)
		{
			TestEqual(Step + TEXT(": a label built in high contrast is the text colour"), ColorOf(Block),
				Color(EAcPaletteRole::Text));
		}
	};

	Expect(TEXT("ACUI"));
	AcUiPresentation::SetHighContrastOverride(true);
	Expect(TEXT("ACUI high contrast"));

	// A window opened while in high contrast: its Body label is painted white, as the strong accent is.
	BuiltInHighContrast.Add(Make(TEXT("HighContrastBody")));
	UTextBlock* HighContrastRegistered = Make(TEXT("HighContrastRegistered"));
	AcTextStyle::RegisterTextColor(HighContrastRegistered, EAcPaletteRole::AccentStrong);

	AcUiPresentation::SetHighContrastOverride(false);
	Expect(TEXT("ACUI after high contrast"));
	TestEqual(TEXT("ACUI after high contrast: the strong accent registered in high contrast is gold"),
		ColorOf(HighContrastRegistered), Color(EAcPaletteRole::AccentStrong));
	TestNotEqual(TEXT("ACUI after high contrast: text and the strong accent differ again"),
		Color(EAcPaletteRole::Text), Color(EAcPaletteRole::AccentStrong));

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	Expect(TEXT("Mattekar"));
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	Expect(TEXT("Classic"));

	// Recoloured by its caller after the round trip: the new colour's role is taken up and kept.
	Body->SetColorAndOpacity(FSlateColor(Color(EAcPaletteRole::Positive)));
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiPresentation::SetHighContrastOverride(true);
	AcUiPresentation::SetHighContrastOverride(false);
	TestEqual(TEXT("A label recoloured to positive by its caller stays positive"), ColorOf(Body),
		Color(EAcPaletteRole::Positive));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
