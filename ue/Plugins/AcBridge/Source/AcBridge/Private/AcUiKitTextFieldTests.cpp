#include "Kit/AcUiTextField.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSocialWidget.h"
#include "AcUiContrastTestHelpers.h"
#include "AcUiEscape.h"
#include "AcUiFocusPolicy.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/PanelWidget.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiSlateTestHost.h"

// ADR 0046 P3 kit: UAcUiTextField. A field is built on its own, or inside a real window for the
// window-search and Escape checks; the keyboard checks host it in a registered virtual window (no
// OS window), as the keyboard claim tests do, and type through Slate's own routing.

namespace AcUiKitTextFieldTests
{
	UAcUiTextField* MakeField(const TCHAR* Name, EAcUiTextFieldRole Role, const TCHAR* Placeholder)
	{
		UAcUiTextField* Field = NewObject<UAcUiTextField>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiTextField::StaticClass(), FName(Name)));
		Field->SetRole(Role);
		Field->SetPlaceholder(FText::FromString(Placeholder));
		return Field;
	}

	/** The engine text box the field built (its cached widget), or null. */
	TSharedPtr<SEditableTextBox> SlateBox(const UAcUiTextField& Field)
	{
		const TSharedPtr<SWidget> Cached = Field.GetCachedWidget();
		return Cached.IsValid() && Cached->GetType() == FName(TEXT("SEditableTextBox"))
			? StaticCastSharedPtr<SEditableTextBox>(Cached) : nullptr;
	}

	/** The placeholder the field drew inside its box (the second layer, over the text's row). */
	TSharedPtr<STextBlock> SlatePlaceholder(const UAcUiTextField& Field)
	{
		const TSharedPtr<SEditableTextBox> Box = SlateBox(Field);
		if (!Box.IsValid())
		{
			return nullptr;
		}
		FChildren* Layers = Box->GetContent()->GetChildren();
		if (Layers == nullptr || Layers->Num() < 2 || Layers->GetChildAt(1)->GetType() != FName(TEXT("STextBlock")))
		{
			return nullptr;
		}
		return StaticCastSharedRef<STextBlock>(Layers->GetChildAt(1));
	}

	/** The kit's keyboard test host (a registered virtual window). */
	using FFieldHost = FAcUiSlateTestHost;

	/** The worst ground: the panel over white, with no session's ac.Ui.PanelOpacity override. */
	struct FPanelOpacityDefault
	{
		IConsoleVariable* PanelOpacity = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.PanelOpacity"));
		float PlayerValue = PanelOpacity != nullptr ? PanelOpacity->GetFloat() : -1.0f;

		FPanelOpacityDefault()
		{
			if (PanelOpacity != nullptr)
			{
				PanelOpacity->Set(-1.0f, ECVF_SetByConsole);
			}
		}

		~FPanelOpacityDefault()
		{
			if (PanelOpacity != nullptr)
			{
				PanelOpacity->Set(PlayerValue, ECVF_SetByConsole);
			}
		}
	};
}

