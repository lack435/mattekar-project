#include "AcHudPanel.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcMagicWidget.h"
#include "AcJumpBar.h"
#include "AcTestScratch.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiClassicArt.h"
#include "AcUiEscape.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiSkinFrame.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/WidgetSwitcher.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Types/PaintArgs.h"
#include "UObject/Package.h"
#include "Widgets/SVirtualWindow.h"

#include "AcHudLayoutTestViewport.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/SAcUiWindowFrame.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "ac_bridge_protocol.h"

// ADR 0046 P2 S12: the window frame and tab strip, adopted by Magic's chrome. The tests present
// Magic on a game viewport overlay the test owns (FHudLayoutTestViewport) and paint it offscreen
// (FWidgetRenderer) where they need real geometry or pixels; the presses call the panel's own
// input handlers, as Slate would. The live checks drive the same paths with ac_ui click and drag.

namespace
{
	constexpr int32 GFramePaintWidth = 1920;
	constexpr int32 GFramePaintHeight = 1080;

	/** Pixels of one offscreen paint of the owned overlay, or none without a renderer. */
	struct FFramePaint
	{
		TArray<FColor> Pixels;

		bool IsValid() const { return Pixels.Num() == GFramePaintWidth * GFramePaintHeight; }
		FColor At(int32 X, int32 Y) const
		{
			X = FMath::Clamp(X, 0, GFramePaintWidth - 1);
			Y = FMath::Clamp(Y, 0, GFramePaintHeight - 1);
			return Pixels[Y * GFramePaintWidth + X];
		}
	};

	/** Paint the overlay once, as a frame in play would; every shown panel then has real geometry. */
	FFramePaint PaintFrameOverlay(const FHudLayoutTestViewport& Viewport, bool bReadPixels)
	{
		FFramePaint Paint;
		PaintHudLayoutTestViewport(Viewport, FIntPoint(GFramePaintWidth, GFramePaintHeight),
			bReadPixels ? &Paint.Pixels : nullptr);
		return Paint;
	}

	/** Force ac.HudLayoutUnlocked for one test and put the player's value back. */
	struct FScopedHudLayoutLock
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
		int32 Prior = Variable != nullptr ? Variable->GetInt() : -1;
		EConsoleVariableFlags SetBy = Variable != nullptr
			? static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;

		explicit FScopedHudLayoutLock(int32 Value)
		{
			if (Variable != nullptr)
			{
				Variable->Set(Value, SetBy);
			}
		}
		~FScopedHudLayoutLock()
		{
			if (Variable != nullptr)
			{
				Variable->Set(Prior, SetBy);
			}
		}
	};

	FVector2D WidgetCentre(const UWidget& Widget)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		return FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) * 0.5));
	}

	FPointerEvent LeftButtonEvent(const FVector2D& Position, bool bDown, bool bMove = false)
	{
		TSet<FKey> Pressed;
		if (bDown)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0, 0, Position, Position, Pressed, bMove ? EKeys::Invalid : EKeys::LeftMouseButton,
			0.0f, FModifierKeysState());
	}

	/** A red that means danger: red clearly above both green and blue (8-bit, as painted). */
	bool IsDangerRed(const FColor& Color)
	{
		return Color.R - FMath::Max(Color.G, Color.B) > 60;
	}

	bool IsLinearRed(const FLinearColor& Color)
	{
		return IsDangerRed(Color.ToFColor(true));
	}

	/**
	 * Expected as the offscreen target reads back: Slate writes the colour's sRGB bytes, and the
	 * gamma-corrected render target encodes them to sRGB once more.
	 */
	FColor AsReadBack(const FLinearColor& Expected)
	{
		const FColor Srgb = Expected.ToFColor(true);
		return FLinearColor(Srgb.R / 255.0f, Srgb.G / 255.0f, Srgb.B / 255.0f, 1.0f).ToFColor(true);
	}

	bool NearlyPainted(const FColor& Painted, const FLinearColor& Expected, int32 Tolerance)
	{
		const FColor Want = AsReadBack(Expected);
		return FMath::Abs(Painted.R - Want.R) <= Tolerance && FMath::Abs(Painted.G - Want.G) <= Tolerance &&
			FMath::Abs(Painted.B - Want.B) <= Tolerance;
	}
}

// Magic adopts the frame: nothing is injected into it, and it reports the title bar as its handle.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameAdoptionTest,
	"Mattekar.UI.WindowFrame.Adoption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameAdoptionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Injection does not depend on the lock; unlocked is where it would show.
	FScopedHudLayoutLock Lock(1);
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	TestTrue(TEXT("Magic is presented"), WindowManager->Present(Magic));
	Magic->SetMagicOpen(true);
	UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	if (!TestNotNull(TEXT("Magic adopts its window frame"), Frame))
	{
		return false;
	}
	for (const TCHAR* Injected : {TEXT("HudLayoutOverlay"), TEXT("HudDragHandle"), TEXT("HudResizeHandle")})
	{
		TestNull(FString::Printf(TEXT("a framed panel has no injected %s"), Injected),
			Magic->WidgetTree->FindWidget(Injected));
	}
	const FAcHudPanelDiagnostics Diagnostics = Magic->GetHudPanelDiagnostics();
	TestTrue(TEXT("a framed window is always movable"), Diagnostics.bAlwaysMovable);
	TestFalse(TEXT("and paints no name strip over its title"), Diagnostics.bPaintsNameStrip);
	TestEqual(TEXT("its drag handle is its own title bar"), static_cast<int32>(Magic->MeasureLayoutFacts().DragHandle.Kind),
		static_cast<int32>(EAcHudDragHandleKind::PanelOwned));
	TestEqual(TEXT("the frame carries the window's fixed title"), Frame->GetTitle().ToString(), FString(TEXT("Magic")));
	TestEqual(TEXT("and Magic's two tabs"), Frame->GetTabStrip()->GetTabCount(), 2);
	// Kit controls never take the keyboard.
	TestFalse(TEXT("the close control is not focusable"), Frame->GetCloseButton()->GetIsFocusable());
	for (int32 Index = 0; Index < Frame->GetTabStrip()->GetTabCount(); ++Index)
	{
		const UButton* Tab = Frame->GetTabStrip()->GetTabButton(Index);
		TestTrue(FString::Printf(TEXT("tab %d is built and not focusable"), Index), Tab != nullptr && !Tab->GetIsFocusable());
	}
	TestTrue(TEXT("tooling finds the close control by name"), Frame->FindKitControl(TEXT("WindowClose")) == Frame->GetCloseButton());
	TestTrue(TEXT("and each tab"), Frame->FindKitControl(TEXT("Tab1")) == Frame->GetTabStrip()->GetTabButton(1));
	return true;
}

// With the HUD locked a framed window still drags by its title bar; a press on its close control
// or a tab is theirs. An unframed window keeps following the lock (ADR 0046 section 5).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameTitleDragTest,
	"Mattekar.UI.WindowFrame.TitleDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameTitleDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted frame checks are skipped"));
		return true;
	}
	FScopedHudLayoutLock Lock(0);
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcJumpBarWidget* JumpBar = CreateWidget<UAcJumpBarWidget>(Viewport.World, UAcJumpBarWidget::StaticClass());
	if (!TestTrue(TEXT("the window and the jump bar are created"), Magic && JumpBar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		JumpBar->RemoveFromParent();
	};
	WindowManager->Present(Magic);
	WindowManager->Present(JumpBar);
	Magic->SetMagicOpen(true);
	// A charging jump bar shows while the HUD is locked.
	JumpBar->SetChargeState(true, 0.5f);
	PaintFrameOverlay(Viewport, false);
	UAcHudPanel* Panel = Magic;
	UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	FVector2D Title;
	if (!TestTrue(TEXT("the frame is laid out with a title bar to drag"), Frame && Frame->FindTitleDragPoint(Title)))
	{
		return false;
	}
	const FVector2D Close = WidgetCentre(*Frame->GetCloseButton());
	const FVector2D Tab = WidgetCentre(*Frame->GetTabStrip()->GetTabButton(1));
	TestTrue(TEXT("with the HUD locked the title bar is a drag handle"), Panel->IsLayoutDragHandleHit(Title));
	TestFalse(TEXT("the close control is not"), Panel->IsLayoutDragHandleHit(Close));
	TestFalse(TEXT("nor is a tab"), Panel->IsLayoutDragHandleHit(Tab));

	const FGeometry& Geometry = Magic->GetCachedGeometry();
	for (const TPair<const TCHAR*, FVector2D>& Press : {TPair<const TCHAR*, FVector2D>(TEXT("close control"), Close),
		TPair<const TCHAR*, FVector2D>(TEXT("tab"), Tab)})
	{
		const FReply Reply = Panel->NativeOnPreviewMouseButtonDown(Geometry, LeftButtonEvent(Press.Value, true));
		TestFalse(FString::Printf(TEXT("a press on the %s passes through to it"), Press.Key), Reply.IsEventHandled());
		TestFalse(FString::Printf(TEXT("a press on the %s starts no drag"), Press.Key),
			Magic->GetHudPanelDiagnostics().bInteractionActive);
	}

	const FAcHudPanelLayoutFacts Before = Magic->MeasureLayoutFacts();
	if (!TestTrue(TEXT("the frame has a live rect"), Before.bHasLiveRect))
	{
		return false;
	}
	const FVector2D Delta(-60.0, 40.0);
	const FReply Pressed = Panel->NativeOnPreviewMouseButtonDown(Geometry, LeftButtonEvent(Title, true));
	TestTrue(TEXT("a press on the title bar is the frame's"), Pressed.IsEventHandled());
	TestTrue(TEXT("and starts a drag"), Magic->GetHudPanelDiagnostics().bInteractionActive);
	Panel->NativeOnMouseMove(Geometry, LeftButtonEvent(Title + Delta, true, true));
	Panel->NativeOnMouseButtonUp(Geometry, LeftButtonEvent(Title + Delta, false));
	TestFalse(TEXT("the release ends it"), Magic->GetHudPanelDiagnostics().bInteractionActive);
	const FAcHudPanelLayoutFacts After = Magic->MeasureLayoutFacts();
	const FVector2D Expected = (Before.LiveRectLocal.GetCenter() + Delta) / Before.LiveParentSize;
	TestTrue(TEXT("the window moved with the pointer"), After.bHasSavedAnchor &&
		After.SavedAnchor.Equals(Expected, 0.002));

	// The jump bar, a HUD element with no frame, follows the HUD lock: while it is locked the bar
	// cannot be dragged (every window has adopted the frame).
	TestTrue(TEXT("the charging jump bar is shown"), JumpBar->IsVisible());
	FVector2D BarHandle;
	TSharedPtr<SWidget> BarTarget;
	float Scale = 0.0f;
	JumpBar->FindLayoutDragPoint(BarHandle, BarTarget, Scale);
	TestFalse(TEXT("an unframed HUD element follows the HUD lock"), JumpBar->GetHudPanelDiagnostics().bAlwaysMovable ||
		JumpBar->IsLayoutDragHandleHit(BarHandle));
	return true;
}

