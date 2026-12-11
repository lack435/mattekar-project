#include "Kit/AcUiButton.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiContrastTestHelpers.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiWindowFrame.h"

#include "Components/ButtonSlot.h"
#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SVirtualWindow.h"

// ADR 0046 P3 kit: UAcUiButton. The buttons are built on their own (no world or panel); the
// keyboard checks host them in a registered virtual window (no OS window), as the keyboard claim
// tests do, and press keys through Slate's own routing.

namespace AcUiKitButtonTests
{
	const EAcUiButtonRole AllRoles[] = {EAcUiButtonRole::Secondary, EAcUiButtonRole::Primary,
		EAcUiButtonRole::Destructive, EAcUiButtonRole::Ghost, EAcUiButtonRole::Icon, EAcUiButtonRole::Compact};

	const TCHAR* RoleName(EAcUiButtonRole Role)
	{
		switch (Role)
		{
		case EAcUiButtonRole::Primary: return TEXT("Primary");
		case EAcUiButtonRole::Destructive: return TEXT("Destructive");
		case EAcUiButtonRole::Ghost: return TEXT("Ghost");
		case EAcUiButtonRole::Icon: return TEXT("Icon");
		case EAcUiButtonRole::Compact: return TEXT("Compact");
		case EAcUiButtonRole::Secondary:
		default: return TEXT("Secondary");
		}
	}

	UAcUiButton* MakeButton(const TCHAR* Name, EAcUiButtonRole Role, const TCHAR* Label)
	{
		UAcUiButton* Button = NewObject<UAcUiButton>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiButton::StaticClass(), FName(Name)));
		Button->SetRole(Role);
		Button->SetLabel(FText::FromString(Label));
		return Button;
	}

	/**
	 * Hosts Content in a registered virtual window so Slate can focus and route keys to it, and
	 * puts the editor's keyboard focus back when the test ends.
	 */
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

		/** Press and release a key through Slate's routing (the keyboard focus path). */
		static void Press(const FKey& Key)
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			const FKeyEvent Event(Key, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0u, 0u);
			Slate.ProcessKeyDownEvent(Event);
			Slate.ProcessKeyUpEvent(Event);
		}
	};
}

// A click carries the button's payload to its window, once, however often the button was built.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonPayloadClickTest,
	"Mattekar.UI.Kit.Button.PayloadClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonPayloadClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiButton* Button = AcUiKitButtonTests::MakeButton(TEXT("KitTestPayload"), EAcUiButtonRole::Secondary,
		TEXT("Stage"));
	FAcUiPayload Payload;
	Payload.Key = TEXT("Stage");
	Payload.Id = static_cast<int64>(0x5000000A);
	Payload.Aux = 3;
	Payload.Text = TEXT("Pyreal");
	Button->SetPayload(Payload);
	// Built twice (a window released and rebuilt): still one delivery per click.
	Button->TakeWidget();
	Button->ReleaseSlateResources(true);
	Button->TakeWidget();
	ON_SCOPE_EXIT { Button->ReleaseSlateResources(true); };

	int32 Clicks = 0;
	FAcUiPayload Delivered;
	const UAcUiButton* From = nullptr;
	Button->OnPayloadClicked().AddLambda([&Clicks, &Delivered, &From](UAcUiButton& Clicked, const FAcUiPayload& Carried)
	{
		++Clicks;
		Delivered = Carried;
		From = &Clicked;
	});
	Button->OnClicked.Broadcast();
	TestEqual(TEXT("a click delivers the payload once"), Clicks, 1);
	TestTrue(TEXT("from the clicked button"), From == Button);
	TestTrue(TEXT("with every field it carries"), Delivered.Key == Payload.Key && Delivered.Id == Payload.Id &&
		Delivered.Aux == Payload.Aux && Delivered.Text == Payload.Text);

	FAcUiPayload Rebound = Payload;
	Rebound.Id = 7;
	Button->SetPayload(Rebound);
	Button->OnClicked.Broadcast();
	TestTrue(TEXT("a new payload is what the next click carries"), Clicks == 2 && Delivered.Id == 7);
	TestEqual(TEXT("and the button reports it"), Button->GetPayload().Id, static_cast<int64>(7));
	return true;
}