// The placeholder reads at 4.5:1 or better on the field in both variants, quieter than typed text;
// it shows while the field is empty, goes when a character is typed, and comes back when the text
// is cleared. The engine's own hint text stays empty.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTextFieldPlaceholderTest,
	"Mattekar.UI.Kit.TextField.PlaceholderLegible",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTextFieldPlaceholderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiContrastTest::Contrast;
	using AcUiContrastTest::FSrgb;
	using AcUiContrastTest::Over;
	const AcUiKitTextFieldTests::FPanelOpacityDefault PanelOpacity;
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	UAcUiTextField* Field = AcUiKitTextFieldTests::MakeField(TEXT("KitTestPlaceholder"), EAcUiTextFieldRole::Search,
		TEXT("Search learned spells"));
	Field->TakeWidget();
	ON_SCOPE_EXIT { Field->ReleaseSlateResources(true); };
	for (const bool bHighContrast : {false, true})
	{
		// Each variant is painted under the session contrast override (never the player's setting).
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		const AcUiKitStyle::FTextFieldPaint Paint = AcUiKitStyle::ResolveTextField(bHighContrast);
		TestEqual(FString::Printf(TEXT("%s: the placeholder is control.placeholder"), Variant), Paint.Placeholder,
			Theme->Get(TEXT("control.placeholder"), bHighContrast));
		const FSrgb Panel = Over(FSrgb(), Theme->Get(TEXT("color.panel"), bHighContrast));
		const FSrgb Well = Over(Panel, Paint.Fill);
		const double Placeholder = Contrast(Over(Well, Paint.Placeholder), Well);
		const double Typed = Contrast(Over(Well, Paint.Text), Well);
		TestTrue(FString::Printf(TEXT("%s: the placeholder is %.2f:1 on the field (needs 4.5)"), Variant, Placeholder),
			Placeholder >= 4.5);
		TestTrue(FString::Printf(TEXT("%s: and quieter than typed text (%.2f:1)"), Variant, Typed), Placeholder < Typed);
		const TSharedPtr<STextBlock> Drawn = AcUiKitTextFieldTests::SlatePlaceholder(*Field);
		if (TestTrue(FString::Printf(TEXT("%s: the placeholder is drawn inside the field"), Variant), Drawn.IsValid()))
		{
			TestEqual(FString::Printf(TEXT("%s: in control.placeholder"), Variant),
				Drawn->GetColorAndOpacity().GetSpecifiedColor(), Paint.Placeholder);
		}
	}
	TestTrue(TEXT("the engine's hint text stays empty"), Field->GetHintText().IsEmpty());

	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the typing checks are skipped"));
		return true;
	}
	AcUiKitTextFieldTests::FFieldHost Host(Field->TakeWidget());
	const TSharedPtr<STextBlock> Drawn = AcUiKitTextFieldTests::SlatePlaceholder(*Field);
	if (!TestTrue(TEXT("the field has its placeholder layer"), Drawn.IsValid()))
	{
		return false;
	}
	const auto Shown = [&Host, &Drawn, Field]()
	{
		Host.Prepass();
		return Field->IsPlaceholderShown() && Drawn->GetVisibility().IsVisible();
	};
	TestTrue(TEXT("empty, the field shows its placeholder"), Shown());
	TestEqual(TEXT("reading Search learned spells"), Drawn->GetText().ToString(), FString(TEXT("Search learned spells")));
	Field->SetKeyboardFocus();
	TestTrue(TEXT("the field takes the keyboard"), Field->HasKeyboardFocus());
	AcUiKitTextFieldTests::FFieldHost::Type(TEXT("f"));
	TestEqual(TEXT("a typed character is the field's text"), Field->GetText().ToString(), FString(TEXT("f")));
	TestFalse(TEXT("and the placeholder goes"), Shown());
	Field->SetText(FText::GetEmpty());
	TestTrue(TEXT("cleared, the placeholder comes back"), Shown());
	TestTrue(TEXT("a field's placeholder never takes a click"),
		Drawn->GetVisibility() == EVisibility::HitTestInvisible);
	return true;
}

// Focusing the field focuses it: the widget reports the focus straight after SetKeyboardFocus (as a
// window's FocusSearchField returns it), and the focused Slate widget is an SEditableText, the type
// every text-entry test in the game reads.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTextFieldFocusTest,
	"Mattekar.UI.Kit.TextField.FocusSearchFieldReturnsTrue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTextFieldFocusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	UAcUiTextField* Field = AcUiKitTextFieldTests::MakeField(TEXT("KitTestFocus"), EAcUiTextFieldRole::Search,
		TEXT("Search"));
	const TSharedRef<SWidget> Built = Field->TakeWidget();
	ON_SCOPE_EXIT { Field->ReleaseSlateResources(true); };
	TestTrue(TEXT("the field's widget is still the engine text box"), Built->GetType() == FName(TEXT("SEditableTextBox")));
	TestTrue(TEXT("and it is focusable"), Built->SupportsKeyboardFocus());
	AcUiKitTextFieldTests::FFieldHost Host(Built);
	Field->SetKeyboardFocus();
	TestTrue(TEXT("HasKeyboardFocus is true straight after SetKeyboardFocus"), Field->HasKeyboardFocus());
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	TestTrue(TEXT("the focused Slate widget is an SEditableText"),
		Focused.IsValid() && Focused->GetType() == FName(TEXT("SEditableText")));
	return true;
}