// The close control closes the window through the window manager's close, which Escape also
// reaches once a window has nothing of its own to dismiss: the owner's
// Close hook for a registered window, a collapse for a framed mod window.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameCloseTest,
	"Mattekar.UI.WindowFrame.CloseThroughWindowManager",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameCloseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcMagicWidget* ModWindow = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic && ModWindow))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		ModWindow->RemoveFromParent();
	};
	int32 CloseCalls = 0;
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Magic, &CloseCalls](FAcUiControlOutcome& Outcome)
	{
		++CloseCalls;
		Magic->SetMagicOpen(false);
		Outcome.Via = TEXT("test close hook");
		return true;
	};
	WindowManager->RegisterWindowHooks(TEXT("Magic"), MoveTemp(Hooks));
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	TestEqual(TEXT("the open window is stacked"), WindowManager->GetStackIndex(Magic), 0);
	Magic->GetWindowFrame()->GetCloseButton()->OnClicked.Broadcast();
	TestEqual(TEXT("the close control runs the window's Close hook once"), CloseCalls, 1);
	TestFalse(TEXT("the window closed"), Magic->IsMagicOpen() || Magic->IsVisible());
	TestEqual(TEXT("and left the stack"), WindowManager->GetStackIndex(Magic), INDEX_NONE);
	TArray<FAcUiEscapeWindow> EscapeWindows;
	WindowManager->DescribeEscapeWindows(EscapeWindows);
	TestTrue(TEXT("and Escape no longer reaches it"), EscapeWindows.IsEmpty());

	// A mod panel that carries the frame under a first-party id: keyed Mod.<id>, tier Window.
	AddExpectedMessage(TEXT("uses a first-party panel id"), EAutomationExpectedMessageFlags::Contains, 1);
	TestTrue(TEXT("the mod window is presented"), WindowManager->Present(ModWindow, EAcUiPresentSource::ModExtension));
	TestEqual(TEXT("under the mod id rule"), ModWindow->GetHudPanelId(), FName(TEXT("Mod.Magic")));
	ModWindow->SetMagicOpen(true);
	TestEqual(TEXT("a framed mod window stacks"), WindowManager->GetStackIndex(ModWindow), 0);
	WindowManager->ApplyStack();
	TestEqual(TEXT("in the window band"), ReadPanelHostZOrder(*Viewport.Layer, *ModWindow),
		AcUiZBands::HostedUmg(AcUiZBands::WindowZ(0)));
	TestTrue(TEXT("and is always movable"), ModWindow->GetHudPanelDiagnostics().bAlwaysMovable);
	WindowManager->DescribeEscapeWindows(EscapeWindows);
	TestTrue(TEXT("Escape reaches it"), EscapeWindows.Num() == 1 && EscapeWindows[0].bHasCloseHook);
	ModWindow->GetWindowFrame()->GetCloseButton()->OnClicked.Broadcast();
	TestFalse(TEXT("its close control collapses it"), ModWindow->IsVisible());
	TestEqual(TEXT("and it leaves the stack"), WindowManager->GetStackIndex(ModWindow), INDEX_NONE);
	return true;
}

// A click on a tab switches Magic's page and repaints the strip's horn selected state; a tab the
// window shows itself (a hook, the search shortcut) is marked on the strip too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameTabsTest,
	"Mattekar.UI.WindowFrame.Tabs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameTabsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	UAcUiTabStrip* Strip = Magic->GetWindowFrame()->GetTabStrip();
	const UWidgetSwitcher* Pages = Cast<UWidgetSwitcher>(Magic->WidgetTree->FindWidget(TEXT("MagicSwitcher")));
	if (!TestTrue(TEXT("Magic has its pages and a two-tab strip"), Pages && Strip->GetTabCount() == 2))
	{
		return false;
	}
	const auto TabPaint = [Strip](int32 Index, FLinearColor& OutLabel, FLinearColor& OutRule)
	{
		const UAcUiKitButton* Tab = Cast<UAcUiKitButton>(Strip->GetTabButton(Index));
		OutLabel = Tab ? Tab->GetLabelText()->GetColorAndOpacity().GetSpecifiedColor() : FLinearColor::Black;
		OutRule = Tab ? Tab->GetSelectedRule()->GetBrushColor() : FLinearColor::Black;
	};
	const auto ExpectSelected = [this, &TabPaint](int32 Selected, const TCHAR* When)
	{
		const FLinearColor Horn = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent);
		const FLinearColor Muted = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::TextMuted);
		for (int32 Index = 0; Index < 2; ++Index)
		{
			FLinearColor Label;
			FLinearColor Rule;
			TabPaint(Index, Label, Rule);
			const bool bSelected = Index == Selected;
			TestEqual(FString::Printf(TEXT("%s: tab %d's label"), When, Index), Label, bSelected ? Horn : Muted);
			TestEqual(FString::Printf(TEXT("%s: tab %d's rule"), When, Index), Rule,
				bSelected ? Horn : FLinearColor::Transparent);
		}
	};
	TestEqual(TEXT("the spellbook shows first"), Pages->GetActiveWidgetIndex(), 0);
	ExpectSelected(0, TEXT("at open"));

	Strip->GetTabButton(1)->OnClicked.Broadcast();
	TestEqual(TEXT("a click on Effects selects it"), Strip->GetSelectedIndex(), 1);
	TestEqual(TEXT("and Magic shows its effects page"), Pages->GetActiveWidgetIndex(), 1);
	ExpectSelected(1, TEXT("after the click"));

	Magic->SetActiveTabForVerification(0);
	TestEqual(TEXT("a tab Magic shows itself"), Pages->GetActiveWidgetIndex(), 0);
	ExpectSelected(0, TEXT("after Magic changed tab"));
	return true;
}

