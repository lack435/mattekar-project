#include "Kit/AcUiCheckBox.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiContrastTestHelpers.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Components/TextBlock.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SVirtualWindow.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P3 kit: UAcUiCheckBox. The key checks host it in a registered virtual window (no OS
// window), as the kit button's do, and press keys through Slate's own routing.

namespace AcUiKitCheckBoxTests
{
	UAcUiCheckBox* MakeCheckBox(const TCHAR* Name, const TCHAR* Label)
	{
		UAcUiCheckBox* Check = NewObject<UAcUiCheckBox>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiCheckBox::StaticClass(), FName(Name)));
		Check->SetLabel(FText::FromString(Label));
		return Check;
	}

	/** Hosts Content in a registered virtual window so Slate can route keys, and restores focus. */
	struct FKeyHost
	{
		TSharedRef<SVirtualWindow> Window;
		TWeakPtr<SWidget> PreviousFocus;

		explicit FKeyHost(const TSharedRef<SWidget>& Content)
			: Window(SNew(SVirtualWindow).Size(FVector2D(640.0, 360.0)))
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			PreviousFocus = Slate.GetKeyboardFocusedWidget();
			Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
			Window->SetContent(Content);
			Slate.RegisterVirtualWindow(Window);
			Window->SlatePrepass(1.0f);
		}

		~FKeyHost()
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			Slate.UnregisterVirtualWindow(Window);
			if (const TSharedPtr<SWidget> Previous = PreviousFocus.Pin())
			{
				Slate.SetKeyboardFocus(Previous, EFocusCause::SetDirectly);
			}
			else
			{
				Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
			}
		}

		static void Press(const FKey& Key)
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			const FKeyEvent Event(Key, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0u, 0u);
			Slate.ProcessKeyDownEvent(Event);
			Slate.ProcessKeyUpEvent(Event);
		}
	};
}

// A kit check box never takes the keyboard, so Space never toggles it in-world (Space is a game
// key); only a click does, which reports the change once with the box's payload. A focusable engine
// button beside it shows that the host routes Space to what it focuses.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitCheckBoxNotFocusableTest,
	"Mattekar.UI.Kit.CheckBox.NotFocusable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitCheckBoxNotFocusableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiCheckBox* Check = AcUiKitCheckBoxTests::MakeCheckBox(TEXT("KitTestCheck"), TEXT("War"));
	FAcUiPayload Payload;
	Payload.Key = TEXT("School");
	Payload.Id = 1;
	Check->SetPayload(Payload);
	Check->SetIsChecked(true);
	TestFalse(TEXT("the check box is not focusable"), Check->GetIsFocusable());
	TestEqual(TEXT("it shows its label"), Check->GetLabelText() != nullptr ? Check->GetLabelText()->GetText().ToString()
		: FString(), FString(TEXT("War")));
	// Built twice (a window released and rebuilt): still one report per change.
	Check->TakeWidget();
	Check->ReleaseSlateResources(true);
	const TSharedRef<SWidget> Slate = Check->TakeWidget();
	ON_SCOPE_EXIT { Check->ReleaseSlateResources(true); };
	TestFalse(TEXT("nor is its Slate check box"), Slate->SupportsKeyboardFocus());
	int32 Changes = 0;
	bool bLastChecked = true;
	FAcUiPayload Delivered;
	Check->OnPayloadCheckChanged().AddLambda([&Changes, &bLastChecked, &Delivered](UAcUiCheckBox&, bool bChecked,
		const FAcUiPayload& Carried)
	{
		++Changes;
		bLastChecked = bChecked;
		Delivered = Carried;
	});
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	int32 ControlClicks = 0;
	const TSharedRef<SButton> Control = SNew(SButton)
		.IsFocusable(true)
		.OnClicked_Lambda([&ControlClicks]() { ++ControlClicks; return FReply::Handled(); });
	const TSharedRef<SVerticalBox> Column = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Slate]
		+ SVerticalBox::Slot().AutoHeight()[Control];
	AcUiKitCheckBoxTests::FKeyHost Host(Column);
	FSlateApplication& Application = FSlateApplication::Get();
	Application.SetKeyboardFocus(Control, EFocusCause::SetDirectly);
	AcUiKitCheckBoxTests::FKeyHost::Press(EKeys::SpaceBar);
	TestEqual(TEXT("the host routes Space to a focused, focusable button"), ControlClicks, 1);

	Application.ClearKeyboardFocus(EFocusCause::SetDirectly);
	Application.SetKeyboardFocus(Slate, EFocusCause::SetDirectly);
	TestFalse(TEXT("asked to focus the check box, Slate does not"), Application.GetKeyboardFocusedWidget() == Slate);
	AcUiKitCheckBoxTests::FKeyHost::Press(EKeys::SpaceBar);
	AcUiKitCheckBoxTests::FKeyHost::Press(EKeys::Enter);
	TestEqual(TEXT("Space (or Enter) never toggles a kit check box"), Changes, 0);
	TestTrue(TEXT("which stays checked"), Check->IsChecked());

	// A click is the Slate check box toggling (what its release does under the pointer).
	StaticCastSharedRef<SCheckBox>(Slate)->ToggleCheckedState();
	TestEqual(TEXT("a click reports the change once"), Changes, 1);
	TestTrue(TEXT("unchecked, with the box's payload"), !bLastChecked && !Check->IsChecked() &&
		Delivered.Key == Payload.Key && Delivered.Id == Payload.Id);
	return true;
}