// The field's edges: control.fieldEdge at rest, 3:1 against the panel and the field; a wider
// color.accent edge while it holds the keyboard, 3:1 too and plainly another colour. The built box
// draws the focused brush exactly while it is focused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTextFieldFocusEdgeTest,
	"Mattekar.UI.Kit.TextField.FocusEdge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTextFieldFocusEdgeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiContrastTest::Contrast;
	using AcUiContrastTest::DeltaE;
	using AcUiContrastTest::FSrgb;
	using AcUiContrastTest::Over;
	const AcUiKitTextFieldTests::FPanelOpacityDefault PanelOpacity;
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	auto Edge = [](const FSlateBrush& Brush) { return Brush.OutlineSettings.Color.GetSpecifiedColor(); };
	UAcUiTextField* Field = AcUiKitTextFieldTests::MakeField(TEXT("KitTestEdge"), EAcUiTextFieldRole::Entry, TEXT("Name"));
	// Built, so it repaints on each contrast change as it does in a window.
	Field->TakeWidget();
	ON_SCOPE_EXIT { Field->ReleaseSlateResources(true); };
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		const FEditableTextBoxStyle& Style = Field->GetWidgetStyle();
		const FLinearColor Rest = Theme->Get(TEXT("control.fieldEdge"), bHighContrast);
		const FLinearColor Accent = Theme->Get(TEXT("color.accent"), bHighContrast);
		TestEqual(FString::Printf(TEXT("%s: the field is control.fieldFill"), Variant),
			Style.BackgroundImageNormal.TintColor.GetSpecifiedColor(), Theme->Get(TEXT("control.fieldFill"), bHighContrast));
		TestEqual(FString::Printf(TEXT("%s: its edge at rest is control.fieldEdge"), Variant),
			Edge(Style.BackgroundImageNormal), Rest);
		TestEqual(FString::Printf(TEXT("%s: its focused edge is color.accent"), Variant),
			Edge(Style.BackgroundImageFocused), Accent);
		TestTrue(FString::Printf(TEXT("%s: the focused edge is wider than the rest edge"), Variant),
			Style.BackgroundImageFocused.OutlineSettings.Width > Style.BackgroundImageNormal.OutlineSettings.Width &&
			Style.BackgroundImageNormal.OutlineSettings.Width >= 1.0f);
		const FSrgb Panel = Over(FSrgb(), Theme->Get(TEXT("color.panel"), bHighContrast));
		const FSrgb Well = Over(Panel, Style.BackgroundImageNormal.TintColor.GetSpecifiedColor());
		for (const TPair<const TCHAR*, FLinearColor>& Line : {TPair<const TCHAR*, FLinearColor>(TEXT("rest"), Rest),
			TPair<const TCHAR*, FLinearColor>(TEXT("focused"), Accent)})
		{
			const double OnPanel = Contrast(Over(Panel, Line.Value), Panel);
			const double OnWell = Contrast(Over(Well, Line.Value), Well);
			TestTrue(FString::Printf(TEXT("%s: the %s edge is %.2f:1 against the panel and %.2f:1 against the field "
				"(needs 3)"), Variant, Line.Key, OnPanel, OnWell), OnPanel >= 3.0 && OnWell >= 3.0);
		}
		const double Difference = DeltaE(Over(Panel, Rest), Over(Panel, Accent));
		TestTrue(FString::Printf(TEXT("%s: the focused edge differs from the rest edge by %.1f (needs 15)"), Variant,
			Difference), Difference >= 15.0);
	}
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the drawn-edge checks are skipped"));
		return true;
	}
	AcUiPresentation::SetHighContrastOverride(PriorOverride);
	AcUiKitTextFieldTests::FFieldHost Host(Field->TakeWidget());
	const TSharedPtr<SEditableTextBox> Box = AcUiKitTextFieldTests::SlateBox(*Field);
	if (!TestTrue(TEXT("the field is built"), Box.IsValid()))
	{
		return false;
	}
	Host.Prepass();
	TestTrue(TEXT("unfocused, the box draws the rest brush"),
		Box->GetBorderImage() == &Field->GetWidgetStyle().BackgroundImageNormal);
	Field->SetKeyboardFocus();
	Host.Prepass();
	TestTrue(TEXT("focused, the focused brush (the field's own copy)"),
		Box->GetBorderImage() == &Field->GetWidgetStyle().BackgroundImageFocused);
	return true;
}