// The frame paints with theme tokens in both contrast variants, and its close control (the kit's
// Icon role) is never red.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFramePaintTest,
	"Mattekar.UI.WindowFrame.PaintsThemeTokens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFramePaintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcTextStyle::EAcPaletteRole;
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		const FAcUiWindowFramePaint Paint = UAcUiWindowFrame::ResolvePaint(bHighContrast);
		const auto Token = [bHighContrast](EAcPaletteRole Role) { return AcTextStyle::PaletteColor(Role, bHighContrast); };
		TestEqual(FString::Printf(TEXT("%s: the fill is the panel"), Variant), Paint.Fill, Token(EAcPaletteRole::Panel));
		TestEqual(FString::Printf(TEXT("%s: the double rule is horn"), Variant), Paint.Rule, Token(EAcPaletteRole::Accent));
		TestEqual(FString::Printf(TEXT("%s: the title is body text"), Variant), Paint.Title, Token(EAcPaletteRole::Text));
		TestEqual(FString::Printf(TEXT("%s: the close glyph rests muted"), Variant), Paint.CloseGlyph,
			Token(EAcPaletteRole::TextMuted));
		TestEqual(FString::Printf(TEXT("%s: and hovers as body text"), Variant), Paint.CloseGlyphHovered,
			Token(EAcPaletteRole::Text));
		TestEqual(FString::Printf(TEXT("%s: on the raised plate"), Variant), Paint.CloseHoverFill,
			Token(EAcPaletteRole::PanelRaised));
		for (const FLinearColor& Close : {Paint.CloseGlyph, Paint.CloseGlyphHovered, Paint.CloseHoverFill})
		{
			TestFalse(FString::Printf(TEXT("%s: no part of the close control is red"), Variant), IsLinearRed(Close));
		}
	}
	TestTrue(TEXT("the red check detects the danger panel"),
		IsLinearRed(AcTextStyle::PaletteColor(EAcPaletteRole::PanelDanger, false)) ||
		IsLinearRed(AcTextStyle::PaletteColor(EAcPaletteRole::Negative, false)));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted frame checks are skipped"));
		return true;
	}

	// Painted: the rule under the title is the Magic window's own colour (window.magic), the close glyph is not red, and a contrast
	// toggle repaints the frame (OnPresentationRefresh). Each variant is painted under the session
	// contrast override, never the player's setting, and the override is put back afterwards.
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const FFramePaint Painted = PaintFrameOverlay(Viewport, true);
		if (!TestTrue(FString::Printf(TEXT("%s: the overlay is read back"), Variant), Painted.IsValid()))
		{
			return false;
		}
		const FSlateRect TitleBar = Frame->GetTitleBarRect();
		// The first line of the double rule sits 2 units under the title row, on a whole pixel.
		const float TitleRow = TitleBar.GetSize().Y - 7.0f;
		const int32 RuleY = FMath::RoundToInt(TitleBar.Top + FMath::FloorToFloat(TitleRow + 2.0f));
		const int32 RuleX = FMath::RoundToInt((TitleBar.Left + TitleBar.Right) * 0.5f);
		const FColor Rule = Painted.At(RuleX, RuleY);
		const FLinearColor WindowAccent = AcUiTheme::Get().Get(TEXT("window.magic"), bHighContrast);
		TestTrue(FString::Printf(TEXT("%s: the rule under the title paints Magic's colour (painted %s, expected %s)"),
			Variant, *Rule.ToHex(), *AsReadBack(WindowAccent).ToHex()), NearlyPainted(Rule, WindowAccent, 12));
		const FGeometry& CloseGeometry = Frame->GetCloseButton()->GetCachedGeometry();
		const FVector2D CloseMin = FVector2D(CloseGeometry.GetAbsolutePosition());
		const FVector2D CloseMax = CloseMin + FVector2D(CloseGeometry.GetAbsoluteSize());
		int32 RedPixels = 0;
		int32 Sampled = 0;
		for (int32 Y = FMath::FloorToInt(CloseMin.Y); Y < FMath::CeilToInt(CloseMax.Y); ++Y)
		{
			for (int32 X = FMath::FloorToInt(CloseMin.X); X < FMath::CeilToInt(CloseMax.X); ++X)
			{
				RedPixels += IsDangerRed(Painted.At(X, Y)) ? 1 : 0;
				++Sampled;
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the close control is painted"), Variant), Sampled > 0);
		TestEqual(FString::Printf(TEXT("%s: and no pixel of it is red"), Variant), RedPixels, 0);
		// The close control is a kit button in the Icon role, repainted with the frame.
		const UAcUiButton* CloseButton = Frame->GetCloseButton();
		const FAcUiWindowFramePaint Expected = UAcUiWindowFrame::ResolvePaint(bHighContrast);
		TestTrue(FString::Printf(TEXT("%s: the close control is an Icon-role kit button"), Variant),
			CloseButton->GetRole() == EAcUiButtonRole::Icon);
		TestEqual(FString::Printf(TEXT("%s: its glyph rests in the frame's close colour"), Variant),
			CloseButton->GetStyle().NormalForeground.GetSpecifiedColor(), Expected.CloseGlyph);
		TestEqual(FString::Printf(TEXT("%s: and lifts under the pointer"), Variant),
			CloseButton->GetStyle().HoveredForeground.GetSpecifiedColor(), Expected.CloseGlyphHovered);
		TestEqual(FString::Printf(TEXT("%s: onto the raised plate"), Variant),
			CloseButton->GetStyle().Hovered.TintColor.GetSpecifiedColor(), Expected.CloseHoverFill);
	}
	return true;
}

// #7687 Classic: a window's title-bar controls (its close and its header actions) are retail's square bar buttons,
// centred in the title box (which reaches from under the top moulding over the rule band) and clear of its right end.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameClassicTitleBarControlsTest,
	"Mattekar.UI.WindowFrame.ClassicTitleBarControls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameClassicTitleBarControlsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<EAcUiStyle> PriorStyle = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetUiStyleOverride(PriorStyle); };
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	const FSlateBrush* Bar = AcUiClassicArt::FindBarButton(AcUiClassicArt::EControlState::Normal, false);
	const AcUiClassicArt::FWindowArt* Art = AcUiClassicArt::FindWindowArt();
	if (!Bar || !Art || !FApp::CanEverRender())
	{
		AddWarning(TEXT("No Classic art or renderer here: the title-bar control checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	// A header action as the Map's: an Icon-role button in a row, given to the built frame.
	UHorizontalBox* Actions = NewObject<UHorizontalBox>(Frame, TEXT("KitTestHeaderActions"));
	UAcUiButton* Action = NewObject<UAcUiButton>(Frame, TEXT("KitTestHeaderAction"));
	Action->SetRole(EAcUiButtonRole::Icon);
	Action->SetLabel(FText::FromString(TEXT("-")));
	Action->SetAccessibleLabel(FText::FromString(TEXT("Zoom Out")));
	if (UHorizontalBoxSlot* ActionSlot = Actions->AddChildToHorizontalBox(Action))
	{
		ActionSlot->SetVerticalAlignment(VAlign_Center);
	}
	// And a word action, as the loot window's "Loot All": it keeps its role's plate and room.
	UAcUiButton* Words = NewObject<UAcUiButton>(Frame, TEXT("KitTestHeaderWords"));
	Words->SetRole(EAcUiButtonRole::Primary);
	Words->SetLabel(FText::FromString(TEXT("Loot All")));
	if (UHorizontalBoxSlot* WordsSlot = Actions->AddChildToHorizontalBox(Words))
	{
		WordsSlot->SetVerticalAlignment(VAlign_Center);
	}
	Frame->SetHeaderActions(Actions);
	UAcUiButton* Close = Frame->GetCloseButton();
	TestTrue(TEXT("the close is a title-bar control"), Close->IsTitleBarControl());
	TestTrue(TEXT("so is a header action's button, inside its row"), Action->IsTitleBarControl());
	PaintFrameOverlay(Viewport, false);
	PaintFrameOverlay(Viewport, false);
	const FGeometry& FrameGeometry = Frame->GetCachedGeometry();
	const auto LocalRect = [&FrameGeometry](const UWidget& Widget)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		const FVector2D Min = FVector2D(FrameGeometry.AbsoluteToLocal(Geometry.GetAbsolutePosition()));
		const FVector2D Max = FVector2D(FrameGeometry.AbsoluteToLocal(Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize()));
		return FBox2D(Min, Max);
	};
	const float TopHeight = static_cast<float>(Art->Pieces[static_cast<int32>(AcUiClassicArt::EFramePiece::Top)]->ImageSize.Y);
	const float RightWidth = static_cast<float>(Art->Pieces[static_cast<int32>(AcUiClassicArt::EFramePiece::Right)]->ImageSize.X);
	// The title box's slanted right end: its stretch margin, as the box draws it.
	const float TitleBoxCorner = static_cast<float>(Art->TitleBar->Margin.Right * Art->TitleBar->ImageSize.X);
	const FSlateRect TitleBar = Frame->GetTitleBarRect();
	const float TitleBoxBottom = static_cast<float>(FrameGeometry.AbsoluteToLocal(FVector2D(TitleBar.Left, TitleBar.Bottom)).Y);
	const float TitleBoxCentre = (TopHeight + TitleBoxBottom) * 0.5f;
	const float FrameWidth = static_cast<float>(FrameGeometry.GetLocalSize().X);
	for (const UAcUiButton* Control : {static_cast<const UAcUiButton*>(Close), static_cast<const UAcUiButton*>(Action)})
	{
		const FString Name = Control->GetName();
		const FBox2D Rect = LocalRect(*Control);
		TestTrue(FString::Printf(TEXT("%s draws on the bar art"), *Name),
			Control->GetStyle().Normal.GetResourceObject() == Bar->GetResourceObject());
		TestTrue(FString::Printf(TEXT("%s is square at the title-bar size (%s)"), *Name, *Rect.GetSize().ToString()),
			Rect.GetSize().Equals(FVector2D(AcUiKitMetrics::TitleBarControlSize), 0.5));
		TestTrue(FString::Printf(TEXT("%s is centred in the title box (%.1f, the box's %.1f)"), *Name, Rect.GetCenter().Y,
			TitleBoxCentre), FMath::Abs(static_cast<float>(Rect.GetCenter().Y) - TitleBoxCentre) <= 1.0f);
		TestTrue(FString::Printf(TEXT("%s stays clear of the box's slanted right end (%.1f, the slant from %.1f)"), *Name,
			Rect.Max.X, FrameWidth - RightWidth - TitleBoxCorner), Rect.Max.X <= FrameWidth - RightWidth - TitleBoxCorner - 2.0f);
	}
	TestTrue(TEXT("the header action sits left of the close"), LocalRect(*Action).Max.X <= LocalRect(*Close).Min.X);
	TestTrue(TEXT("Classic lights the close's middle under the pointer"), Close->HasHoverGlow());
	TestTrue(TEXT("and a glyph header action's"), Action->HasHoverGlow());
	TestTrue(TEXT("and a word action's bar button"), Words->HasHoverGlow());
	const FVector2D WordsSize = LocalRect(*Words).GetSize();
	TestTrue(FString::Printf(TEXT("a word action is not squeezed into the square (%s)"), *WordsSize.ToString()),
		WordsSize.X > AcUiKitMetrics::TitleBarControlSize + 10.0f);
	return true;
}

// ADR 0046 P3-17a docking seams: a guest's frame leaves its hairline out along the span it shares
// with its host (the fill runs to the edge there) and squares the corner the span reaches, while its
// other sides keep the hairline and an untouched corner stays round; a host keeps its hairline along
// the seam (the one line between the two), its corners there square. Both contrasts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameDockSeamsTest,
	"Mattekar.UI.WindowFrame.DockSeams",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameDockSeamsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted seam checks are skipped"));
		return true;
	}
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	// On whole pixels: the 540x650 frame's top-left at (700, 24).
	FAcLayoutEntry Entry;
	Entry.bHasAnchor = true;
	Entry.Anchor = FVector2D(970.0 / GFramePaintWidth, 349.0 / GFramePaintHeight);
	Magic->ApplyLayoutEntry(&Entry);
	UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	const auto Distance = [](const FColor& A, const FColor& B)
	{
		return FMath::Max3(FMath::Abs(A.R - B.R), FMath::Abs(A.G - B.G), FMath::Abs(A.B - B.B));
	};
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		// A guest: its top shares [100, 540] with a host above it.
		Frame->SetDockedEdges({FAcUiFrameSeam{EAcUiFrameSide::Top, 100.0f, 540.0f}}, false);
		PaintFrameOverlay(Viewport, false);
		const FFramePaint Guest = PaintFrameOverlay(Viewport, true);
		if (!TestTrue(FString::Printf(TEXT("%s: the overlay is read back"), Variant), Guest.IsValid()))
		{
			return false;
		}
		const FVector2D Min = FVector2D(Frame->GetCachedGeometry().GetAbsolutePosition());
		const FVector2D Size = FVector2D(Frame->GetCachedGeometry().GetAbsoluteSize());
		if (!TestTrue(FString::Printf(TEXT("%s: the frame is at (700, 24), 540x650 (%s %s)"), Variant, *Min.ToString(),
			*Size.ToString()), Min.Equals(FVector2D(700.0, 24.0), 0.01) && Size.Equals(FVector2D(540.0, 650.0), 0.01)))
		{
			return false;
		}
		const FColor Background = Guest.At(100, 100);
		TestTrue(FString::Printf(TEXT("%s: along the seam the top row is the fill"), Variant),
			Distance(Guest.At(1000, 24), Guest.At(1000, 27)) <= 3);
		TestTrue(FString::Printf(TEXT("%s: the top keeps its hairline off the seam"), Variant),
			Distance(Guest.At(750, 24), Guest.At(750, 27)) > 6);
		TestTrue(FString::Printf(TEXT("%s: the left side keeps its hairline"), Variant),
			Distance(Guest.At(700, 300), Guest.At(703, 300)) > 6);
		TestTrue(FString::Printf(TEXT("%s: the corner the seam reaches is square"), Variant),
			Distance(Guest.At(1239, 24), Background) > Distance(Guest.At(700, 24), Background));
		// A host: its whole bottom is the seam, and it draws the line there.
		Frame->SetDockedEdges({FAcUiFrameSeam{EAcUiFrameSide::Bottom, 0.0f, 540.0f}}, true);
		const FFramePaint Host = PaintFrameOverlay(Viewport, true);
		TestTrue(FString::Printf(TEXT("%s: the host keeps its hairline along the seam"), Variant),
			Distance(Host.At(900, 673), Host.At(900, 670)) > 6);
		TestTrue(FString::Printf(TEXT("%s: its seam corners are square"), Variant),
			Distance(Host.At(700, 673), Background) > Distance(Host.At(700, 24), Background) &&
			Distance(Host.At(1239, 673), Background) > Distance(Host.At(1239, 24), Background));
		Frame->SetDockedEdges({}, true);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFramePagePaddingTest,
	"Mattekar.UI.WindowFrame.PagePadding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFramePagePaddingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> Saved = AcUiTheme::GetShared();
	ON_SCOPE_EXIT { AcUiTheme::Apply(Saved); };
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));

	// A 200 x 100 page inside a 4-unit frame, with a 40-unit title and 16 units on each side.
	const TSharedRef<SBox> Tabs = SNew(SBox)[SNew(SSpacer)];
	const TSharedRef<SAcUiWindowFrame> Frame = SNew(SAcUiWindowFrame).Tabs(Tabs);
	Frame->SetBody(SNew(SSpacer).Size(FVector2D(200.0, 100.0)));
	Frame->SlatePrepass(1.0f);
	TestTrue(TEXT("Tabless page starts 16 below the title and clears the frame on three sides"),
		FVector2D(Frame->GetDesiredSize()).Equals(FVector2D(240.0, 180.0), 0.01));

	Tabs->SetHeightOverride(34.0f);
	// Let the slot's bound padding see the new desired height of the tab strip.
	Frame->SlatePrepass(1.0f);
	Frame->SlatePrepass(1.0f);
	const double TabBottom = 38.0 + SAcUiWindowFrame::RuleBandHeight + 34.0;
	TestTrue(TEXT("Tabbed page starts 16 below the tabs and clears the bottom frame"),
		FVector2D(Frame->GetDesiredSize()).Equals(FVector2D(240.0, TabBottom + 16.0 + 100.0 + 20.0), 0.01));
	return true;
}