// Each role paints from its theme tokens, and its label reads at 4.5:1 or better on its plate at
// rest, under the pointer and pressed, in both contrast variants.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonRolesPaintTest,
	"Mattekar.UI.Kit.Button.RolesPaintTokens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonRolesPaintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiContrastTest::Contrast;
	using AcUiContrastTest::FSrgb;
	using AcUiContrastTest::Over;
	// The worst ground for a plate-less role is the panel over white; measure the theme without
	// a session's ac.Ui.PanelOpacity override, and put the player's value back afterwards.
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
	// Each variant is painted under the session contrast override (never the player's setting).
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	auto Tint = [](const FSlateBrush& Brush) { return Brush.TintColor.GetSpecifiedColor(); };

	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		auto Get = [&Theme, bHighContrast](const TCHAR* Token) { return Theme->Get(Token, bHighContrast); };
		const FSrgb Panel = Over(FSrgb(), Get(TEXT("color.panel")));
		for (const EAcUiButtonRole Role : AcUiKitButtonTests::AllRoles)
		{
			const TCHAR* Name = AcUiKitButtonTests::RoleName(Role);
			const AcUiKitStyle::FButtonPaint Paint = AcUiKitStyle::ResolveButton(Role, bHighContrast);
			struct FState
			{
				const TCHAR* What;
				FLinearColor Fill;
				FLinearColor Label;
			};
			const FState States[] = {
				{TEXT("at rest"), Paint.Fill, Paint.Label},
				{TEXT("under the pointer"), Paint.HoverFill, Paint.LabelHovered},
				{TEXT("pressed"), Paint.PressedFill, Paint.LabelHovered},
			};
			for (const FState& State : States)
			{
				const FSrgb Plate = State.Fill.A > 0.0f ? Over(Panel, State.Fill) : Panel;
				const double Ratio = Contrast(Over(Plate, State.Label), Plate);
				TestTrue(FString::Printf(TEXT("%s %s: the label %s is %.2f:1 on its plate (needs 4.5)"), Variant, Name,
					State.What, Ratio), Ratio >= 4.5);
			}
			const FSrgb DisabledPlate = Paint.DisabledFill.A > 0.0f ? Over(Panel, Paint.DisabledFill) : Panel;
			AddInfo(FString::Printf(TEXT("%s %s: a disabled label is %.2f:1 on its plate (before Slate's disabled dim)"),
				Variant, Name, Contrast(Over(DisabledPlate, Paint.LabelDisabled), DisabledPlate)));

			// A built button paints exactly this: its plates, and its label in the button's
			// foreground for each state (never a registered legacy text colour).
			UAcUiButton* Button = AcUiKitButtonTests::MakeButton(TEXT("KitTestRole"), Role, TEXT("Label"));
			const FButtonStyle& Style = Button->GetStyle();
			if (Paint.Fill.A > 0.0f)
			{
				TestEqual(FString::Printf(TEXT("%s %s: the plate at rest"), Variant, Name), Tint(Style.Normal), Paint.Fill);
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s %s: no plate at rest"), Variant, Name),
					Style.Normal.DrawAs == ESlateBrushDrawType::NoDrawType);
			}
			TestEqual(FString::Printf(TEXT("%s %s: the plate under the pointer"), Variant, Name), Tint(Style.Hovered),
				Paint.HoverFill);
			TestEqual(FString::Printf(TEXT("%s %s: the label at rest"), Variant, Name),
				Style.NormalForeground.GetSpecifiedColor(), Paint.Label);
			TestEqual(FString::Printf(TEXT("%s %s: the label under the pointer"), Variant, Name),
				Style.HoveredForeground.GetSpecifiedColor(), Paint.LabelHovered);
			TestEqual(FString::Printf(TEXT("%s %s: the label disabled"), Variant, Name),
				Style.DisabledForeground.GetSpecifiedColor(), Paint.LabelDisabled);
			TestTrue(FString::Printf(TEXT("%s %s: the label takes the button's foreground"), Variant, Name),
				Button->GetLabelText() != nullptr && Button->GetLabelText()->GetColorAndOpacity().IsColorSpecified() == false);
		}

		// The tokens each role paints with (the frame close's too).
		using AcUiKitStyle::ResolveButton;
		const AcUiKitStyle::FButtonPaint Secondary = ResolveButton(EAcUiButtonRole::Secondary, bHighContrast);
		const AcUiKitStyle::FButtonPaint Primary = ResolveButton(EAcUiButtonRole::Primary, bHighContrast);
		const AcUiKitStyle::FButtonPaint Destructive = ResolveButton(EAcUiButtonRole::Destructive, bHighContrast);
		const AcUiKitStyle::FButtonPaint Ghost = ResolveButton(EAcUiButtonRole::Ghost, bHighContrast);
		const AcUiKitStyle::FButtonPaint Icon = ResolveButton(EAcUiButtonRole::Icon, bHighContrast);
		const AcUiKitStyle::FButtonPaint Compact = ResolveButton(EAcUiButtonRole::Compact, bHighContrast);
		TestTrue(FString::Printf(TEXT("%s: Compact is button.compactFill with the button.edge hairline"), Variant),
			Compact.Fill == Get(TEXT("button.compactFill")) && Compact.Edge == Get(TEXT("button.edge")));
		TestTrue(FString::Printf(TEXT("%s: Secondary is button.fill with the button.edge hairline"), Variant),
			Secondary.Fill == Get(TEXT("button.fill")) && Secondary.Edge == Get(TEXT("button.edge")));
		const FLinearColor Accent = Get(TEXT("color.accent"));
		TestTrue(FString::Printf(TEXT("%s: Primary is button.primaryFill with a horn edge"), Variant),
			Primary.Fill == Get(TEXT("button.primaryFill")) &&
			Primary.Edge.Equals(FLinearColor(Accent.R, Accent.G, Accent.B, 0.75f)));
		TestTrue(FString::Printf(TEXT("%s: Destructive is button.destructiveFill with button.destructiveEdge"), Variant),
			Destructive.Fill == Get(TEXT("button.destructiveFill")) && Destructive.Edge == Get(TEXT("button.destructiveEdge")));
		for (const AcUiKitStyle::FButtonPaint* Plated : {&Secondary, &Primary, &Destructive, &Compact})
		{
			TestTrue(FString::Printf(TEXT("%s: a disabled plate is button.disabledFill with a muted label"), Variant),
				Plated->DisabledFill == Get(TEXT("button.disabledFill")) &&
				Plated->LabelDisabled == Get(TEXT("color.textMuted")));
		}
		TestTrue(FString::Printf(TEXT("%s: Ghost has no plate at rest and the raised plate under the pointer"), Variant),
			Ghost.Fill.A == 0.0f && Ghost.HoverFill == Get(TEXT("color.panelRaised")) && Ghost.Label == Get(TEXT("color.text")));
		TestTrue(FString::Printf(TEXT("%s: Icon is the close control: a muted glyph that lifts to body text on the "
			"raised plate"), Variant), Icon.Fill.A == 0.0f && Icon.Label == Get(TEXT("color.textMuted")) &&
			Icon.LabelHovered == Get(TEXT("color.text")) && Icon.HoverFill == Get(TEXT("color.panelRaised")));
		for (const FLinearColor& Part : {Icon.Label, Icon.LabelHovered, Icon.HoverFill, Icon.PressedFill})
		{
			TestFalse(FString::Printf(TEXT("%s: no part of an Icon button is red"), Variant), AcUiContrastTest::IsRed(Part));
		}
		const FAcUiWindowFramePaint Frame = UAcUiWindowFrame::ResolvePaint(bHighContrast);
		TestTrue(FString::Printf(TEXT("%s: the frame's close paint is the Icon role's"), Variant),
			Frame.CloseGlyph == Icon.Label && Frame.CloseGlyphHovered == Icon.LabelHovered &&
			Frame.CloseHoverFill == Icon.HoverFill);
	}
	return true;
}