// Focus in the field is text entry for the game's input rules, and Escape's text-entry step (4b)
// hands the keyboard back with the typed text kept. A Numeric field refuses anything but digits.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTextFieldTextEntryTest,
	"Mattekar.UI.Kit.TextField.IsTextEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTextFieldTextEntryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the text entry checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (!TestNotNull(TEXT("a window is created"), Social))
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	WindowManager->Present(Social);
	Social->SetSocialOpen(true);
	UAcUiTextField* Field = Social->WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(),
		TEXT("SocialTestNote"));
	Field->SetRole(EAcUiTextFieldRole::Entry);
	Cast<UPanelWidget>(Social->GetRootWidget())->AddChild(Field);
	AcUiKitTextFieldTests::FFieldHost Host(Viewport.Layer, FVector2D(1920.0, 1080.0));

	Field->SetKeyboardFocus();
	AcUiKitTextFieldTests::FFieldHost::Type(TEXT("Hello"));
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	TestTrue(TEXT("focus in the field is text entry"), Focused.IsValid() && AcUiFocusPolicy::IsTextEntryWidget(*Focused));
	TestTrue(TEXT("owned by its window"), Focused.IsValid() && AcUiFocusPolicy::FindOwningHudPanel(Focused) == Social);

	FAcUiEscapeInputs Inputs;
	WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
	WindowManager->DescribeEscapeFocus(Inputs);
	TArray<FAcUiEscapeStep> Steps;
	AcUiEscape::BuildEscapePlan(Inputs, Steps);
	TestTrue(TEXT("Escape first returns the window's text entry to the game"), Steps.Num() > 0 &&
		Steps[0].Kind == EAcUiEscapeStepKind::TextEntry && Steps[0].Id == Social->GetHudPanelId());
	UObject* Consumer = nullptr;
	TestTrue(TEXT("the text entry step consumes Escape"), Steps.Num() > 0 &&
		WindowManager->RunEscapeWindowStep(Steps[0], Consumer) && Consumer == Social);
	TestEqual(TEXT("the typed text is kept"), Field->GetText().ToString(), FString(TEXT("Hello")));
	TestTrue(TEXT("and the window stays open"), Social->IsSocialOpen());

	UAcUiTextField* Number = Social->WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(),
		TEXT("SocialTestAmount"));
	Number->SetRole(EAcUiTextFieldRole::Numeric);
	Cast<UPanelWidget>(Social->GetRootWidget())->AddChild(Number);
	Host.Prepass();
	Number->SetKeyboardFocus();
	AcUiKitTextFieldTests::FFieldHost::Type(TEXT("1a2 3-"));
	TestEqual(TEXT("a Numeric field keeps only the digits typed"), Number->GetText().ToString(), FString(TEXT("123")));
	TestTrue(TEXT("and is right-aligned"), Number->GetJustification() == ETextJustify::Right);
	return true;
}