// The status line under the body: hidden and taking no room while empty, coloured by its tone, and
// repainted when the contrast changes. Painted under the session contrast override, never the
// player's setting.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameFooterStatusTest,
	"Mattekar.UI.WindowFrame.FooterStatusTone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameFooterStatusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcTextStyle::EAcPaletteRole;
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	AcUiPresentation::SetHighContrastOverride(false);
	UAcUiWindowFrame* Frame = NewObject<UAcUiWindowFrame>(GetTransientPackage());
	Frame->SetTitle(FText::FromString(TEXT("Test")));
	// A status set before the frame is built shows once it is.
	Frame->SetStatus(FText::FromString(TEXT("12 learned spells")), EAcUiTone::Muted);
	const TSharedRef<SWidget> Slate = Frame->TakeWidget();
	ON_SCOPE_EXIT { Frame->ReleaseSlateResources(true); };
	const UTextBlock* Status = Cast<UTextBlock>(Frame->FindKitControl(TEXT("WindowStatus")));
	if (!TestNotNull(TEXT("tooling finds the status line by name"), Status))
	{
		return false;
	}
	const auto Colour = [Status]() { return Status->GetColorAndOpacity().GetSpecifiedColor(); };
	const auto Height = [&Slate]()
	{
		Slate->SlatePrepass(1.0f);
		return Slate->GetDesiredSize().Y;
	};
	TestEqual(TEXT("the status shows its text"), Status->GetText().ToString(), FString(TEXT("12 learned spells")));
	TestTrue(TEXT("and is shown"), Status->GetVisibility() != ESlateVisibility::Collapsed);
	const double Shown = Height();

	Frame->SetStatus(FText::GetEmpty());
	TestTrue(TEXT("an empty status hides the line"), Status->GetVisibility() == ESlateVisibility::Collapsed);
	const double Empty = Height();
	TestTrue(FString::Printf(TEXT("and it takes no room (%.1f units with a status, %.1f without)"), Shown, Empty),
		Empty < Shown);

	const TPair<EAcUiTone, EAcPaletteRole> Tones[] = {
		{EAcUiTone::Normal, EAcPaletteRole::Text}, {EAcUiTone::Muted, EAcPaletteRole::TextMuted},
		{EAcUiTone::Positive, EAcPaletteRole::Positive}, {EAcUiTone::Warning, EAcPaletteRole::Warning},
		{EAcUiTone::Negative, EAcPaletteRole::Negative},
	};
	for (const TPair<EAcUiTone, EAcPaletteRole>& Tone : Tones)
	{
		Frame->SetStatus(FText::FromString(TEXT("Status")), Tone.Key);
		TestEqual(FString::Printf(TEXT("tone %d paints its colour"), static_cast<int32>(Tone.Key)), Colour(),
			AcTextStyle::PaletteColor(Tone.Value, false));
		TestTrue(FString::Printf(TEXT("tone %d reports itself"), static_cast<int32>(Tone.Key)),
			Frame->GetStatusTone() == Tone.Key);
	}

	Frame->SetStatus(FText::FromString(TEXT("Magic data is unavailable.")), EAcUiTone::Warning);
	AcUiPresentation::SetHighContrastOverride(true);
	TestEqual(TEXT("a contrast change repaints the status in its tone"), Colour(),
		AcTextStyle::PaletteColor(EAcPaletteRole::Warning, true));
	AcUiPresentation::SetHighContrastOverride(false);
	TestEqual(TEXT("and back"), Colour(), AcTextStyle::PaletteColor(EAcPaletteRole::Warning, false));
	return true;
}