// A toggled glyph button (Icon, Compact) is lit on the active-toggle plate in both contrasts: its
// glyph reads at 4.5:1 at rest, under the pointer and pressed, its horn edge stands out from the panel
// at 3:1, and a disabled one paints as its role. A word role keeps its paint, and toggling back paints
// exactly what a button never toggled paints. A contrast change repaints a built toggled button.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonToggledPaintTest,
	"Mattekar.UI.Kit.Button.ToggledPaint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonToggledPaintTest::RunTest(const FString& Parameters)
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
	const auto Tint = [](const FSlateBrush& Brush) { return Brush.TintColor.GetSpecifiedColor(); };
	// Two styles paint alike: the same plates (fill, outline, shape) and label colours in every state.
	const auto SamePaint = [](const FButtonStyle& A, const FButtonStyle& B)
	{
		const auto SamePlate = [](const FSlateBrush& X, const FSlateBrush& Y)
		{
			return X.DrawAs == Y.DrawAs && X.TintColor == Y.TintColor && X.OutlineSettings == Y.OutlineSettings;
		};
		return SamePlate(A.Normal, B.Normal) && SamePlate(A.Hovered, B.Hovered) && SamePlate(A.Pressed, B.Pressed) &&
			SamePlate(A.Disabled, B.Disabled) && A.NormalForeground == B.NormalForeground &&
			A.HoveredForeground == B.HoveredForeground && A.PressedForeground == B.PressedForeground &&
			A.DisabledForeground == B.DisabledForeground && A.NormalPadding == B.NormalPadding &&
			A.PressedPadding == B.PressedPadding;
	};

	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		const auto Get = [&Theme, bHighContrast](const TCHAR* Token) { return Theme->Get(Token, bHighContrast); };
		const FSrgb Panel = Over(FSrgb(), Get(TEXT("color.panel")));
		for (const EAcUiButtonRole Role : AcUiKitButtonTests::AllRoles)
		{
			const TCHAR* Name = AcUiKitButtonTests::RoleName(Role);
			const bool bGlyph = Role == EAcUiButtonRole::Icon || Role == EAcUiButtonRole::Compact;
			const AcUiKitStyle::FButtonPaint Plain = AcUiKitStyle::ResolveButton(Role, bHighContrast);
			const AcUiKitStyle::FButtonPaint Lit = AcUiKitStyle::ResolveButton(Role, bHighContrast, true);
			UAcUiButton* Never = AcUiKitButtonTests::MakeButton(TEXT("KitTestUntoggled"), Role, TEXT("+"));
			UAcUiButton* Button = AcUiKitButtonTests::MakeButton(TEXT("KitTestToggled"), Role, TEXT("+"));
			TestFalse(FString::Printf(TEXT("%s %s: a new button is not toggled"), Variant, Name), Button->IsToggled());
			Button->SetToggled(true);
			TestTrue(FString::Printf(TEXT("%s %s: SetToggled shows it as on"), Variant, Name), Button->IsToggled());
			if (!bGlyph)
			{
				TestTrue(FString::Printf(TEXT("%s %s: a word role keeps its paint when toggled"), Variant, Name),
					SamePaint(Button->GetStyle(), Never->GetStyle()));
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s %s: lit on color.accentPlate with a color.accent edge and the glyph "
					"in color.text"), Variant, Name), Lit.Fill == Get(TEXT("color.accentPlate")) &&
					Lit.Edge == Get(TEXT("color.accent")) && Lit.Label == Get(TEXT("color.text")) &&
					Lit.HoverEdge == Get(TEXT("color.accentStrong")));
				TestTrue(FString::Printf(TEXT("%s %s: a disabled toggled button paints as its role"), Variant, Name),
					Lit.DisabledFill == Plain.DisabledFill && Lit.DisabledEdge == Plain.DisabledEdge &&
					Lit.LabelDisabled == Plain.LabelDisabled);
				const TPair<const TCHAR*, FLinearColor> Plates[] = {{TEXT("at rest"), Lit.Fill},
					{TEXT("under the pointer"), Lit.HoverFill}, {TEXT("pressed"), Lit.PressedFill}};
				for (const TPair<const TCHAR*, FLinearColor>& State : Plates)
				{
					const FSrgb Plate = Over(Panel, State.Value);
					const double Ratio = Contrast(Over(Plate, Lit.Label), Plate);
					TestTrue(FString::Printf(TEXT("%s %s: the lit glyph %s is %.2f:1 on its plate (needs 4.5)"), Variant,
						Name, State.Key, Ratio), Ratio >= 4.5);
				}
				for (const FLinearColor& Edge : {Lit.Edge, Lit.HoverEdge})
				{
					const double Ratio = Contrast(Over(Panel, Edge), Panel);
					TestTrue(FString::Printf(TEXT("%s %s: the lit edge is %.2f:1 beside the panel (needs 3)"), Variant,
						Name, Ratio), Ratio >= 3.0);
				}
				const FButtonStyle& Style = Button->GetStyle();
				TestEqual(FString::Printf(TEXT("%s %s: the built button rests on the lit plate"), Variant, Name),
					Tint(Style.Normal), Lit.Fill);
				TestEqual(FString::Printf(TEXT("%s %s: with the lit edge"), Variant, Name),
					Style.Normal.OutlineSettings.Color.GetSpecifiedColor(), Lit.Edge);
				TestEqual(FString::Printf(TEXT("%s %s: and the lit glyph"), Variant, Name),
					Style.NormalForeground.GetSpecifiedColor(), Lit.Label);
			}
			Button->SetToggled(false);
			TestFalse(FString::Printf(TEXT("%s %s: SetToggled(false) shows it as off"), Variant, Name),
				Button->IsToggled());
			TestTrue(FString::Printf(TEXT("%s %s: toggled back, it paints as a button never toggled"), Variant, Name),
				SamePaint(Button->GetStyle(), Never->GetStyle()));
		}
	}

	// A built toggled button repaints lit in the other contrast.
	AcUiPresentation::SetHighContrastOverride(false);
	UAcUiButton* Built = AcUiKitButtonTests::MakeButton(TEXT("KitTestToggledBuilt"), EAcUiButtonRole::Icon, TEXT("+"));
	Built->SetAccessibleLabel(FText::FromString(TEXT("Follow")));
	Built->TakeWidget();
	Built->SetToggled(true);
	AcUiPresentation::SetHighContrastOverride(true);
	TestEqual(TEXT("a contrast change repaints the lit plate"), Tint(Built->GetStyle().Normal),
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Icon, true, true).Fill);
	return true;
}