// A Search field clears three ways: BackSpace edits it as a keyboard does (on its character), its clear
// control (`<Field>/Clear` to tooling) shows while it has text and empties it, and Escape's text-entry step
// empties it first, keeping the keyboard, before the next Escape hands the keyboard back. An Entry field has
// no clear control and keeps its text on Escape (IsTextEntry).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTextFieldSearchClearsTest,
	"Mattekar.UI.Kit.TextField.SearchClears",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTextFieldSearchClearsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the search clear checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (!TestNotNull(TEXT("a window is created"), Social))
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	WindowManager->Present(Social);
	Social->SetSocialOpen(true);
	UAcUiTextField* Search = Social->WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(),
		TEXT("SocialTestSearch"));
	Search->SetRole(EAcUiTextFieldRole::Search);
	// As a window sizes one: a minimum the short text below stays inside, and a prompt.
	Search->SetMinDesiredWidth(120.0f);
	Search->SetPlaceholder(FText::FromString(TEXT("Search notes")));
	UAcUiTextField* Note = Social->WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(),
		TEXT("SocialTestNote"));
	Note->SetRole(EAcUiTextFieldRole::Entry);
	UPanelWidget* Root = Cast<UPanelWidget>(Social->GetRootWidget());
	Root->AddChild(Search);
	Root->AddChild(Note);
	AcUiKitTextFieldTests::FFieldHost Host(Viewport.Layer, FVector2D(1920.0, 1080.0));

	const auto DesiredWidth = [Search]()
	{
		return Search->GetCachedWidget().IsValid() ? Search->GetCachedWidget()->GetDesiredSize().X : -1.0f;
	};
	const float EmptyWidth = DesiredWidth();
	UWidget* Clear = AcUiKitChrome::Resolve(*Social->WidgetTree, nullptr, TEXT("SocialTestSearch/Clear"));
	TestTrue(TEXT("tooling finds the clear control as <Field>/Clear"), Clear != nullptr);
	TestFalse(TEXT("empty, it is not visible to tooling either (a click is refused)"), Clear && Clear->IsVisible());
	Search->SetKeyboardFocus();
	AcUiKitTextFieldTests::FFieldHost::Type(TEXT("Hello"));
	AcUiKitTextFieldTests::FFieldHost::PressBackSpace();
	TestEqual(TEXT("BackSpace deletes the last character"), Search->GetText().ToString(), FString(TEXT("Hell")));
	Host.Prepass();
	TestTrue(TEXT("with text, the clear control shows"), Search->IsClearShown());
	TestTrue(TEXT("in the room the empty field kept for it: the field is no wider (a toolbar would wrap)"),
		EmptyWidth > 0.0f && FMath::IsNearlyEqual(DesiredWidth(), EmptyWidth, 0.5f));
	// #7447: nor taller than a field without the control (an Icon button is taller than a line of text: the
	// Inventory's search grew 10 units with it, and the window lost its grid row at its minimum size).
	const float SearchHeight = Search->GetCachedWidget().IsValid() ? Search->GetCachedWidget()->GetDesiredSize().Y : -1.0f;
	const float EntryHeight = Note->GetCachedWidget().IsValid() ? Note->GetCachedWidget()->GetDesiredSize().Y : -2.0f;
	TestTrue(FString::Printf(TEXT("the clear control leaves the field as tall as an Entry field (%.1f, %.1f)"),
		SearchHeight, EntryHeight), SearchHeight > 0.0f && FMath::IsNearlyEqual(SearchHeight, EntryHeight, 0.5f));
	TestTrue(TEXT("and visible to tooling"), Clear && Clear->IsVisible());
	TestTrue(TEXT("clearing empties it"), Search->ClearSearch() && Search->GetText().IsEmpty());
	Host.Prepass();
	TestFalse(TEXT("empty, the clear control goes"), Search->IsClearShown() || (Clear && Clear->IsVisible()));
	TestTrue(TEXT("and the placeholder is back"), Search->IsPlaceholderShown() || Search->GetPlaceholder().IsEmpty());
	TestFalse(TEXT("an empty search has nothing to clear"), Search->ClearSearch());

	const auto RunTextEntryEscape = [this, WindowManager, Social]() -> bool
	{
		FAcUiEscapeInputs Inputs;
		WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		WindowManager->DescribeEscapeFocus(Inputs);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		UObject* Consumer = nullptr;
		return Steps.Num() > 0 && Steps[0].Kind == EAcUiEscapeStepKind::TextEntry &&
			WindowManager->RunEscapeWindowStep(Steps[0], Consumer) && Consumer == Social;
	};
	AcUiKitTextFieldTests::FFieldHost::Type(TEXT("ab"));
	TestTrue(TEXT("Escape in a search with text is the window's text entry step"), RunTextEntryEscape());
	TestTrue(TEXT("it empties the search"), Search->GetText().IsEmpty());
	TestTrue(TEXT("and keeps the keyboard there"), Search->HasKeyboardFocus());
	// The next one hands the keyboard to the game viewport, which this test host has none of to take it.
	TestTrue(TEXT("the next Escape is the text entry step again"), RunTextEntryEscape());

	Note->SetKeyboardFocus();
	AcUiKitTextFieldTests::FFieldHost::Type(TEXT("Hi"));
	Host.Prepass();
	TestFalse(TEXT("an Entry field shows no clear control"), Note->IsClearShown());
	TestFalse(TEXT("nor clears as a search"), Note->ClearSearch());
	TestTrue(TEXT("Escape in it"), RunTextEntryEscape());
	TestEqual(TEXT("keeps its text"), Note->GetText().ToString(), FString(TEXT("Hi")));
	return true;
}