// A kit check box paints from the control tokens in both contrast variants: its box (a
// control.checkFill well with a horn edge, lifted to control.checkHoverFill under the pointer) is
// its background in every state and the kit's size, and a checked box shows a check mark in
// control.markEdge; its label is body text. The box's edge stands 3:1 against the panel and its
// own well, and the mark 3:1 in the well at rest and lifted. A built check box repaints on a
// contrast change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitCheckBoxPaintTest,
	"Mattekar.UI.Kit.CheckBox.PaintsTokens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitCheckBoxPaintTest::RunTest(const FString& Parameters)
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
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	auto Tint = [](const FSlateBrush& Brush) { return Brush.TintColor.GetSpecifiedColor(); };
	auto Edge = [](const FSlateBrush& Brush) { return Brush.OutlineSettings.Color.GetSpecifiedColor(); };
	UAcUiCheckBox* Built = AcUiKitCheckBoxTests::MakeCheckBox(TEXT("KitTestCheckBuilt"), TEXT("Life"));
	Built->TakeWidget();
	ON_SCOPE_EXIT { Built->ReleaseSlateResources(true); };
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		auto Get = [&Theme, bHighContrast](const TCHAR* Token) { return Theme->Get(Token, bHighContrast); };
		const FCheckBoxStyle& Style = Built->GetWidgetStyle();
		TestEqual(FString::Printf(TEXT("%s: the box is control.checkFill"), Variant), Tint(Style.BackgroundImage),
			Get(TEXT("control.checkFill")));
		TestEqual(FString::Printf(TEXT("%s: lifted to control.checkHoverFill under the pointer"), Variant),
			Tint(Style.BackgroundHoveredImage), Get(TEXT("control.checkHoverFill")));
		TestEqual(FString::Printf(TEXT("%s: with a full horn edge there"), Variant), Edge(Style.BackgroundHoveredImage),
			Get(TEXT("color.accent")));
		TestTrue(FString::Printf(TEXT("%s: a checked box shows the check mark"), Variant),
			Style.CheckedImage.GetResourceName().ToString().EndsWith(TEXT("Check.png")));
		TestEqual(FString::Printf(TEXT("%s: in control.markEdge"), Variant), Tint(Style.CheckedImage),
			Get(TEXT("control.markEdge")));
		TestTrue(FString::Printf(TEXT("%s: and an unchecked one nothing over the box"), Variant),
			Style.UncheckedImage.DrawAs == ESlateBrushDrawType::NoDrawType);
		for (const FSlateBrush* Brush : {&Style.BackgroundImage, &Style.UncheckedImage, &Style.CheckedImage})
		{
			TestTrue(FString::Printf(TEXT("%s: the box is 16 units (%s)"), Variant, *Brush->ImageSize.ToString()),
				Brush->ImageSize.Equals(FVector2D(16.0, 16.0)));
		}
		TestEqual(FString::Printf(TEXT("%s: the label is body text"), Variant),
			Built->GetLabelText()->GetColorAndOpacity().GetSpecifiedColor(), Get(TEXT("color.text")));

		const FSrgb Panel = Over(FSrgb(), Get(TEXT("color.panel")));
		const FSrgb Box = Over(Panel, Tint(Style.BackgroundImage));
		const FSrgb BoxHovered = Over(Panel, Tint(Style.BackgroundHoveredImage));
		const FSrgb BoxEdge = Over(Panel, Edge(Style.BackgroundImage));
		const double EdgeOnPanel = Contrast(BoxEdge, Panel);
		const double EdgeOnBox = Contrast(BoxEdge, Box);
		const double Mark = Contrast(Over(Box, Tint(Style.CheckedImage)), Box);
		const double MarkHovered = Contrast(Over(BoxHovered, Tint(Style.CheckedImage)), BoxHovered);
		const double Label = Contrast(Over(Panel, Get(TEXT("color.text"))), Panel);
		TestTrue(FString::Printf(TEXT("%s: the box edge is %.2f:1 against the panel, %.2f:1 against its well "
			"(needs 3)"), Variant, EdgeOnPanel, EdgeOnBox), EdgeOnPanel >= 3.0 && EdgeOnBox >= 3.0);
		TestTrue(FString::Printf(TEXT("%s: the mark is %.2f:1 in the well, %.2f:1 lifted (needs 3)"), Variant, Mark,
			MarkHovered), Mark >= 3.0 && MarkHovered >= 3.0);
		TestTrue(FString::Printf(TEXT("%s: the label is %.2f:1 on the panel (needs 4.5)"), Variant, Label), Label >= 4.5);
		AddInfo(FString::Printf(TEXT("%s: box edge %.2f:1 on the panel, mark %.2f:1 in the well"), Variant, EdgeOnPanel,
			Mark));
	}
	return true;
}