// ADR 0046 P3-22 kit: the status line's tooltip gives the exact values a short line rounds. The line
// takes the pointer only while it has one (else a press there reaches the frame), and an empty status
// shows neither.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameStatusTooltipTest,
	"Mattekar.UI.WindowFrame.StatusTooltip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameStatusTooltipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiWindowFrame* Frame = NewObject<UAcUiWindowFrame>(GetTransientPackage());
	Frame->SetStatus(FText::FromString(TEXT("Level 12 | 1.2M unassigned XP")));
	const TSharedRef<SWidget> Slate = Frame->TakeWidget();
	ON_SCOPE_EXIT { Frame->ReleaseSlateResources(true); };
	const UTextBlock* Status = Cast<UTextBlock>(Frame->FindKitControl(TEXT("WindowStatus")));
	if (!TestNotNull(TEXT("tooling finds the status line by name"), Status))
	{
		return false;
	}
	TestTrue(TEXT("without a tooltip the line passes the pointer through"),
		Status->GetVisibility() == ESlateVisibility::HitTestInvisible);
	TestTrue(TEXT("and has no tooltip"), UAcTooltipWidget::GetText(Status).IsEmpty());

	Frame->SetStatusTooltip(FText::FromString(TEXT("Unassigned XP: 1,234,567")));
	TestEqual(TEXT("the frame reports its tooltip"), Frame->GetStatusTooltip().ToString(),
		FString(TEXT("Unassigned XP: 1,234,567")));
	TestTrue(TEXT("with a tooltip the line takes the pointer"), Status->GetVisibility() == ESlateVisibility::Visible);
	TestEqual(TEXT("and shows the exact values"), UAcTooltipWidget::GetText(Status).ToString(),
		FString(TEXT("Unassigned XP: 1,234,567")));

	Frame->SetStatus(FText::GetEmpty());
	TestTrue(TEXT("an empty status hides the line"), Status->GetVisibility() == ESlateVisibility::Collapsed);
	TestTrue(TEXT("and its tooltip"), UAcTooltipWidget::GetText(Status).IsEmpty());

	Frame->SetStatus(FText::FromString(TEXT("Level 12")));
	Frame->SetStatusTooltip(FText::GetEmpty());
	TestTrue(TEXT("clearing the tooltip passes the pointer through again"),
		Status->GetVisibility() == ESlateVisibility::HitTestInvisible && UAcTooltipWidget::GetText(Status).IsEmpty());
	return true;
}

// A press on the title bar raises the window; only a press that travels becomes a move. A click
// in place (the natural way to raise a window), a press that barely moves, and a drag the capture
// cancels all leave the default placement and write nothing; a real drag writes the profile.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameTitleClickTest,
	"Mattekar.UI.WindowFrame.TitleClickKeepsPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameTitleClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the title press checks are skipped"));
		return true;
	}
	FScopedHudLayoutLock Lock(0);
	const FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("WindowFrameTitleClick"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	FAcLayoutProfileStore& Profiles = WindowManager->GetLayoutProfiles();
	Profiles.SetRoot(Root);
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000cc");
	Scope.bWritable = true;
	WindowManager->ActivateLayoutProfile(Scope, 0x50000002u);
	ON_SCOPE_EXIT { Profiles.Deactivate(); };
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestTrue(TEXT("the profile is active and Magic is created"), Profiles.IsActive() && Magic != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	Magic->NativeTick(FGeometry::MakeRoot(FVector2D(GFramePaintWidth, GFramePaintHeight), FSlateLayoutTransform()), 0.0f);
	PaintFrameOverlay(Viewport, false);
	PaintFrameOverlay(Viewport, false);
	const FAcHudPanelLayoutFacts Placed = Magic->MeasureLayoutFacts();
	FVector2D Title;
	if (!TestEqual(TEXT("Magic opens at its default placement"), Placed.DefaultPlacementCascade, 0) ||
		!TestTrue(TEXT("with a title bar to press"), Magic->GetWindowFrame()->FindTitleDragPoint(Title)))
	{
		return false;
	}
	UAcHudPanel* Panel = Magic;
	const FGeometry& Geometry = Magic->GetCachedGeometry();
	const auto ExpectUnmoved = [this, Magic, &Profiles, &Placed](const TCHAR* When)
	{
		const FAcHudPanelLayoutFacts Facts = Magic->MeasureLayoutFacts();
		TestFalse(FString::Printf(TEXT("%s: the interaction ended"), When), Magic->GetHudPanelDiagnostics().bInteractionActive);
		TestEqual(FString::Printf(TEXT("%s: the window keeps its default placement"), When),
			Facts.DefaultPlacementCascade, Placed.DefaultPlacementCascade);
		TestTrue(FString::Printf(TEXT("%s: and its place"), When), Facts.bHasSavedAnchor &&
			Facts.SavedAnchor.Equals(Placed.SavedAnchor, 0.0001));
		TestNull(FString::Printf(TEXT("%s: nothing is written to the profile"), When), Profiles.Find(TEXT("Magic")));
		TestFalse(FString::Printf(TEXT("%s: and no write is pending"), When), Profiles.HasPendingWrite());
	};

	TestTrue(TEXT("a press on the title bar is the frame's"),
		Panel->NativeOnPreviewMouseButtonDown(Geometry, LeftButtonEvent(Title, true)).IsEventHandled());
	Panel->NativeOnMouseButtonUp(Geometry, LeftButtonEvent(Title, false));
	ExpectUnmoved(TEXT("a click in place"));

	// Short of the drag distance (Slate's, 5 units by default): still a click.
	const FVector2D Nudge(2.0, 1.0);
	Panel->NativeOnPreviewMouseButtonDown(Geometry, LeftButtonEvent(Title, true));
	Panel->NativeOnMouseMove(Geometry, LeftButtonEvent(Title + Nudge, true, true));
	Panel->NativeOnMouseButtonUp(Geometry, LeftButtonEvent(Title + Nudge, false));
	ExpectUnmoved(TEXT("a press that barely moves"));

	// A drag that loses the capture goes back, and the window follows its default placement again.
	const FVector2D Delta(-60.0, 40.0);
	Panel->NativeOnPreviewMouseButtonDown(Geometry, LeftButtonEvent(Title, true));
	Panel->NativeOnMouseMove(Geometry, LeftButtonEvent(Title + Delta, true, true));
	TestEqual(TEXT("while it moves the window has left its default placement"),
		Magic->MeasureLayoutFacts().DefaultPlacementCascade, INDEX_NONE);
	Panel->NativeOnMouseCaptureLost(FCaptureLostEvent(0, 0));
	ExpectUnmoved(TEXT("a drag the capture cancelled"));

	// A real drag is the player placing the window: it leaves the default placement and is saved.
	Panel->NativeOnPreviewMouseButtonDown(Geometry, LeftButtonEvent(Title, true));
	Panel->NativeOnMouseMove(Geometry, LeftButtonEvent(Title + Delta, true, true));
	Panel->NativeOnMouseButtonUp(Geometry, LeftButtonEvent(Title + Delta, false));
	TestEqual(TEXT("a drag leaves the default placement"), Magic->MeasureLayoutFacts().DefaultPlacementCascade, INDEX_NONE);
	const FAcLayoutEntry* Entry = Profiles.Find(TEXT("Magic"));
	TestTrue(TEXT("and writes the dragged place to the profile"), Entry != nullptr && Entry->bHasAnchor &&
		Entry->Anchor.Equals(Magic->MeasureLayoutFacts().SavedAnchor, 0.0001));
	TestTrue(TEXT("with a write pending"), Profiles.HasPendingWrite());
	return true;
}

// The frame draws a resize grip when its panel has a resizable root; a press on the grip resizes
// the window (with the HUD locked, as the title drags it) and never starts a title drag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameResizeGripTest,
	"Mattekar.UI.WindowFrame.ResizeGrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameResizeGripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the resize grip checks are skipped"));
		return true;
	}
	FScopedHudLayoutLock Lock(0);
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	// The grip's members are the base panel's (this test is its friend).
	UAcHudPanel* Panel = Magic;
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	PaintFrameOverlay(Viewport, false);
	UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	USizeBox* LayoutRoot = Cast<USizeBox>(Magic->WidgetTree->FindWidget(TEXT("MagicFrame")));
	if (!TestTrue(TEXT("Magic is framed in its size box"), Frame != nullptr && LayoutRoot != nullptr))
	{
		return false;
	}
	const auto GripCentre = [Frame]()
	{
		const FGeometry& Geometry = Frame->GetCachedGeometry();
		const float Half = SAcUiWindowFrame::GripSize * 0.5f;
		return FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) - FVector2D(Half, Half)));
	};
	// Magic declares its frame's size box resizable, from its registry row (ADR 0046 P3-05).
	TestTrue(TEXT("the window is resizable"), Magic->GetHudPanelDiagnostics().bResizable);
	TArray<FColor> Pixels;
	if (!TestTrue(TEXT("the overlay is read back"),
		PaintHudLayoutTestViewport(Viewport, FIntPoint(GFramePaintWidth, GFramePaintHeight), &Pixels) &&
		Pixels.Num() == GFramePaintWidth * GFramePaintHeight))
	{
		return false;
	}
	const FVector2D Grip = GripCentre();
	TestTrue(TEXT("the grip is a resize handle"), Panel->IsResizeHandleHit(Grip));
	TestFalse(TEXT("and not a title drag"), Panel->IsLayoutDragHandleHit(Grip));
	// The longest stroke crosses 10 units in from the corner; the fill beside it is bare.
	const FGeometry& FrameGeometry = Frame->GetCachedGeometry();
	const FVector2D Size = FVector2D(FrameGeometry.GetLocalSize());
	const auto PixelAt = [&Pixels, &FrameGeometry](const FVector2D& Local)
	{
		const FVector2D At = FVector2D(FrameGeometry.LocalToAbsolute(Local));
		const int32 X = FMath::Clamp(FMath::FloorToInt(At.X), 0, GFramePaintWidth - 1);
		const int32 Y = FMath::Clamp(FMath::FloorToInt(At.Y), 0, GFramePaintHeight - 1);
		return Pixels[Y * GFramePaintWidth + X];
	};
	const FColor Stroke = PixelAt(Size - FVector2D(10.0, 10.0));
	const FColor Fill = PixelAt(Size - FVector2D(24.0, 3.0));
	TestTrue(FString::Printf(TEXT("the frame paints the grip (stroke %s, fill %s)"), *Stroke.ToHex(), *Fill.ToHex()),
		FMath::Abs(Stroke.R - Fill.R) + FMath::Abs(Stroke.G - Fill.G) + FMath::Abs(Stroke.B - Fill.B) > 30);

	const FVector2D StartSize(LayoutRoot->GetWidthOverride(), LayoutRoot->GetHeightOverride());
	const FGeometry& Geometry = Magic->GetCachedGeometry();
	TestTrue(TEXT("with the HUD locked a press on the grip is the frame's"),
		Panel->NativeOnPreviewMouseButtonDown(Geometry, LeftButtonEvent(Grip, true)).IsEventHandled());
	TestTrue(TEXT("and resizes, not drags"), Panel->bResizingLayout && !Panel->bDraggingLayout);
	const FVector2D Delta(40.0, 30.0);
	Panel->NativeOnMouseMove(Geometry, LeftButtonEvent(Grip + Delta, true, true));
	Panel->NativeOnMouseButtonUp(Geometry, LeftButtonEvent(Grip + Delta, false));
	TestFalse(TEXT("the release ends it"), Magic->GetHudPanelDiagnostics().bInteractionActive);
	TestTrue(FString::Printf(TEXT("the window grew with the pointer (%.1f x %.1f)"),
		LayoutRoot->GetWidthOverride(), LayoutRoot->GetHeightOverride()),
		FMath::IsNearlyEqual(LayoutRoot->GetWidthOverride(), static_cast<float>(StartSize.X + Delta.X), 0.5f) &&
		FMath::IsNearlyEqual(LayoutRoot->GetHeightOverride(), static_cast<float>(StartSize.Y + Delta.Y), 0.5f));
	return true;
}