// Toggling contrast twice while the field holds the keyboard repaints it each time, keeps the focus,
// and leaves the Slate box drawing from the widget's own style (never a freed copy).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTextFieldContrastToggleTest,
	"Mattekar.UI.Kit.TextField.ContrastToggleTwiceWhileFocused",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTextFieldContrastToggleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the toggle checks are skipped"));
		return true;
	}
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	UAcUiTextField* Field = AcUiKitTextFieldTests::MakeField(TEXT("KitTestToggle"), EAcUiTextFieldRole::Search,
		TEXT("Search"));
	AcUiKitTextFieldTests::FFieldHost Host(Field->TakeWidget());
	ON_SCOPE_EXIT { Field->ReleaseSlateResources(true); };
	const TSharedPtr<SEditableTextBox> Box = AcUiKitTextFieldTests::SlateBox(*Field);
	if (!TestTrue(TEXT("the field is built"), Box.IsValid()))
	{
		return false;
	}
	Field->SetKeyboardFocus();
	AcUiKitTextFieldTests::FFieldHost::Type(TEXT("fire"));
	const bool bStart = AcUiPresentation::IsHighContrast();
	for (int32 Toggle = 1; Toggle <= 4; ++Toggle)
	{
		// Two round trips: to the other variant and back, twice.
		const bool bHighContrast = Toggle % 2 == 1 ? !bStart : bStart;
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		// The focused text ticks (it syncs its text style from the box's style pointer) and lays out.
		if (const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget())
		{
			Focused->Tick(Focused->GetCachedGeometry(), FSlateApplication::Get().GetCurrentTime(), 0.016f);
		}
		Host.Prepass();
		const FString When = FString::Printf(TEXT("after toggle %d (%s)"), Toggle,
			AcUiContrastTest::VariantName(bHighContrast));
		TestTrue(When + TEXT(": the field keeps the keyboard"), Field->HasKeyboardFocus());
		TestTrue(When + TEXT(": the box draws the widget's own focused brush"),
			Box->GetBorderImage() == &Field->GetWidgetStyle().BackgroundImageFocused);
		TestEqual(When + TEXT(": painted in this variant's accent"),
			Field->GetWidgetStyle().BackgroundImageFocused.OutlineSettings.Color.GetSpecifiedColor(),
			Theme->Get(TEXT("color.accent"), bHighContrast));
		TestEqual(When + TEXT(": the typed text is untouched"), Field->GetText().ToString(), FString(TEXT("fire")));
	}
	return true;
}

