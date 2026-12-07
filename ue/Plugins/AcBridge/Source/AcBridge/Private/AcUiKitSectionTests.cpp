#include "Kit/AcUiSection.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiContrastTestHelpers.h"
#include "AcUiKitConformance.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// ADR 0046 P3 kit: UAcUiSection, built in a widget tree of its own (tooling reaches its header by
// a qualified name there).

// A section starts expanded. Its header is a quiet kit button that never takes the keyboard,
// reached as <Section>/Header. The window restores a state with no event; a header click (or
// Toggle) flips it and says so once, with the section's payload. Collapsed, its content takes no
// room. The header reads "Trained (1,234), expanded" and follows the state, and its words and
// chevron read on the panel and on the pointer's plate in both variants. It paints as a heading,
// not another row (#2532): the title in horn, as the Settings headings, over a horn rule that
// reads on the panel and stands out from a list row's edge, drawn under the header collapsed too.
// Nothing in it is a conformance finding.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSectionExpandCollapseTest,
	"Mattekar.UI.Kit.Section.ExpandCollapseEvent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSectionExpandCollapseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiContrastTest::Contrast;
	using AcUiContrastTest::FSrgb;
	using AcUiContrastTest::Over;

	// The paint, with no panel opacity override, in both variants.
	IConsoleVariable* PanelOpacity = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.PanelOpacity"));
	const float PlayerPanelOpacity = PanelOpacity != nullptr ? PanelOpacity->GetFloat() : -1.0f;
	ON_SCOPE_EXIT
	{
		if (PanelOpacity != nullptr)
		{
			PanelOpacity->Set(PlayerPanelOpacity, ECVF_SetByConsole);
		}
	};
	if (PanelOpacity != nullptr)
	{
		PanelOpacity->Set(-1.0f, ECVF_SetByConsole);
	}
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		const AcUiKitStyle::FSectionPaint Paint = AcUiKitStyle::ResolveSection(bHighContrast);
		TestEqual(FString::Printf(TEXT("%s: the chevron is horn"), Variant), Paint.Glyph,
			Theme->Get(TEXT("color.accent"), bHighContrast));
		TestEqual(FString::Printf(TEXT("%s: the title is horn, as a Settings heading"), Variant), Paint.Title,
			Theme->Get(TEXT("color.accent"), bHighContrast));
		FLinearColor ExpectedRule = Theme->Get(TEXT("color.accent"), bHighContrast);
		ExpectedRule.A *= AcUiKitMetrics::SectionRuleAlpha;
		TestEqual(FString::Printf(TEXT("%s: the rule is horn"), Variant), Paint.Rule, ExpectedRule);
		TestEqual(FString::Printf(TEXT("%s: the count is muted"), Variant), Paint.Count,
			Theme->Get(TEXT("color.textMuted"), bHighContrast));
		const FSrgb Panel = Over(FSrgb(), Theme->Get(TEXT("color.panel"), bHighContrast));
		const FSrgb Hovered = Over(Panel,
			AcUiKitStyle::ResolveButton(EAcUiButtonRole::Ghost, bHighContrast).HoverFill);
		const double RuleRatio = Contrast(Over(Panel, Paint.Rule), Panel);
		TestTrue(FString::Printf(TEXT("%s: the rule is %.2f:1 on the panel (needs 3.0)"), Variant, RuleRatio),
			RuleRatio >= 3.0);
		const double RowEdgeRatio = Contrast(Over(Panel, Theme->Get(TEXT("button.edge"), bHighContrast)), Panel);
		TestTrue(FString::Printf(TEXT("%s: the rule (%.2f:1) stands out from a list row's edge (%.2f:1)"), Variant,
			RuleRatio, RowEdgeRatio), RuleRatio > RowEdgeRatio);
		for (const TPair<const TCHAR*, FSrgb>& Ground : {TPair<const TCHAR*, FSrgb>(TEXT("the panel"), Panel),
			TPair<const TCHAR*, FSrgb>(TEXT("the pointer's plate"), Hovered)})
		{
			const struct
			{
				const TCHAR* What;
				FLinearColor Color;
				double Needs;
			} Marks[] = {
				{TEXT("title"), Paint.Title, 4.5}, {TEXT("count"), Paint.Count, 4.5}, {TEXT("chevron"), Paint.Glyph, 3.0},
			};
			for (const auto& Mark : Marks)
			{
				const double Ratio = Contrast(Over(Ground.Value, Mark.Color), Ground.Value);
				TestTrue(FString::Printf(TEXT("%s: the %s is %.2f:1 on %s (needs %.1f)"), Variant, Mark.What, Ratio,
					Ground.Key, Mark.Needs), Ratio >= Mark.Needs);
			}
		}
	}

	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UVerticalBox* Root = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestRoot"));
	Tree->RootWidget = Root;
	UAcUiSection* Section = Tree->ConstructWidget<UAcUiSection>(UAcUiSection::StaticClass(), TEXT("TestSection"));
	Root->AddChildToVerticalBox(Section);
	UVerticalBox* Rows = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestSectionRows"));
	Section->AddChild(Rows);
	Section->SetTitle(FText::FromString(TEXT("Trained")));
	Section->SetCount(1234);
	FAcUiPayload Payload;
	Payload.Key = TEXT("Skills.Trained");
	Section->SetPayload(Payload);
	const TSharedRef<SWidget> SectionSlate = Section->TakeWidget();
	ON_SCOPE_EXIT { Section->ReleaseSlateResources(true); };

	TestTrue(TEXT("a section starts expanded"), Section->IsExpanded() && Section->IsContentShown());
	UAcUiButton* Header = Section->GetHeaderButton();
	if (!TestNotNull(TEXT("its header is a kit button"), Header))
	{
		return false;
	}
	TestTrue(TEXT("a quiet one that never takes the keyboard"),
		Header->GetRole() == EAcUiButtonRole::Ghost && !Header->GetIsFocusable());
	TestTrue(TEXT("reached as <Section>/Header"),
		AcUiKitChrome::Resolve(*Tree, nullptr, TEXT("TestSection/Header")) == Header);
	TestEqual(TEXT("it reads the title, the grouped count and the state"), Header->GetAccessibleLabel().ToString(),
		FString(TEXT("Trained (1,234), expanded")));

	int32 Events = 0;
	bool bLastExpanded = false;
	FName LastKey;
	Section->OnSectionExpansionChanged().AddLambda(
		[&Events, &bLastExpanded, &LastKey](UAcUiSection&, bool bExpanded, const FAcUiPayload& Carried)
		{
			++Events;
			bLastExpanded = bExpanded;
			LastKey = Carried.Key;
		});
	const auto ContentShown = [Rows]()
	{
		const TSharedPtr<SWidget> Slate = Rows->GetCachedWidget();
		const TSharedPtr<SWidget> Box = Slate.IsValid() ? Slate->GetParentWidget() : nullptr;
		return Box.IsValid() && Box->GetVisibility() != EVisibility::Collapsed;
	};
	TestTrue(TEXT("the content is shown"), ContentShown());

	Section->SetExpanded(false);
	TestFalse(TEXT("SetExpanded(false) collapses the content"), ContentShown() || Section->IsContentShown());
	{
		// Collapsed, the section is its header and the rule under it.
		const TSharedPtr<SWidget> HeaderSlate = Header->GetCachedWidget();
		if (HeaderSlate.IsValid())
		{
			SectionSlate->SlatePrepass(1.0f);
			const double HeaderHeight = HeaderSlate->GetDesiredSize().Y;
			const double CollapsedHeight = SectionSlate->GetDesiredSize().Y;
			const double RuleRoom = AcUiKitMetrics::SectionRuleGap + AcUiKitMetrics::SectionRuleThickness;
			TestTrue(FString::Printf(TEXT("collapsed, the rule still ends the header (%.1f = %.1f + %.1f)"),
				CollapsedHeight, HeaderHeight, RuleRoom), FMath::IsNearlyEqual(CollapsedHeight, HeaderHeight + RuleRoom, 0.5));
		}
		else
		{
			AddError(TEXT("the header has a Slate widget"));
		}
	}
	TestEqual(TEXT("with no event (the window restores a state)"), Events, 0);
	TestEqual(TEXT("and the header follows it"), Header->GetAccessibleLabel().ToString(),
		FString(TEXT("Trained (1,234), collapsed")));

	Header->OnClicked.Broadcast();
	TestTrue(TEXT("a header click expands it"), Section->IsExpanded() && ContentShown());
	TestTrue(TEXT("and says so once, with the payload"), Events == 1 && bLastExpanded &&
		LastKey == FName(TEXT("Skills.Trained")));
	Section->Toggle();
	TestTrue(TEXT("Toggle collapses it and says so"), !Section->IsExpanded() && Events == 2 && !bLastExpanded);

	Section->SetCount(-1);
	TestEqual(TEXT("a count of -1 shows none"), Header->GetAccessibleLabel().ToString(),
		FString(TEXT("Trained, collapsed")));

	int32 Controls = 0;
	Section->ForEachKitControl([&Controls](UWidget&) { ++Controls; });
	TestEqual(TEXT("the section lists its header for audio and conformance"), Controls, 1);
	bool bWalked = false;
	AcUiKitChrome::ForEachWidgetAndKitControl(*Tree, [&bWalked, Header](UWidget& Widget)
	{
		bWalked |= &Widget == Header;
	});
	TestTrue(TEXT("the tree walk reaches the header"), bWalked);
	TArray<AcUiKitConformance::FFinding> Findings;
	AcUiKitConformance::CheckTree(*Tree, Findings);
	for (const AcUiKitConformance::FFinding& Finding : Findings)
	{
		AddError(FString::Printf(TEXT("%s: %s"), *Finding.Widget, *Finding.Rule.ToString()));
	}
	TestEqual(TEXT("a section and its header are no conformance finding"), Findings.Num(), 0);
	return true;
}