// The box comes in two sizes (#2466): Regular (16 units, the default) and Large (24). A Large box scales its corner
// radius, both edges and its check mark with it, and a built check box lays out at its box's size; switching back
// restores the Regular box.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitCheckBoxSizesTest,
	"Mattekar.UI.Kit.CheckBox.Sizes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitCheckBoxSizesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitMetrics;
	UAcUiCheckBox* Check = NewObject<UAcUiCheckBox>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiCheckBox::StaticClass(), FName(TEXT("KitTestCheckSizes"))));
	TestEqual(TEXT("a new check box is Regular"), Check->GetBoxSize(), EAcUiCheckBoxSize::Regular);
	const TSharedRef<SWidget> Built = Check->TakeWidget();
	ON_SCOPE_EXIT { Check->ReleaseSlateResources(true); };
	struct FExpected
	{
		EAcUiCheckBoxSize Size;
		const TCHAR* Name;
		float Side;
	};
	const FExpected Sizes[] = {
		{EAcUiCheckBoxSize::Large, TEXT("Large"), CheckBoxLargeSize},
		{EAcUiCheckBoxSize::Regular, TEXT("Regular"), CheckBoxSize},
	};
	TestEqual(TEXT("Large is 24 units"), CheckBoxLargeSize, 24.0f);
	for (const FExpected& Expected : Sizes)
	{
		Check->SetBoxSize(Expected.Size);
		const float Scale = Expected.Side / CheckBoxSize;
		const FCheckBoxStyle& Style = Check->GetWidgetStyle();
		for (const FSlateBrush* Brush : {&Style.BackgroundImage, &Style.BackgroundHoveredImage, &Style.UncheckedImage,
			&Style.CheckedImage, &Style.CheckedHoveredImage})
		{
			TestTrue(FString::Printf(TEXT("%s: every brush is the box's %.0f units (%s)"), Expected.Name, Expected.Side,
				*Brush->ImageSize.ToString()), Brush->ImageSize.Equals(FVector2D(Expected.Side, Expected.Side)));
		}
		TestTrue(FString::Printf(TEXT("%s: the checked mark is the engine's check glyph"), Expected.Name),
			Style.CheckedImage.GetResourceName().ToString().EndsWith(TEXT("Check.png")));
		TestEqual(FString::Printf(TEXT("%s: the corner radius scales"), Expected.Name),
			static_cast<float>(Style.BackgroundImage.OutlineSettings.CornerRadii.X), CheckBoxRadius * Scale);
		TestEqual(FString::Printf(TEXT("%s: the edge scales"), Expected.Name),
			Style.BackgroundImage.OutlineSettings.Width, CheckBoxEdgeWidth * Scale);
		TestEqual(FString::Printf(TEXT("%s: the hovered edge scales"), Expected.Name),
			Style.BackgroundHoveredImage.OutlineSettings.Width, CheckBoxHoverEdgeWidth * Scale);
		Built->SlatePrepass(1.0f);
		const FVector2D Desired = Built->GetDesiredSize();
		// Unlabelled, it is its box plus at most the label gap beside it.
		TestTrue(FString::Printf(TEXT("%s: the built check box lays out at its %.0f-unit box (%s)"), Expected.Name,
			Expected.Side, *Desired.ToString()), FMath::IsNearlyEqual(Desired.Y, Expected.Side, 0.5) &&
			Desired.X >= Expected.Side - 0.5 && Desired.X <= Expected.Side + CheckBoxLabelGap + 0.5);
	}
	return true;
}