// A window with a Search-role field and no search of its own answers the window search with it: the
// first shown Search-role field in its tree. An Entry field, a hidden field and a closed window do not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTextFieldWindowSearchTest,
	"Mattekar.UI.Kit.TextField.SearchRoleTakesWindowSearch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTextFieldWindowSearchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the window search checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	// Social has no search override: it answers through the default.
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (!TestNotNull(TEXT("a window is created"), Social))
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	WindowManager->Present(Social);
	Social->SetSocialOpen(true);
	AcUiKitTextFieldTests::FFieldHost Host(Viewport.Layer, FVector2D(1920.0, 1080.0));
	TestFalse(TEXT("with no Search-role field, the window has no search"), Social->HasSearchField());

	UPanelWidget* Root = Cast<UPanelWidget>(Social->GetRootWidget());
	UAcUiTextField* Entry = Social->WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(),
		TEXT("SocialTestEntry"));
	Entry->SetRole(EAcUiTextFieldRole::Entry);
	Root->AddChild(Entry);
	TestFalse(TEXT("an Entry field is not a search"), Social->HasSearchField());
	UAcUiTextField* Hidden = Social->WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(),
		TEXT("SocialTestHiddenSearch"));
	Hidden->SetRole(EAcUiTextFieldRole::Search);
	Hidden->SetVisibility(ESlateVisibility::Collapsed);
	Root->AddChild(Hidden);
	TestFalse(TEXT("nor is a hidden Search field"), Social->HasSearchField());
	UAcUiTextField* Search = Social->WidgetTree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(),
		TEXT("SocialTestSearch"));
	Search->SetRole(EAcUiTextFieldRole::Search);
	Root->AddChild(Search);
	Host.Prepass();
	TestTrue(TEXT("a shown Search field is the window's search"), Social->HasSearchField());
	TestTrue(TEXT("and the window focuses it"), Social->FocusSearchField() && Search->HasKeyboardFocus());
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	TestTrue(TEXT("the window search reaches it"), WindowManager->FocusTopmostSearchField() == Social->GetHudPanelId() &&
		Search->HasKeyboardFocus());
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	Social->SetSocialOpen(false);
	TestFalse(TEXT("a closed window has no search"), Social->HasSearchField());
	return true;
}

// A role set as a property (the designer's path) aligns a Numeric field as SetRole does, and a
// field moved off the Numeric role goes back to the left.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTextFieldRolePropertyTest,
	"Mattekar.UI.Kit.TextField.NumericRoleFromPropertyAligns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTextFieldRolePropertyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiTextField* Field = NewObject<UAcUiTextField>();
	FProperty* RoleProperty = UAcUiTextField::StaticClass()->FindPropertyByName(TEXT("Role"));
	if (!TestNotNull(TEXT("the role is a property"), RoleProperty))
	{
		return false;
	}
	*RoleProperty->ContainerPtrToValuePtr<EAcUiTextFieldRole>(Field) = EAcUiTextFieldRole::Numeric;
	Field->SynchronizeProperties();
	TestTrue(TEXT("a Numeric role set as a property right-aligns the field"),
		Field->GetJustification() == ETextJustify::Right);
	Field->SetRole(EAcUiTextFieldRole::Search);
	TestTrue(TEXT("leaving the Numeric role aligns it left again"), Field->GetJustification() == ETextJustify::Left);
	Field->SetJustification(ETextJustify::Center);
	Field->SetRole(EAcUiTextFieldRole::Entry);
	TestTrue(TEXT("another role keeps an alignment it was given"), Field->GetJustification() == ETextJustify::Center);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