// A kit button never takes the keyboard: the widget and its Slate button refuse focus.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonNotFocusableTest,
	"Mattekar.UI.Kit.Button.NotFocusable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonNotFocusableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiButton* Button = AcUiKitButtonTests::MakeButton(TEXT("KitTestFocus"), EAcUiButtonRole::Primary, TEXT("Accept"));
	TestFalse(TEXT("the button is not focusable"), Button->GetIsFocusable());
	const TSharedRef<SWidget> Slate = Button->TakeWidget();
	ON_SCOPE_EXIT { Button->ReleaseSlateResources(true); };
	TestFalse(TEXT("nor is its Slate button"), Slate->SupportsKeyboardFocus());
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the live focus check is skipped"));
		return true;
	}
	AcUiKitButtonTests::FKeyHost Host(Slate);
	FSlateApplication::Get().SetKeyboardFocus(Slate, EFocusCause::SetDirectly);
	TestFalse(TEXT("asked to focus it, Slate does not"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Slate);
	return true;
}

// Space never presses a kit button: no key reaches a button that cannot hold focus. A focusable
// engine button beside it shows that the host routes Space to what it focuses.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonSpaceTest,
	"Mattekar.UI.Kit.Button.SpaceNeverPresses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonSpaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	UAcUiButton* Button = AcUiKitButtonTests::MakeButton(TEXT("KitTestSpace"), EAcUiButtonRole::Secondary, TEXT("Next"));
	int32 KitClicks = 0;
	Button->OnPayloadClicked().AddLambda([&KitClicks](UAcUiButton&, const FAcUiPayload&) { ++KitClicks; });
	const TSharedRef<SWidget> KitSlate = Button->TakeWidget();
	ON_SCOPE_EXIT { Button->ReleaseSlateResources(true); };
	int32 ControlClicks = 0;
	const TSharedRef<SButton> Control = SNew(SButton)
		.IsFocusable(true)
		.OnClicked_Lambda([&ControlClicks]() { ++ControlClicks; return FReply::Handled(); });
	const TSharedRef<SVerticalBox> Column = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[KitSlate]
		+ SVerticalBox::Slot().AutoHeight()[Control];
	AcUiKitButtonTests::FKeyHost Host(Column);
	FSlateApplication& Slate = FSlateApplication::Get();

	Slate.SetKeyboardFocus(Control, EFocusCause::SetDirectly);
	AcUiKitButtonTests::FKeyHost::Press(EKeys::SpaceBar);
	TestEqual(TEXT("the host routes Space to a focused, focusable button"), ControlClicks, 1);

	Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
	Slate.SetKeyboardFocus(KitSlate, EFocusCause::SetDirectly);
	AcUiKitButtonTests::FKeyHost::Press(EKeys::SpaceBar);
	AcUiKitButtonTests::FKeyHost::Press(EKeys::Enter);
	TestEqual(TEXT("Space (or Enter) never presses a kit button"), KitClicks, 0);
	Button->OnClicked.Broadcast();
	TestEqual(TEXT("while a click still does"), KitClicks, 1);
	return true;
}

