#include "Kit/AcUiStateBlock.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiContrastTestHelpers.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/VerticalBox.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P3 kit: UAcUiStateBlock, built in a widget tree of its own (tooling reaches its action
// by a qualified name there).

// Each kind colours its title (and the rule over it) by its meaning: Empty body text, Loading
// muted, Unavailable the warning colour, Error the negative colour; the detail is muted. Each
// reads at 4.5:1 on the panel in both variants. An action is the block's own kit button
// (<Block>/Action): a click carries its payload, and an empty label hides it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitStateBlockKindsTest,
	"Mattekar.UI.Kit.StateBlock.Kinds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitStateBlockKindsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiContrastTest::Contrast;
	using AcUiContrastTest::FSrgb;
	using AcUiContrastTest::Over;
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
	struct FKindCase
	{
		EAcUiStateKind Kind;
		const TCHAR* Name;
		const TCHAR* TitleToken;
	};
	const FKindCase Kinds[] = {
		{EAcUiStateKind::Empty, TEXT("Empty"), TEXT("color.text")},
		{EAcUiStateKind::Loading, TEXT("Loading"), TEXT("color.textMuted")},
		{EAcUiStateKind::Unavailable, TEXT("Unavailable"), TEXT("color.warning")},
		{EAcUiStateKind::Error, TEXT("Error"), TEXT("color.negative")},
	};
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		const FSrgb Panel = Over(FSrgb(), Theme->Get(TEXT("color.panel"), bHighContrast));
		for (const FKindCase& Case : Kinds)
		{
			const AcUiKitStyle::FStateBlockPaint Paint = AcUiKitStyle::ResolveStateBlock(Case.Kind, bHighContrast);
			TestEqual(FString::Printf(TEXT("%s %s: the title is %s"), Variant, Case.Name, Case.TitleToken), Paint.Title,
				Theme->Get(Case.TitleToken, bHighContrast));
			TestEqual(FString::Printf(TEXT("%s %s: the detail is muted"), Variant, Case.Name), Paint.Detail,
				Theme->Get(TEXT("color.textMuted"), bHighContrast));
			for (const TPair<const TCHAR*, FLinearColor>& Line : {TPair<const TCHAR*, FLinearColor>(TEXT("title"), Paint.Title),
				TPair<const TCHAR*, FLinearColor>(TEXT("detail"), Paint.Detail)})
			{
				const double Ratio = Contrast(Over(Panel, Line.Value), Panel);
				TestTrue(FString::Printf(TEXT("%s %s: the %s is %.2f:1 on the panel (needs 4.5)"), Variant, Case.Name,
					Line.Key, Ratio), Ratio >= 4.5);
			}
		}
	}

	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UVerticalBox* Root = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestRoot"));
	Tree->RootWidget = Root;
	UAcUiStateBlock* Block = Tree->ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("TestState"));
	Root->AddChildToVerticalBox(Block);
	Block->SetState(EAcUiStateKind::Empty, FText::FromString(TEXT("No learned spells")),
		FText::FromString(TEXT("Spells you learn appear here.")));
	Block->TakeWidget();
	ON_SCOPE_EXIT { Block->ReleaseSlateResources(true); };
	TestTrue(TEXT("the block keeps its state"), Block->GetKind() == EAcUiStateKind::Empty &&
		Block->GetTitle().ToString() == TEXT("No learned spells") &&
		Block->GetDetail().ToString() == TEXT("Spells you learn appear here."));
	TestTrue(TEXT("and passes the pointer through itself"),
		Block->GetVisibility() == ESlateVisibility::SelfHitTestInvisible);
	int32 Controls = 0;
	Block->ForEachKitControl([&Controls](UWidget&) { ++Controls; });
	TestEqual(TEXT("with no action it owns no control"), Controls, 0);

	FAcUiPayload Payload;
	Payload.Key = TEXT("ClearFilters");
	Block->SetAction(FText::FromString(TEXT("Clear search and filters")), Payload);
	UAcUiButton* Action = Block->GetActionButton();
	if (!TestNotNull(TEXT("an action is a kit button"), Action))
	{
		return false;
	}
	TestTrue(TEXT("shown, Secondary, and not focusable"), Action->IsVisible() &&
		Action->GetRole() == EAcUiButtonRole::Secondary && !Action->GetIsFocusable());
	TestEqual(TEXT("with its label"), Action->GetLabel().ToString(), FString(TEXT("Clear search and filters")));
	TestTrue(TEXT("reached as <Block>/Action"), AcUiKitChrome::Resolve(*Tree, nullptr, TEXT("TestState/Action")) == Action);
	Controls = 0;
	Block->ForEachKitControl([&Controls](UWidget&) { ++Controls; });
	TestEqual(TEXT("the block lists its action for audio and conformance"), Controls, 1);
	int32 Clicks = 0;
	FAcUiPayload Delivered;
	Block->OnPayloadActionClicked().AddLambda([&Clicks, &Delivered](UAcUiStateBlock&, const FAcUiPayload& Carried)
	{
		++Clicks;
		Delivered = Carried;
	});
	Action->OnClicked.Broadcast();
	TestTrue(TEXT("a click carries the action's payload once"), Clicks == 1 && Delivered.Key == Payload.Key);

	Block->SetState(EAcUiStateKind::Unavailable, FText::FromString(TEXT("Magic is unavailable")), FText::GetEmpty());
	Block->SetAction(FText::GetEmpty(), FAcUiPayload());
	TestFalse(TEXT("an empty label hides the action"), Action->IsVisible());
	TestTrue(TEXT("and the kind changes with the state"), Block->GetKind() == EAcUiStateKind::Unavailable &&
		Block->GetDetail().IsEmpty());
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted wrap check is skipped"));
		return true;
	}

	// Painted 500 units wide, a long detail wraps across the block's width (less its padding),
	// not into a narrow column.
	const FString Long = TEXT("Your spellbook could not be read. It will show again with the next update, "
		"so there is nothing to do but wait a moment.");
	Block->SetState(EAcUiStateKind::Error, FText::FromString(TEXT("Magic is unavailable")), FText::FromString(Long));
	FHudLayoutTestViewport Viewport;
	Viewport.Layer->AddSlot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		[
			SNew(SBox)
			.WidthOverride(500.0f)
			[
				Block->TakeWidget()
			]
		];
	for (int32 Frame = 0; Frame < 4; ++Frame)
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(800, 600));
	}
	TArray<FAcUiTextRun> Runs;
	bool bTruncated = false;
	AcUiTextCheck::CollectSlateRuns(Viewport.Layer.Get(), FVector2D::ZeroVector, Runs, bTruncated);
	const FAcUiTextRun* Detail = Runs.FindByPredicate([&Long](const FAcUiTextRun& Run) { return Run.Text == Long; });
	if (!TestNotNull(TEXT("the detail is painted"), Detail))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("the detail wraps across the block (%d px of 500, 32 of it padding)"),
		Detail->RectPx.Width()), Detail->RectPx.Width() >= 460);
	TestEqual(TEXT("and nothing is cut off"), Detail->OverflowPx, 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