// A section taken out of its panel and added back while its Slate tree is still held (a window that
// rebuilds its content from inside the header's own click: the click's widget path holds the tree,
// and TakeWidget reuses it) still expands, collapses and shows content added to it afterwards
// (P3-22: the Character sheet's skills stayed hidden under an expanded header).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSectionReaddedWhileHeldTest,
	"Mattekar.UI.Kit.Section.ReaddedWhileHeld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSectionReaddedWhileHeldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UVerticalBox* Root = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestRoot"));
	Tree->RootWidget = Root;
	UAcUiSection* Section = Tree->ConstructWidget<UAcUiSection>(UAcUiSection::StaticClass(), TEXT("TestSection"));
	Root->AddChildToVerticalBox(Section);
	UVerticalBox* Rows = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestSectionRows"));
	Section->AddChild(Rows);
	Section->SetTitle(FText::FromString(TEXT("Trained")));
	const auto AddRow = [Tree, Rows](const TCHAR* Words)
	{
		UTextBlock* Text = Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		Text->SetText(FText::FromString(Words));
		Rows->AddChildToVerticalBox(Text);
	};
	AddRow(TEXT("Arcane Lore"));
	const TSharedRef<SWidget> RootSlate = Root->TakeWidget();
	ON_SCOPE_EXIT { Section->ReleaseSlateResources(true); };
	const auto Height = [&RootSlate, Section]()
	{
		RootSlate->SlatePrepass(1.0f);
		const TSharedPtr<SWidget> Slate = Section->GetCachedWidget();
		return Slate.IsValid() ? Slate->GetDesiredSize().Y : 0.0;
	};
	const double Expanded = Height();
	for (const bool bExpand : {false, true})
	{
		{
			// The click's widget path holds the section's tree while the window takes it out and adds it back.
			const TSharedPtr<SWidget> EventPath = Section->GetCachedWidget();
			Root->RemoveChild(Section);
			Rows->ClearChildren();
			Section->SetExpanded(bExpand);
			Root->AddChildToVerticalBox(Section);
			if (bExpand)
			{
				AddRow(TEXT("Arcane Lore"));
				AddRow(TEXT("Mana Conversion"));
			}
		}
		const double Now = Height();
		if (bExpand)
		{
			TestTrue(FString::Printf(TEXT("expanded again, it shows the rows added after (%.1f, one row was %.1f)"), Now,
				Expanded), Now > Expanded);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("collapsed, it takes the header's room (%.1f of %.1f)"), Now, Expanded),
				Now > 0.0 && Now < Expanded);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