// A shell-focusable button (the pre-world's; ADR 0046 section 6) takes the keyboard: Enter and Space
// press it, it draws the shell focus edge (2 px color.text) on its plates while it holds the keyboard
// and not after, a contrast repaint keeps the edge, and the choice is build time only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonShellFocusableTest,
	"Mattekar.UI.Kit.Button.ShellFocusable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonShellFocusableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorContrast); };
	AcUiPresentation::SetHighContrastOverride(false);
	UAcUiButton* Button = AcUiKitButtonTests::MakeButton(TEXT("KitTestShell"), EAcUiButtonRole::Secondary, TEXT("Enter"));
	Button->SetShellFocusable(true);
	int32 Clicks = 0;
	Button->OnPayloadClicked().AddLambda([&Clicks](UAcUiButton&, const FAcUiPayload&) { ++Clicks; });
	const TSharedRef<SWidget> Slate = Button->TakeWidget();
	ON_SCOPE_EXIT { Button->ReleaseSlateResources(true); };
	TestTrue(TEXT("a shell button is focusable"), Button->GetIsFocusable() && Slate->SupportsKeyboardFocus());
	const auto EdgeIs = [Button](bool bHighContrast)
	{
		const FButtonStyle& Style = Button->GetStyle();
		const FLinearColor Edge = AcUiKitStyle::ShellFocusEdge(bHighContrast);
		for (const FSlateBrush* Brush : {&Style.Normal, &Style.Hovered, &Style.Pressed})
		{
			if (Brush->OutlineSettings.Width != AcUiKitMetrics::ShellFocusEdgeWidth ||
				!Brush->OutlineSettings.Color.GetSpecifiedColor().Equals(Edge))
			{
				return false;
			}
		}
		return true;
	};
	TestFalse(TEXT("no focus edge before it has the keyboard"), EdgeIs(false) || Button->IsShowingShellFocus());

	AcUiKitButtonTests::FKeyHost Host(Slate);
	FSlateApplication& App = FSlateApplication::Get();
	App.SetKeyboardFocus(Slate, EFocusCause::Navigation);
	TestTrue(TEXT("asked to focus it, Slate does"), App.GetKeyboardFocusedWidget() == Slate);
	TestTrue(TEXT("and it draws the focus edge on each plate"), Button->IsShowingShellFocus() && EdgeIs(false));
	AcUiKitButtonTests::FKeyHost::Press(EKeys::Enter);
	TestEqual(TEXT("Enter presses it"), Clicks, 1);
	AcUiKitButtonTests::FKeyHost::Press(EKeys::SpaceBar);
	TestEqual(TEXT("so does Space"), Clicks, 2);

	AcUiPresentation::SetHighContrastOverride(true);
	TestTrue(TEXT("a contrast repaint keeps the edge, in the new contrast"), EdgeIs(true));

	App.ClearKeyboardFocus(EFocusCause::SetDirectly);
	TestFalse(TEXT("losing the keyboard clears it"), Button->IsShowingShellFocus() || EdgeIs(true));

	// #7714: a click focuses it too, and shows no edge; the keyboard's next focus does.
	App.SetKeyboardFocus(Slate, EFocusCause::Mouse);
	TestTrue(TEXT("a click's focus is the button's"), App.GetKeyboardFocusedWidget() == Slate);
	TestFalse(TEXT("but draws no focus edge"), Button->IsShowingShellFocus() || EdgeIs(true));
	AcUiKitButtonTests::FKeyHost::Press(EKeys::SpaceBar);
	TestTrue(TEXT("a key on it after the click hands it to the keyboard, edge and all"),
		Button->IsShowingShellFocus() && EdgeIs(true));
	App.ClearKeyboardFocus(EFocusCause::SetDirectly);
	App.SetKeyboardFocus(Slate, EFocusCause::Navigation);
	TestTrue(TEXT("the keyboard's focus after it draws the edge"), Button->IsShowingShellFocus() && EdgeIs(true));
	App.ClearKeyboardFocus(EFocusCause::SetDirectly);

	AddExpectedMessage(TEXT("SetShellFocusable is build time only"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	Button->SetShellFocusable(false);
	TestTrue(TEXT("once built, the choice is refused"), Button->IsShellFocusable());
	return true;
}

// An Icon-role button speaks its accessible label and shows it as its tooltip; one shown without
// is reported, once. The frame's close control reads "Close <title>" and follows the title.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonIconAccessibleTest,
	"Mattekar.UI.Kit.Button.IconRoleHasAccessibleText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonIconAccessibleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Glyph = FString::Chr(static_cast<TCHAR>(0x00D7));
	AddExpectedMessage(TEXT("has no accessible label"), EAutomationExpectedMessageFlags::Contains, 1);
	UAcUiButton* Bare = AcUiKitButtonTests::MakeButton(TEXT("KitTestIconBare"), EAcUiButtonRole::Icon, *Glyph);
	Bare->TakeWidget();
	Bare->ReleaseSlateResources(true);
	Bare->TakeWidget();
	Bare->ReleaseSlateResources(true);

	UAcUiButton* Labelled = AcUiKitButtonTests::MakeButton(TEXT("KitTestIcon"), EAcUiButtonRole::Icon, *Glyph);
	Labelled->SetAccessibleLabel(FText::FromString(TEXT("Zoom in")));
	const TSharedRef<SWidget> Slate = Labelled->TakeWidget();
	ON_SCOPE_EXIT { Labelled->ReleaseSlateResources(true); };
	TestEqual(TEXT("the button keeps its accessible label"), Labelled->GetAccessibleLabel().ToString(),
		FString(TEXT("Zoom in")));
	TestEqual(TEXT("which is its tooltip"), UAcTooltipWidget::GetText(Labelled).ToString(), FString(TEXT("Zoom in")));
#if WITH_ACCESSIBILITY
	TestEqual(TEXT("and what a screen reader says"), Labelled->GetAccessibleText().ToString(), FString(TEXT("Zoom in")));
#endif

	UAcUiWindowFrame* Frame = NewObject<UAcUiWindowFrame>(GetTransientPackage());
	Frame->SetTitle(FText::FromString(TEXT("Magic")));
	Frame->TakeWidget();
	ON_SCOPE_EXIT { Frame->ReleaseSlateResources(true); };
	UAcUiButton* Close = Frame->GetCloseButton();
	if (!TestNotNull(TEXT("the frame builds its close control"), Close))
	{
		return false;
	}
	TestTrue(TEXT("a kit button in the Icon role, under its tooling name"), Close->GetRole() == EAcUiButtonRole::Icon &&
		Close->GetFName() == FName(TEXT("WindowClose")));
	TestEqual(TEXT("it reads Close <title>"), Close->GetAccessibleLabel().ToString(), FString(TEXT("Close Magic")));
	Frame->SetTitle(FText::FromString(TEXT("Journal")));
	TestEqual(TEXT("and follows the title"), Close->GetAccessibleLabel().ToString(), FString(TEXT("Close Journal")));
#if WITH_ACCESSIBILITY
	TestEqual(TEXT("to a screen reader too"), Close->GetAccessibleText().ToString(), FString(TEXT("Close Journal")));
#endif
	return true;
}