// A label set to wrap wraps at the width beside the box (ADR 0046 P3-10): the check box gives its label
// the row's width, not only the label's own, so a wrapped label never feeds its last wrapped width
// back as its room and shrinks to one word a line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitCheckBoxWrappedLabelTest,
	"Mattekar.UI.Kit.CheckBox.WrappedLabelFillsRow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitCheckBoxWrappedLabelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted label check is skipped"));
		return true;
	}
	UAcUiCheckBox* Check = NewObject<UAcUiCheckBox>(GetTransientPackage());
	Check->SetLabel(FText::FromString(TEXT("Share Fellowship Experience and Luminance with every fellow")));
	Check->GetLabelText()->SetAutoWrapText(true);
	constexpr float RowWidth = 240.0f;
	FHudLayoutTestViewport Viewport;
	Viewport.Layer->AddSlot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		[
			SNew(SBox).WidthOverride(RowWidth)[Check->TakeWidget()]
		];
	ON_SCOPE_EXIT { Check->ReleaseSlateResources(true); };
	for (int32 Frame = 0; Frame < 4; ++Frame)
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(400, 300));
	}
	const float LabelWidth = static_cast<float>(Check->GetLabelText()->GetCachedGeometry().GetLocalSize().X);
	const float Beside = RowWidth - AcUiKitMetrics::CheckBoxSize - AcUiKitMetrics::CheckBoxLabelGap;
	TestTrue(FString::Printf(TEXT("the label takes the width beside the box (%.1f of %.1f)"), LabelWidth, Beside),
		LabelWidth >= 0.8f * Beside && LabelWidth <= Beside + 0.5f);
	const float LabelHeight = static_cast<float>(Check->GetLabelText()->GetCachedGeometry().GetLocalSize().Y);
	TestTrue(FString::Printf(TEXT("and wraps onto more lines (%.1f tall, more than %.1f)"), LabelHeight,
		AcUiKitMetrics::CheckBoxSize), LabelHeight > AcUiKitMetrics::CheckBoxSize * 1.5f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