// Relabelling keeps the tabs that stay (their buttons, and what is bound to them); dropped tabs go,
// and a tab added again is a new button under its tooling name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiTabStripRelabelTest,
	"Mattekar.UI.WindowFrame.TabStripRelabel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiTabStripRelabelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiTabStrip* Strip = NewObject<UAcUiTabStrip>();
	const auto Labels = [](std::initializer_list<const TCHAR*> Names)
	{
		TArray<FText> Out;
		for (const TCHAR* Name : Names)
		{
			Out.Add(FText::FromString(Name));
		}
		return Out;
	};
	Strip->SetLabels(Labels({TEXT("One"), TEXT("Two"), TEXT("Three")}));
	TSharedRef<SWidget> Slate = Strip->TakeWidget();
	ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
	UButton* const First = Strip->GetTabButton(0);
	UButton* const Second = Strip->GetTabButton(1);
	UButton* const Third = Strip->GetTabButton(2);
	if (!TestTrue(TEXT("the strip builds a button per tab"), First && Second && Third))
	{
		return false;
	}
	const auto LabelOf = [Strip](int32 Index)
	{
		const UAcUiKitButton* Tab = Cast<UAcUiKitButton>(Strip->GetTabButton(Index));
		return Tab != nullptr ? Tab->GetLabelText()->GetText().ToString() : FString();
	};

	Strip->SetLabels(Labels({TEXT("One (3)"), TEXT("Two"), TEXT("Three")}));
	TestTrue(TEXT("a relabel keeps every button"), Strip->GetTabButton(0) == First &&
		Strip->GetTabButton(1) == Second && Strip->GetTabButton(2) == Third);
	TestEqual(TEXT("and shows the new label"), LabelOf(0), FString(TEXT("One (3)")));

	Strip->SelectTab(2);
	Strip->SetLabels(Labels({TEXT("One"), TEXT("Two")}));
	TestTrue(TEXT("dropping a tab keeps the others"), Strip->GetTabCount() == 2 &&
		Strip->GetTabButton(0) == First && Strip->GetTabButton(1) == Second && Strip->GetTabButton(2) == nullptr);
	TestEqual(TEXT("a selection past the tabs goes to the first"), Strip->GetSelectedIndex(), 0);
	TestTrue(TEXT("the dropped button left the strip and gave up its tooling name"),
		Third->GetOuter() != Strip && Third->GetFName() != FName(TEXT("Tab2")));

	Strip->SetLabels(Labels({TEXT("One"), TEXT("Two"), TEXT("Four")}));
	UButton* const Added = Strip->GetTabButton(2);
	TestTrue(TEXT("a tab added again is a new button"), Added != nullptr && Added != Third);
	TestEqual(TEXT("under its tooling name"), Added != nullptr ? Added->GetFName() : NAME_None, FName(TEXT("Tab2")));
	TestFalse(TEXT("and never takes the keyboard"), Added != nullptr && Added->GetIsFocusable());
	return true;
}

// #7752: outside Edit HUD, hovering a framed window's bottom-right resize grip shows the diagonal
// resize cursor (NWSE) unless another open stacked window covers that point; the title bar stays
// silent outside Edit HUD, and an active resize drag keeps the diagonal cursor query.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameResizeCursorOutsideEditHudTest,
	"Mattekar.UI.WindowFrame.ResizeCursorOutsideEditHud",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameResizeCursorOutsideEditHudTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize cursor checks are skipped"));
		return true;
	}
	FScopedHudLayoutLock Lock(0);
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcMagicWidget* Covering = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic != nullptr && Covering != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Covering->RemoveFromParent();
		Magic->RemoveFromParent();
	};
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	PaintFrameOverlay(Viewport, false);

	UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	FVector2D Title;
	if (!TestTrue(TEXT("Magic is laid out with a frame and title bar"),
		Frame != nullptr && Frame->FindTitleDragPoint(Title)))
	{
		return false;
	}
	const FGeometry& FrameGeometry = Frame->GetCachedGeometry();
	const float Half = SAcUiWindowFrame::GripSize * 0.5f;
	const FVector2D Grip = FVector2D(FrameGeometry.LocalToAbsolute(
		FVector2D(FrameGeometry.GetLocalSize()) - FVector2D(Half, Half)));

	TestEqual(TEXT("outside Edit HUD, hovering a framed window's resize grip leases NWSE"),
		Magic->GetLayoutCursorRoleAt(Grip), static_cast<uint32>(AC_CURSOR_ROLE_RESIZE_NWSE));
	TestEqual(TEXT("outside Edit HUD, hovering its title bar leases no move cursor"),
		Magic->GetLayoutCursorRoleAt(Title), static_cast<uint32>(AC_CURSOR_ROLE_UNKNOWN));

	// During an active resize drag outside Edit HUD, cursor query returns ResizeSouthEast.
	const FGeometry& MagicGeometry = Magic->GetCachedGeometry();
	const FReply Pressed = Magic->NativeOnPreviewMouseButtonDown(MagicGeometry, LeftButtonEvent(Grip, true));
	TestTrue(TEXT("press on the grip starts a resize"), Pressed.IsEventHandled());
	const FCursorReply DuringResize = Magic->NativeOnCursorQuery(MagicGeometry, LeftButtonEvent(Grip, true, true));
	TestTrue(TEXT("resize drag reports ResizeSouthEast cursor"),
		DuringResize.IsEventHandled() && DuringResize.GetCursorType() == EMouseCursor::ResizeSouthEast);
	Magic->NativeOnMouseButtonUp(MagicGeometry, LeftButtonEvent(Grip, false));

	// When a second open stacked window covers Magic's grip, Magic yields the resize cursor.
	AddExpectedMessage(TEXT("uses a first-party panel id"), EAutomationExpectedMessageFlags::Contains, 1);
	TestTrue(TEXT("a second framed window is presented above Magic"),
		WindowManager->Present(Covering, EAcUiPresentSource::ModExtension));
	Covering->SetMagicOpen(true);
	WindowManager->ApplyStack();
	FAcLayoutEntry CoverPlace;
	CoverPlace.bHasAnchor = true;
	CoverPlace.Anchor = FVector2D(Grip.X / GFramePaintWidth, Grip.Y / GFramePaintHeight);
	Covering->ApplyLayoutEntry(&CoverPlace);
	Covering->NativeTick(FGeometry::MakeRoot(FVector2D(GFramePaintWidth, GFramePaintHeight), FSlateLayoutTransform()), 0.0f);
	PaintFrameOverlay(Viewport, false);

	TestTrue(TEXT("the covering window sits above Magic in the stack"),
		WindowManager->GetStackIndex(Covering) > WindowManager->GetStackIndex(Magic));
	TestTrue(TEXT("and its frame covers Magic's grip"), Covering->IsPointerOverShownFrame(Grip));
	TestEqual(TEXT("an occluded lower window yields the resize cursor"),
		Magic->GetLayoutCursorRoleAt(Grip), static_cast<uint32>(AC_CURSOR_ROLE_UNKNOWN));
	return true;
}