// The kit's label-fit rule: a label is one line, and given less room than it wants it scales down to
// fit its button (never wrapping, clipping or growing); a label that fits paints at its own size.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonLabelFitTest,
	"Mattekar.UI.Kit.Button.LabelFitsItsButton",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonLabelFitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted label checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);

	UAcUiButton* Short = AcUiKitButtonTests::MakeButton(TEXT("KitTestFitShort"), EAcUiButtonRole::Secondary, TEXT("Quit"));
	UAcUiButton* Long = AcUiKitButtonTests::MakeButton(TEXT("KitTestFitLong"), EAcUiButtonRole::Primary,
		TEXT("Create with unused attributes"));
	UAcUiButton* Shell = NewObject<UAcUiButton>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiButton::StaticClass(), FName(TEXT("KitTestFitShell"))));
	Shell->SetShellFocusable(true);
	Shell->SetRole(EAcUiButtonRole::Destructive);
	Shell->SetLabel(FText::FromString(TEXT("Delete character")));
	// The shell button's box is sized to it once measured at Text Scale 1.
	float ShellBoxWidth = 1000.0f;
	// A label given uneven room (a window keeps the trailing 40 units for a key hint, #2225).
	UAcUiButton* Padded = AcUiKitButtonTests::MakeButton(TEXT("KitTestFitPadded"), EAcUiButtonRole::Compact,
		TEXT("Spend every unused attribute"));
	constexpr float PaddedTrailing = 40.0f;
	if (UButtonSlot* PaddedSlot = Cast<UButtonSlot>(Padded->GetContentSlot()))
	{
		PaddedSlot->SetPadding(FMargin(0.0f, 0.0f, PaddedTrailing, 0.0f));
	}

	FHudLayoutTestViewport Viewport;
	Viewport.Layer->AddSlot()
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SBox).WidthOverride(400.0f)[Short->TakeWidget()]
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SBox).WidthOverride(120.0f)[Long->TakeWidget()]
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SBox).WidthOverride_Lambda([&ShellBoxWidth]() { return FOptionalSize(ShellBoxWidth); })
			[
				Shell->TakeWidget()
			]
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SBox).WidthOverride(160.0f)[Padded->TakeWidget()]
		]
	];
	ON_SCOPE_EXIT
	{
		for (UAcUiButton* Button : {Short, Long, Shell, Padded})
		{
			Button->ReleaseSlateResources(true);
		}
	};
	// Paint a few frames after every change (a new font settles its measure); the last check paints once.
	const auto Paint = [&Viewport](int32 Frames = 3)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(800, 600));
		}
	};
	const auto FindRun = [&Viewport](const UAcUiButton& Button, FAcUiTextRun& OutRun)
	{
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		AcUiTextCheck::CollectSlateRuns(Viewport.Layer.Get(), FVector2D::ZeroVector, Runs, bTruncated);
		const FString Label = Button.GetLabel().ToString();
		if (const FAcUiTextRun* Found = Runs.FindByPredicate([&Label](const FAcUiTextRun& Run) { return Run.Text == Label; }))
		{
			OutRun = *Found;
			return true;
		}
		return false;
	};
	const auto ButtonRect = [](const UAcUiButton& Button)
	{
		const FGeometry& Geometry = Button.GetCachedGeometry();
		const FVector2D Min = FVector2D(Geometry.GetAbsolutePosition());
		return FSlateRect(Min, Min + FVector2D(Geometry.GetAbsoluteSize()));
	};
	const auto LabelWants = [](const UAcUiButton& Button)
	{
		return static_cast<float>(Button.GetLabelText()->GetDesiredSize().X);
	};
	// Fitted: nothing cut off, on one line, inside its button, and painted narrower than it wants.
	const auto ExpectFitted = [&](const TCHAR* When, const UAcUiButton& Button)
	{
		FAcUiTextRun Run;
		if (!TestTrue(FString::Printf(TEXT("%s: its label is painted"), When), FindRun(Button, Run)))
		{
			return;
		}
		TestEqual(FString::Printf(TEXT("%s: nothing is cut off"), When), Run.OverflowPx, 0);
		const FSlateRect Plate = ButtonRect(Button);
		TestTrue(FString::Printf(TEXT("%s: the label (%d,%d..%d,%d) lies inside its button (%.1f,%.1f..%.1f,%.1f)"), When,
			Run.RectPx.Min.X, Run.RectPx.Min.Y, Run.RectPx.Max.X, Run.RectPx.Max.Y, Plate.Left, Plate.Top, Plate.Right,
			Plate.Bottom),
			Run.RectPx.Min.X >= Plate.Left - 0.5f && Run.RectPx.Max.X <= Plate.Right + 0.5f &&
			Run.RectPx.Min.Y >= Plate.Top - 0.5f && Run.RectPx.Max.Y <= Plate.Bottom + 0.5f);
		TestTrue(FString::Printf(TEXT("%s: it is scaled down (%d painted, %.1f wanted)"), When, Run.RectPx.Width(),
			LabelWants(Button)), Run.RectPx.Width() < LabelWants(Button) - 1.0f);
	};

	Paint();
	// (a) A short label in a wide button paints at its own size.
	FAcUiTextRun ShortRun;
	if (TestTrue(TEXT("the short label is painted"), FindRun(*Short, ShortRun)))
	{
		TestEqual(TEXT("the short label is not cut off"), ShortRun.OverflowPx, 0);
		TestTrue(FString::Printf(TEXT("and is not shrunk (%d painted, %.1f wanted)"), ShortRun.RectPx.Width(),
			LabelWants(*Short)), FMath::Abs(ShortRun.RectPx.Width() - LabelWants(*Short)) <= 1.0f);
	}
	// (b) A long label in a narrow button shrinks to fit.
	TestTrue(FString::Printf(TEXT("the long label wants more than its 120-unit button (%.1f)"), LabelWants(*Long)),
		LabelWants(*Long) > 120.0f);
	ExpectFitted(TEXT("a long label"), *Long);
	// (b2) Given uneven room, it shrinks into that room and stays inside it, centred there (#2225: Slate's
	// slot centring put it off by the padding's whole difference, past the button's leading edge).
	ExpectFitted(TEXT("a label with trailing room kept"), *Padded);
	FAcUiTextRun PaddedRun;
	if (FindRun(*Padded, PaddedRun))
	{
		const FSlateRect Plate = ButtonRect(*Padded);
		const float RoomLeft = Plate.Left + AcUiKitMetrics::CompactPaddingX;
		const float RoomRight = Plate.Right - AcUiKitMetrics::CompactPaddingX - PaddedTrailing;
		TestTrue(FString::Printf(TEXT("it ends before the kept room (%d..%d in %.1f..%.1f)"), PaddedRun.RectPx.Min.X,
			PaddedRun.RectPx.Max.X, RoomLeft, RoomRight),
			PaddedRun.RectPx.Min.X >= RoomLeft - 0.5f && PaddedRun.RectPx.Max.X <= RoomRight + 0.5f);
		TestTrue(FString::Printf(TEXT("centred in its room (%.1f, room centre %.1f)"),
			(PaddedRun.RectPx.Min.X + PaddedRun.RectPx.Max.X) * 0.5f, (RoomLeft + RoomRight) * 0.5f),
			FMath::Abs((PaddedRun.RectPx.Min.X + PaddedRun.RectPx.Max.X) * 0.5f - (RoomLeft + RoomRight) * 0.5f) <= 1.0f);
	}

	// (c) A shell button whose label fits at Text Scale 1 shrinks at 1.5 rather than spill.
	ShellBoxWidth = static_cast<float>(Shell->GetDesiredSize().X);
	Paint();
	FAcUiTextRun ShellRun;
	if (TestTrue(TEXT("the shell label is painted"), FindRun(*Shell, ShellRun)))
	{
		TestEqual(TEXT("at Text Scale 1 it fits"), ShellRun.OverflowPx, 0);
		TestTrue(TEXT("unshrunk"), FMath::Abs(ShellRun.RectPx.Width() - LabelWants(*Shell)) <= 1.0f);
	}
	AcUiPresentation::SetTextScaleOverride(1.5f);
	Paint();
	TestTrue(FString::Printf(TEXT("at Text Scale 1.5 the label (%.1f) would not fit its box (%.1f)"), LabelWants(*Shell),
		ShellBoxWidth), LabelWants(*Shell) + 2.0f * AcUiKitMetrics::ShellButtonPaddingX > ShellBoxWidth);
	ExpectFitted(TEXT("a shell label at Text Scale 1.5"), *Shell);
	TestTrue(TEXT("the shell button keeps its box's width (the label never grows it)"),
		FMath::Abs(static_cast<float>(Shell->GetCachedGeometry().GetLocalSize().X) - ShellBoxWidth) <= 0.5f);

	// The fit follows the frame it is laid out in: a button narrowed fits its label in that same frame,
	// never at a scale kept from an earlier paint (a UScaleBox's one-frame lag left labels spilling,
	// small or blank).
	ShellBoxWidth *= 0.6f;
	Paint(1);
	ExpectFitted(TEXT("a shell label in its first frame after its button narrowed"), *Shell);
	return true;
}

