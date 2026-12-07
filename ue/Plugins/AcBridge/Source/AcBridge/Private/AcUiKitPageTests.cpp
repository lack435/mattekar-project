#include "Kit/AcUiPage.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// ADR 0046 P3 kit: UAcUiPage, a vellum page, built in a widget tree of its own.

// The page paints its ground in a rule edge, and its words by role: ink and muted ink follow the
// document group through a contrast toggle and a theme reload, even in a theme where the page's
// ink shares its colour with the HUD's muted text (which a colour match would take it for).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitPageRepaintTest,
	"Mattekar.UI.Kit.Page.RepaintsByRoleAcrossContrast",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitPageRepaintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> Original = AcUiTheme::GetShared();
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetHighContrastOverride(PriorOverride);
		AcUiTheme::Apply(Original);
	};
	const TSharedRef<const FAcUiResolvedTheme> Shared = AcUiTheme::Resolve(TEXT(
		"{\"schema\":\"mattekar.ui.theme\",\"version\":4,"
		"\"color\":{\"textMuted\":{\"normal\":\"#405060\",\"highContrast\":\"#a0b0c0\"}},"
		"\"document\":{\"ground\":{\"normal\":\"#e0d0b0\",\"highContrast\":\"#f8f0e0\"},"
		"\"ink\":{\"normal\":\"#405060\",\"highContrast\":\"#102030\"},"
		"\"inkMuted\":{\"normal\":\"#504030\",\"highContrast\":\"#302010\"},"
		"\"rule\":{\"normal\":\"#806040\",\"highContrast\":\"#604020\"}}}"), FString(), TEXT("shared.json"));
	AcUiTheme::Apply(Shared);
	AcUiPresentation::SetHighContrastOverride(false);

	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiPage* Page = Tree->ConstructWidget<UAcUiPage>(UAcUiPage::StaticClass(), TEXT("TestPage"));
	Tree->RootWidget = Page;
	UVerticalBox* Lines = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestLines"));
	Page->SetContent(Lines);
	UTextBlock* Ink = UAcUiPage::MakeText(*Tree, TEXT("TestInk"), FText::FromString(TEXT("Written")));
	UTextBlock* Muted = UAcUiPage::MakeText(*Tree, TEXT("TestMuted"), FText::FromString(TEXT("Caption")),
		AcTextStyle::EAcTextRole::Body, true);
	UBorder* Rule = Cast<UBorder>(UAcUiPage::MakeRule(*Tree, TEXT("TestRule")));
	if (!TestTrue(TEXT("the page's words and rule are built"), Ink && Muted && Rule))
	{
		return false;
	}
	Lines->AddChildToVerticalBox(Ink);
	Lines->AddChildToVerticalBox(Rule);
	Lines->AddChildToVerticalBox(Muted);
	Page->TakeWidget();
	ON_SCOPE_EXIT { Page->ReleaseSlateResources(true); };
	TestTrue(TEXT("the page passes the pointer through itself"),
		Page->GetVisibility() == ESlateVisibility::SelfHitTestInvisible);

	const auto Colour = [](const UTextBlock& Block) { return Block.GetColorAndOpacity().GetSpecifiedColor(); };
	const auto Expect = [this, Page, Ink, Muted, Rule, &Colour](const FAcUiResolvedTheme& Theme, bool bHighContrast,
		const TCHAR* When)
	{
		TestEqual(FString::Printf(TEXT("%s: the page is its ground"), When), Page->Background.TintColor.GetSpecifiedColor(),
			Theme.Get(TEXT("document.ground"), bHighContrast));
		TestEqual(FString::Printf(TEXT("%s: in a rule edge"), When), Page->Background.OutlineSettings.Color.GetSpecifiedColor(),
			Theme.Get(TEXT("document.rule"), bHighContrast));
		TestEqual(FString::Printf(TEXT("%s: its words are ink"), When), Colour(*Ink),
			Theme.Get(TEXT("document.ink"), bHighContrast));
		TestEqual(FString::Printf(TEXT("%s: its captions muted ink"), When), Colour(*Muted),
			Theme.Get(TEXT("document.inkMuted"), bHighContrast));
		TestEqual(FString::Printf(TEXT("%s: its rule is the rule"), When), Rule->GetBrushColor(),
			Theme.Get(TEXT("document.rule"), bHighContrast));
	};
	Expect(*Shared, false, TEXT("normal"));
	AcUiPresentation::SetHighContrastOverride(true);
	Expect(*Shared, true, TEXT("high contrast"));
	TestFalse(TEXT("the ink did not follow the HUD's muted text it shared a colour with"),
		Colour(*Ink).Equals(Shared->Get(TEXT("color.textMuted"), true), 0.001f));
	AcUiPresentation::SetHighContrastOverride(false);
	Expect(*Shared, false, TEXT("back to normal"));

	// A theme reload repaints the page and its words from the new document group.
	const TSharedRef<const FAcUiResolvedTheme> Other = AcUiTheme::Resolve(TEXT(
		"{\"schema\":\"mattekar.ui.theme\",\"version\":4,\"document\":{\"ground\":\"#c0b090\",\"ink\":\"#201008\","
		"\"inkMuted\":\"#403020\",\"rule\":\"#705030\"}}"), FString(), TEXT("other.json"));
	AcUiTheme::Apply(Other);
	Expect(*Other, false, TEXT("after a theme reload"));
	return true;
}

// A page's prose is set for the surface it sits on: a window's page (the HUD) a step larger than the
// HUD's own lore size, the pre-world's (the Shell) at the shell's lore size, as its lore always was.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitPageProseSurfaceTest,
	"Mattekar.UI.Kit.Page.ProseFollowsSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitPageProseSurfaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	const UTextBlock* Hud = UAcUiPage::MakeText(*Tree, TEXT("TestHudProse"), FText::FromString(TEXT("Lore")),
		AcTextStyle::EAcTextRole::Lore);
	const UTextBlock* Shell = UAcUiPage::MakeText(*Tree, TEXT("TestShellProse"), FText::FromString(TEXT("Lore")),
		AcTextStyle::EAcTextRole::Lore, false, true, AcTextStyle::EAcTextSurface::Shell);
	if (!TestTrue(TEXT("both are built"), Hud && Shell))
	{
		return false;
	}
	TestEqual(TEXT("the HUD's page prose keeps the page's size"), Hud->GetFont().Size,
		AcTextStyle::Font(AcTextStyle::EAcTextRole::Lore, AcTextStyle::EAcTextSurface::Hud, AcUiKitMetrics::PageProseSize).Size);
	TestEqual(TEXT("the shell's page prose is the shell's lore"), Shell->GetFont().Size,
		AcTextStyle::Font(AcTextStyle::EAcTextRole::Lore, AcTextStyle::EAcTextSurface::Shell).Size);
	TestNotEqual(TEXT("and the two differ"), Hud->GetFont().Size, Shell->GetFont().Size);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