// Classic floating panels paint on a dark, desaturated, slightly translucent ground in normal contrast
// and stay opaque in High Contrast; Inventory keeps its solid dark stone cave.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameClassicPanelGroundTest,
	"Mattekar.UI.WindowFrame.ClassicPanelGround",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameClassicPanelGroundTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<EAcUiStyle> PriorStyle = AcUiPresentation::GetUiStyleOverride();
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	IConsoleVariable* ClassicArtVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.ClassicArt"));
	const int32 PriorClassicArt = ClassicArtVar != nullptr ? ClassicArtVar->GetInt() : 1;
	const EConsoleVariableFlags ClassicArtSetBy = ClassicArtVar != nullptr
		? static_cast<EConsoleVariableFlags>(ClassicArtVar->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;
	if (ClassicArtVar != nullptr)
	{
		ClassicArtVar->Set(1, ClassicArtSetBy);
	}
	ON_SCOPE_EXIT
	{
		if (ClassicArtVar != nullptr)
		{
			ClassicArtVar->Set(PriorClassicArt, ClassicArtSetBy);
		}
		AcUiPresentation::SetUiStyleOverride(PriorStyle);
		AcUiPresentation::SetHighContrastOverride(PriorContrast);
	};
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	const AcUiClassicArt::FWindowArt* Art = AcUiClassicArt::FindWindowArt();
	if (!Art || !FApp::CanEverRender())
	{
		AddWarning(TEXT("No Classic art or renderer here: the Classic panel ground checks are skipped"));
		return true;
	}
	const bool bUsingAuthoredGround = Art->Ground != nullptr && Art->Ground->GetResourceObject() != nullptr &&
		Art->Ground->GetResourceObject()->GetName() == TEXT("T_ClassicKit_GroundEarth");
	FHudLayoutTestViewport Viewport;
	TSharedRef<SBorder> Backing = SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor(0.0f, 1.0f, 0.0f, 1.0f));
	UAcUiWindowFrame* Frame = NewObject<UAcUiWindowFrame>(GetTransientPackage());
	Frame->SetTitle(FText::FromString(TEXT("Character")));
	Frame->SetIdentityPanel(TEXT("CharacterSheet"));
	TSharedRef<SWidget> FrameSlate = Frame->TakeWidget();
	ON_SCOPE_EXIT { Frame->ReleaseSlateResources(true); };

	Viewport.Layer->AddSlot(0)[Backing];
	Viewport.Layer->AddSlot(1).HAlign(HAlign_Center).VAlign(VAlign_Center)
	[
		SNew(SBox).WidthOverride(300.0f).HeightOverride(300.0f)[FrameSlate]
	];

	const int32 MidX = GFramePaintWidth / 2;
	const int32 MidY = GFramePaintHeight / 2;

	// Standard panel over black: dark and desaturated (offscreen readback double-encodes sRGB: AsReadBack).
	Backing->SetBorderBackgroundColor(FLinearColor::Black);
	AcUiPresentation::SetHighContrastOverride(false);
	const FFramePaint OverBlack = PaintFrameOverlay(Viewport, true);
	if (!TestTrue(TEXT("over-black overlay read back"), OverBlack.IsValid()))
	{
		return false;
	}
	if (bUsingAuthoredGround)
	{
		const FColor DarkPixel = OverBlack.At(MidX, MidY);
		const uint8 MaxChannel = AsReadBack(FLinearColor::FromSRGBColor(FColor(24, 24, 24))).R;
		TestTrue(FString::Printf(TEXT("standard Classic ground over black is dark and desaturated (%s, max %u)"),
			*DarkPixel.ToHex(), MaxChannel),
			DarkPixel.R <= MaxChannel && DarkPixel.G <= MaxChannel && DarkPixel.B <= MaxChannel &&
			FMath::Abs(static_cast<int32>(DarkPixel.R) - static_cast<int32>(DarkPixel.B)) <= 12);
	}

	// Standard panel over bright green in normal contrast: slightly translucent.
	Backing->SetBorderBackgroundColor(FLinearColor(0.0f, 1.0f, 0.0f, 1.0f));
	const FFramePaint NormalOverGreen = PaintFrameOverlay(Viewport, true);
	const FColor Translucent = NormalOverGreen.At(MidX, MidY);
	TestTrue(FString::Printf(TEXT("standard Classic ground lets subtle world light through in normal contrast (%s)"),
		*Translucent.ToHex()), Translucent.G > Translucent.R + 20 && Translucent.G < 200);

	// High Contrast: stays opaque over bright green.
	AcUiPresentation::SetHighContrastOverride(true);
	const FFramePaint HighContrastOverGreen = PaintFrameOverlay(Viewport, true);
	const FColor OpaqueHC = HighContrastOverGreen.At(MidX, MidY);
	TestTrue(FString::Printf(TEXT("standard Classic ground is opaque in High Contrast (%s)"), *OpaqueHC.ToHex()),
		OpaqueHC.G <= OpaqueHC.R + 10);

	// Inventory in normal contrast: stays opaque over bright green (keeps its stone cave).
	AcUiPresentation::SetHighContrastOverride(false);
	Frame->SetIdentityPanel(TEXT("Inventory"));
	const FFramePaint InventoryOverGreen = PaintFrameOverlay(Viewport, true);
	const FColor OpaqueInv = InventoryOverGreen.At(MidX, MidY);
	TestTrue(FString::Printf(TEXT("Inventory keeps its opaque cave ground (%s)"), *OpaqueInv.ToHex()),
		OpaqueInv.G <= OpaqueInv.R + 10);
	return true;
}