// A Compact button labelled with an image glyph (the menu bar's, #2247): the image is its content in place of
// the text label, at the size asked for whatever the Text Scale, tinted by the button's foreground (color.text
// at rest, the role's muted colour disabled) and in color.accent on the toggled plate; null brings the text
// label back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonCompactImageLabelTest,
	"Mattekar.UI.Kit.Button.CompactImageLabel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonCompactImageLabelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(PriorScale);
		AcUiPresentation::SetHighContrastOverride(PriorContrast);
	};
	UAcUiButton* Button = AcUiKitButtonTests::MakeButton(TEXT("KitTestCompactImage"), EAcUiButtonRole::Compact, TEXT("+"));
	UTexture2D* Glyph = UTexture2D::CreateTransient(4, 4);
	if (!TestTrue(TEXT("a button and a texture"), Button && Glyph && Button->GetLabelText()))
	{
		return false;
	}
	TestNull(TEXT("a text label has no image"), Button->GetLabelImage());
	Button->SetImageLabel(Glyph, 28.0f);
	const UImage* Image = Button->GetLabelImage();
	if (!TestNotNull(TEXT("SetImageLabel gives it an image"), Image))
	{
		return false;
	}
	TestTrue(TEXT("the image is the button's content"), Button->GetContent() == Image);
	TestTrue(TEXT("drawing the texture at the size asked"), Image->GetBrush().GetResourceObject() == Glyph &&
		Image->GetBrush().ImageSize.Equals(FVector2D(28.0, 28.0)));
	TestTrue(TEXT("tinted by the button's foreground"), !Image->GetBrush().TintColor.IsColorSpecified());
	const UButtonSlot* ImageSlot = Cast<UButtonSlot>(Button->GetContentSlot());
	TestTrue(TEXT("centred on the plate, framed by the role's padding alone"), ImageSlot &&
		ImageSlot->GetHorizontalAlignment() == HAlign_Center && ImageSlot->GetVerticalAlignment() == VAlign_Center &&
		ImageSlot->GetPadding() == FMargin(0.0f));
	AcUiPresentation::SetTextScaleOverride(1.5f);
	Button->SetImageLabel(Glyph, 28.0f);
	TestTrue(TEXT("Text Scale does not grow it"), Button->GetLabelImage()->GetBrush().ImageSize.Equals(FVector2D(28.0, 28.0)));

	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const FLinearColor Text = AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text, bHighContrast);
		const FLinearColor Accent = AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, bHighContrast);
		const FLinearColor Muted = AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::TextMuted, bHighContrast);
		Button->SetToggled(false);
		Button->SetRole(EAcUiButtonRole::Compact);
		const FButtonStyle Rest = Button->GetStyle();
		TestTrue(FString::Printf(TEXT("%s: at rest in color.text"), Variant),
			Rest.NormalForeground.GetSpecifiedColor().Equals(Text));
		TestTrue(FString::Printf(TEXT("%s: disabled in the muted colour"), Variant),
			Rest.DisabledForeground.GetSpecifiedColor().Equals(Muted));
		Button->SetToggled(true);
		const FButtonStyle Lit = Button->GetStyle();
		const AcUiKitStyle::FButtonPaint Plate = AcUiKitStyle::ResolveButton(EAcUiButtonRole::Compact, bHighContrast, true);
		TestTrue(FString::Printf(TEXT("%s: toggled, the glyph is color.accent"), Variant),
			Lit.NormalForeground.GetSpecifiedColor().Equals(Accent) && Lit.HoveredForeground.GetSpecifiedColor().Equals(Accent) &&
			Lit.PressedForeground.GetSpecifiedColor().Equals(Accent));
		TestTrue(FString::Printf(TEXT("%s: on the toggled plate"), Variant), Lit.Normal == AcUiKitStyle::MakeButtonStyle(
			Plate, EAcUiButtonRole::Compact).Normal);
		TestTrue(FString::Printf(TEXT("%s: disabled shows no state"), Variant),
			Lit.DisabledForeground.GetSpecifiedColor().Equals(Muted));
	}

	Button->SetImageLabel(nullptr, 28.0f);
	TestNull(TEXT("null clears the image"), Button->GetLabelImage());
	TestTrue(TEXT("and the text label is back"), Button->GetContent() && Button->GetContent() == Button->GetLabelText()->GetParent());
	Button->SetToggled(true);
	TestTrue(TEXT("a toggled text glyph keeps color.text"), Button->GetStyle().NormalForeground.GetSpecifiedColor().Equals(
		AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text, AcUiPresentation::IsHighContrast())));
	return true;
}

// A Swatch button (#2156) is its colour inside a thin ring: the button.edge hairline and no plate at rest, the
// raised plate under the pointer, and, toggled (the colour chosen), a solid horn ring that stands out from the
// panel at 3:1 in both contrasts. It carries no label, so it is a glyph role: its accessible label is required.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonSwatchPaintTest,
	"Mattekar.UI.Kit.Button.SwatchPaint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonSwatchPaintTest::RunTest(const FString& Parameters)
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
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		const auto Get = [&Theme, bHighContrast](const TCHAR* Token) { return Theme->Get(Token, bHighContrast); };
		const FSrgb Panel = Over(FSrgb(), Get(TEXT("color.panel")));
		const AcUiKitStyle::FButtonPaint Rest = AcUiKitStyle::ResolveButton(EAcUiButtonRole::Swatch, bHighContrast);
		const AcUiKitStyle::FButtonPaint Chosen =
			AcUiKitStyle::ResolveButton(EAcUiButtonRole::Swatch, bHighContrast, true);
		TestTrue(FString::Printf(TEXT("%s: at rest no plate, the button.edge hairline"), Variant),
			Rest.Fill.A == 0.0f && Rest.Edge == Get(TEXT("button.edge")));
		TestEqual(FString::Printf(TEXT("%s: the raised plate under the pointer"), Variant), Rest.HoverFill,
			Get(TEXT("color.panelRaised")));
		TestTrue(FString::Printf(TEXT("%s: chosen, a solid color.accent ring"), Variant),
			Chosen.Fill == Get(TEXT("color.accent")) && Chosen.HoverEdge == Get(TEXT("color.accentStrong")));
		const double Ratio = Contrast(Over(Panel, Chosen.Fill), Panel);
		TestTrue(FString::Printf(TEXT("%s: the chosen ring is %.2f:1 beside the panel (needs 3)"), Variant, Ratio),
			Ratio >= 3.0);
		UAcUiButton* Swatch = AcUiKitButtonTests::MakeButton(TEXT("KitTestSwatch"), EAcUiButtonRole::Swatch, TEXT(""));
		TestTrue(FString::Printf(TEXT("%s: a swatch is a glyph role (it needs an accessible label)"), Variant),
			Swatch->IsGlyphRole());
		TestEqual(FString::Printf(TEXT("%s: the ring is the kit's swatch inset"), Variant),
			Swatch->GetStyle().NormalPadding, FMargin(AcUiKitMetrics::SwatchInset));
		Swatch->SetToggled(true);
		TestEqual(FString::Printf(TEXT("%s: a toggled swatch rests in its ring"), Variant),
			Swatch->GetStyle().Normal.TintColor.GetSpecifiedColor(), Chosen.Fill);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