// #8689: a tabless ACUI framed window paints only titlebar's unbroken line under its title (its empty TabStrip must not
// draw tab_line across the middle of the titlebar rule), and titlebar tucks horizontally under frame_thin's opaque band
// so no gap appears at the frame edges. A tabbed ACUI window still draws tab_line under its tabs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinTitleBarLineContinuityTest, "Mattekar.UI.Kit.Skin.TitleBarLineContinuity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinTitleBarLineContinuityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiTheme::Reload();
	const AcUiSkin::FPiece* TitleBar = AcUiSkin::Find(TEXT("titlebar"));
	const AcUiSkin::FPiece* FrameThin = AcUiSkin::Find(TEXT("frame_thin"));
	const AcUiSkin::FPiece* FrameRail = AcUiSkin::Find(TEXT("frame_thin_rail"));
	const AcUiSkin::FPiece* FrameShade = AcUiSkin::Find(TEXT("frame_thin_shade"));
	const AcUiSkin::FPiece* TabLine = AcUiSkin::Find(TEXT("tab_line"));
	if (!TestNotNull(TEXT("ACUI titlebar piece exists"), TitleBar)
		|| !TestNotNull(TEXT("ACUI frame_thin piece exists"), FrameThin)
		|| !TestNotNull(TEXT("ACUI frame_thin_rail piece exists"), FrameRail)
		|| !TestNotNull(TEXT("ACUI frame_thin_shade piece exists"), FrameShade)
		|| !TestNotNull(TEXT("ACUI tab_line piece exists"), TabLine))
	{
		return false;
	}
	// A draw element names its skin piece only by the texture's resource proxy, which a headless (-nullrhi) run's null
	// renderer leaves empty for every brush, so the paint and pixel checks below need a Slate renderer (#8767).
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No Slate renderer: the titlebar paint and pixel checks are skipped"));
		return true;
	}

	const auto ProxyOf = [](const FSlateBrush& Brush)
	{
		return Brush.GetRenderingResource(Brush.ImageSize, 1.0f).GetResourceProxy();
	};
	// Painted at layout scale 1: each piece's set for 1 pixel a unit.
	const FSlateShaderResourceProxy* TitleProxy = ProxyOf(*TitleBar->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* FrameProxy = ProxyOf(*FrameThin->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* RailProxy = ProxyOf(*FrameRail->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* ShadeProxy = ProxyOf(*FrameShade->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* TabLineProxy = ProxyOf(*TabLine->PickSet(1.0f).Brush);

	UAcUiWindowFrame* Frame = NewObject<UAcUiWindowFrame>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiWindowFrame::StaticClass(), TEXT("SkinTitleBarFrame")));
	Frame->SetTitle(FText::FromString(TEXT("Inventory")));
	const TSharedRef<SWidget> Root = Frame->TakeWidget();
	ON_SCOPE_EXIT { Frame->ReleaseSlateResources(true); };
	Frame->SynchronizeProperties();

	constexpr int32 WindowWidthPx = 400;
	constexpr int32 WindowHeightPx = 300;
	constexpr double WindowWidth = static_cast<double>(WindowWidthPx);
	constexpr double WindowHeight = static_cast<double>(WindowHeightPx);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(WindowWidth, WindowHeight));
	FHittestGrid Grid;
	const FPaintArgs PaintArgs(nullptr, Grid, FVector2D::ZeroVector, FApp::GetCurrentTime(), FApp::GetDeltaTime());
	const FGeometry PaintGeom = FGeometry::MakeRoot(FVector2D(WindowWidth, WindowHeight), FSlateLayoutTransform());

	// 1. Tabless window: titlebar draws once, tucked under frame_thin on both sides, and tab_line does not draw.
	Root->SlatePrepass(1.0f);
	FSlateWindowElementList TablessElements(Window);
	Root->Paint(PaintArgs, PaintGeom, PaintGeom.GetLayoutBoundingRect(), TablessElements, 0, FWidgetStyle(), true);

	int32 TitleCount = 0;
	int32 TabLineCount = 0;
	int32 TitleLayer = INDEX_NONE;
	int32 FrameLayer = INDEX_NONE;
	int32 RailLayer = INDEX_NONE;
	int32 ShadeLayer = INDEX_NONE;
	float TitleLeft = 0.0f;
	float TitleRight = 0.0f;
	for (const FSlateBoxElement& Box : TablessElements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
	{
		if (RailProxy && Box.GetResourceProxy() == RailProxy)
		{
			RailLayer = Box.GetLayer();
		}
		if (ShadeProxy && Box.GetResourceProxy() == ShadeProxy)
		{
			ShadeLayer = Box.GetLayer();
		}
		if (TitleProxy && Box.GetResourceProxy() == TitleProxy)
		{
			++TitleCount;
			TitleLayer = Box.GetLayer();
			const FSlateRenderTransform& Transform = Box.GetRenderTransform();
			const FVector2f Origin = Transform.TransformPoint(FVector2f::ZeroVector);
			const FVector2f Far = Transform.TransformPoint(Box.GetLocalSize());
			TitleLeft = Origin.X;
			TitleRight = Far.X;
		}
		if (FrameProxy && Box.GetResourceProxy() == FrameProxy)
		{
			FrameLayer = Box.GetLayer();
		}
		if (TabLineProxy && Box.GetResourceProxy() == TabLineProxy)
		{
			++TabLineCount;
		}
	}
	TestEqual(TEXT("tabless ACUI window draws titlebar once"), TitleCount, 1);
	TestEqual(TEXT("tabless ACUI window draws zero tab_line elements"), TabLineCount, 0);
	TestTrue(TEXT("titlebar tucks under left frame_thin band"), TitleLeft < AcUiSkinFrame::FrameBand);
	TestTrue(TEXT("titlebar tucks under right frame_thin band"), TitleRight > static_cast<float>(WindowWidth) - AcUiSkinFrame::FrameBand);
	// #8689 frame edges: the rail draws over the title bar and the frame's inner line and shade under it, not frame_thin.
	TestEqual(TEXT("the whole frame_thin does not draw beside its parts"), FrameLayer, static_cast<int32>(INDEX_NONE));
	TestTrue(TEXT("frame_thin_rail paints over titlebar"), RailLayer > TitleLayer && TitleLayer != INDEX_NONE);
	TestTrue(TEXT("frame_thin_shade paints under titlebar"), ShadeLayer != INDEX_NONE && ShadeLayer < TitleLayer);

	// 1b. Offscreen pixel check: titlebar's bright gold rule runs continuously from frame join to frame join
	// without a gap or a tab_line step at the 10-unit tab-strip inset.
	if (FApp::CanEverRender())
	{
		FWidgetRenderer* Renderer = new FWidgetRenderer(true);
		UTextureRenderTarget2D* Target = Renderer->DrawWidget(Root, FVector2D(WindowWidth, WindowHeight));
		FlushRenderingCommands();
		TArray<FColor> Pixels;
		bool bReadOk = false;
		if (Target)
		{
			if (FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource())
			{
				bReadOk = Resource->ReadPixels(Pixels);
			}
			Target->ReleaseResource();
		}
		BeginCleanup(Renderer);
		if (TestTrue(TEXT("offscreen render produced pixel buffer"),
			bReadOk && Pixels.Num() == WindowWidthPx * WindowHeightPx))
		{
			const auto PixelAt = [&Pixels](int32 X, int32 Y) -> FColor
			{
				return Pixels[Y * WindowWidthPx + X];
			};
			int32 RuleY = INDEX_NONE;
			int32 BestRowSum = -1;
			for (int32 Y = 36; Y <= 48; ++Y)
			{
				int32 RowSum = 0;
				for (int32 X = 20; X <= WindowWidthPx - 21; ++X)
				{
					RowSum += PixelAt(X, Y).R;
				}
				if (RowSum > BestRowSum)
				{
					BestRowSum = RowSum;
					RuleY = Y;
				}
			}
			if (TestTrue(TEXT("located bright titlebar rule row"), RuleY != INDEX_NONE))
			{
				// From the rail's inner edge (FrameBand: set 100's rail is 4 pixels at scale 1) to the other's: the rule
				// meets the rail with no dark line between them, and runs at full brightness to its ends.
				const int32 RailInner = static_cast<int32>(AcUiSkinFrame::FrameBand);
				const uint8 MiddleRed = PixelAt(WindowWidthPx / 2, RuleY).R;
				int32 GapCount = 0;
				for (int32 X = RailInner; X <= WindowWidthPx - 1 - RailInner; ++X)
				{
					const FColor Px = PixelAt(X, RuleY);
					if (Px.R < 80 || Px.R <= Px.B + 15 || Px.R + 12 < MiddleRed)
					{
						++GapCount;
					}
				}
				TestEqual(FString::Printf(TEXT("titlebar rule row y=%d meets the rail: no gap or shade from x=%d to x=%d"),
					RuleY, RailInner, WindowWidthPx - 1 - RailInner), GapCount, 0);
				// Verify no vertical step/stomp across the 10-unit tab inset on either side.
				TestTrue(TEXT("row above rule stays uniform across left 10u inset"),
					FMath::Abs(static_cast<int32>(PixelAt(7, RuleY - 1).R) - static_cast<int32>(PixelAt(12, RuleY - 1).R)) < 25);
				TestTrue(TEXT("row above rule stays uniform across right 10u inset"),
					FMath::Abs(static_cast<int32>(PixelAt(WindowWidthPx - 8, RuleY - 1).R)
						- static_cast<int32>(PixelAt(WindowWidthPx - 13, RuleY - 1).R)) < 25);
				TestTrue(TEXT("row below rule stays uniform across left 10u inset"),
					FMath::Abs(static_cast<int32>(PixelAt(7, RuleY + 1).R) - static_cast<int32>(PixelAt(12, RuleY + 1).R)) < 25);
				TestTrue(TEXT("row below rule stays uniform across right 10u inset"),
					FMath::Abs(static_cast<int32>(PixelAt(WindowWidthPx - 8, RuleY + 1).R)
						- static_cast<int32>(PixelAt(WindowWidthPx - 13, RuleY + 1).R)) < 25);
				TestTrue(TEXT("two rows below rule stays uniform across left 10u inset"),
					FMath::Abs(static_cast<int32>(PixelAt(7, RuleY + 2).R) - static_cast<int32>(PixelAt(12, RuleY + 2).R)) < 25);
				TestTrue(TEXT("two rows below rule stays uniform across right 10u inset"),
					FMath::Abs(static_cast<int32>(PixelAt(WindowWidthPx - 8, RuleY + 2).R)
						- static_cast<int32>(PixelAt(WindowWidthPx - 13, RuleY + 2).R)) < 25);
				TestTrue(TEXT("three rows below rule drops to dark body below titlebar"),
					static_cast<int32>(PixelAt(WindowWidthPx / 2, RuleY + 3).R) * 2
						< static_cast<int32>(PixelAt(WindowWidthPx / 2, RuleY).R));
			}
		}
	}

	// 2. Tabbed window: adding tabs restores tab_line below the tabs while keeping titlebar intact.
	if (UAcUiTabStrip* Strip = Frame->GetTabStrip())
	{
		Strip->SetLabels({FText::FromString(TEXT("Attributes")), FText::FromString(TEXT("Skills"))});
		Strip->SynchronizeProperties();
	}
	Root->SlatePrepass(1.0f);
	FSlateWindowElementList TabbedElements(Window);
	Root->Paint(PaintArgs, PaintGeom, PaintGeom.GetLayoutBoundingRect(), TabbedElements, 0, FWidgetStyle(), true);
	int32 TabbedTitleCount = 0;
	int32 TabbedLineCount = 0;
	int32 TabbedRailLayer = INDEX_NONE;
	int32 TabLineTopLayer = INDEX_NONE;
	float TabLineLeft = TNumericLimits<float>::Max();
	float TabLineRight = TNumericLimits<float>::Lowest();
	for (const FSlateBoxElement& Box : TabbedElements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
	{
		if (TitleProxy && Box.GetResourceProxy() == TitleProxy)
		{
			++TabbedTitleCount;
		}
		if (RailProxy && Box.GetResourceProxy() == RailProxy)
		{
			TabbedRailLayer = FMath::Max(TabbedRailLayer, Box.GetLayer());
		}
		if (TabLineProxy && Box.GetResourceProxy() == TabLineProxy)
		{
			++TabbedLineCount;
			TabLineTopLayer = FMath::Max(TabLineTopLayer, Box.GetLayer());
			TabLineLeft = FMath::Min(TabLineLeft, Box.GetRenderTransform().TransformPoint(FVector2f::ZeroVector).X);
			TabLineRight = FMath::Max(TabLineRight, Box.GetRenderTransform().TransformPoint(Box.GetLocalSize()).X);
		}
	}
	TestEqual(TEXT("tabbed ACUI window still draws titlebar once"), TabbedTitleCount, 1);
	TestTrue(TEXT("tabbed ACUI window draws tab_line"), TabbedLineCount > 0);
	// #8689 frame edges: the tab line runs under the rail on both sides (into the frame band), and the rail covers its ends.
	TestTrue(TEXT("tab_line reaches under the left rail"), TabLineLeft < AcUiSkinFrame::FrameBand);
	TestTrue(TEXT("tab_line reaches under the right rail"), TabLineRight > static_cast<float>(WindowWidth) - AcUiSkinFrame::FrameBand);
	TestTrue(TEXT("frame_thin_rail paints over tab_line"), TabbedRailLayer > TabLineTopLayer && TabLineTopLayer != INDEX_NONE);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
