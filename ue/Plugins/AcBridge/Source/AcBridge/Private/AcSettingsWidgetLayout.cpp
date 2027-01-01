#include "AcSettingsWidget.h"

#include "AcSettingsPageBox.h"
#include "AcSettingsSearch.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterScreens.h"
#include "AcMenuBarDomain.h"
#include "AcMenuBarWidget.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsModel.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcGamepad.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiButtonPrompt.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSkinFrame.h"
#include "Kit/AcUiSkinPanel.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTextWrap.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ContentWidget.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SafeZone.h"
#include "Components/ScaleBox.h"
#include "Components/ScaleBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

using AcTextStyle::EAcTextRole;
using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;
using AcSettingsWidgetPrivate::MakeRowLabel;
using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
using AcSettingsWidgetPrivate::CategoryDisplayName;

UAcUiButton* UAcSettingsWidget::MakeActionButton(
	FName Name, const FText& Label, bool bPrimary, bool bDestructive)
{
	const EAcUiButtonRole Role = bDestructive ? EAcUiButtonRole::Destructive
		: bPrimary ? EAcUiButtonRole::Primary : EAcUiButtonRole::Secondary;
	UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name);
	// A shell's button (ADR 0046 section 6): it takes the keyboard and draws the shell focus edge, at the Settings
	// surface's 13 pt (#2397). Build time only, so first, then its role and label, before anything builds it.
	Button->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
	Button->SetRole(Role);
	Button->SetLabel(Label);
	// #2317 (review 23): no tooltip that only repeats the button's own words; a row that has more to say (why
	// it is off) sets its own.
	Button->SetAccessibleLabelWithoutTooltip(Label);
	FocusButtons.Add(Button);
	return Button;
}

UAcUiButton* UAcSettingsWidget::MakeStepButton(FName Name, const FText& Glyph, const FText& AccessibleLabel)
{
	UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name);
	Button->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
	Button->SetRole(EAcUiButtonRole::Compact);
	Button->SetLabel(Glyph);
	// A glyph needs its words ("Decrease UI Scale"); as before, no tooltip (the slider beside it has the row's).
	Button->SetAccessibleLabelWithoutTooltip(AccessibleLabel);
	FocusButtons.Add(Button);
	StepButtons.Add(Button);
	return Button;
}

void UAcSettingsWidget::BuildLayout(UContentWidget* AuthoredHost)
{
	if (WidgetTree == nullptr ||
		(AuthoredHost == nullptr && WidgetTree->RootWidget != nullptr))
	{
		return;
	}
	FocusButtons.Reset();
	FocusControls.Reset();
	UOverlay* Root = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("SettingsRoot"));
	Root->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (AuthoredHost != nullptr)
	{
		AuthoredHost->SetContent(Root);
	}
	else
	{
		WidgetTree->RootWidget = Root;
	}

	// #2259: what the scrim does not take, the pointer blocker under it does, but over the HUD menu
	// bar's System Menu button (UpdatePointerPassThrough). Until a hole is cut, its first piece covers
	// the whole viewport. The shell's card paints and hit-tests above both: where it lies over the
	// button (a viewport small enough to bring the centred card to the bottom-right), the card is what
	// the player sees there and it takes the press; the button is reachable wherever it shows.
	PointerBlocker = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("SettingsPointerBlocker"));
	PointerBlocker->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	PointerBlockerPieces.Reset();
	for (int32 Index = 0; Index < 4; ++Index)
	{
		UBorder* Piece = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(),
			*FString::Printf(TEXT("SettingsPointerBlocker%d"), Index));
		Piece->SetBrushColor(FLinearColor::Transparent);
		Piece->SetPadding(FMargin(0.0f));
		Piece->SetVisibility(Index == 0 ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		if (UCanvasPanelSlot* PieceSlot = PointerBlocker->AddChildToCanvas(Piece))
		{
			PieceSlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
			PieceSlot->SetOffsets(FMargin(0.0f));
		}
		PointerBlockerPieces.Add(Piece);
	}
	AppliedPassThrough = FBox2D(ForceInit);
	if (UOverlaySlot* BlockerSlot = Root->AddChildToOverlay(PointerBlocker))
	{
		BlockerSlot->SetHorizontalAlignment(HAlign_Fill);
		BlockerSlot->SetVerticalAlignment(VAlign_Fill);
	}

	// A scrim, not a backdrop. The world keeps simulating behind this menu and the player
	// can be attacked while it is open, so the surface dims for legibility but never hides
	// what is happening. It paints over the blocker and takes no press itself; its frame does.
	Backdrop = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("SettingsBackdrop"));
	AcTextStyle::RegisterScrim(Backdrop);
	Backdrop->SetBrushColor(AcTextStyle::Scrim());
	Backdrop->SetPadding(FMargin(24.0f));
	Backdrop->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (UOverlaySlot* BackdropSlot = Root->AddChildToOverlay(Backdrop))
	{
		BackdropSlot->SetHorizontalAlignment(HAlign_Fill);
		BackdropSlot->SetVerticalAlignment(VAlign_Fill);
	}

	// The layout boxes between the scrim and the frame fill the viewport: they take no press either (#2259).
	SafeZonePanel = WidgetTree->ConstructWidget<USafeZone>(
		USafeZone::StaticClass(), TEXT("SettingsSafeZone"));
	SafeZonePanel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Backdrop->SetContent(SafeZonePanel);

	SettingsScaleBox = WidgetTree->ConstructWidget<UScaleBox>(
		UScaleBox::StaticClass(), TEXT("SettingsScale"));
	SettingsScaleBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	SettingsScaleBox->SetStretch(EStretch::ScaleToFit);
	// DownOnly, never Both. Upscaling multiplied the authored point sizes by the monitor:
	// on a 3440x1440 display a ScaleToFit of this frame ran at ~2.25x, which is what made
	// the panel read as console-sized. Shrinking to fit a small window is still correct.
	SettingsScaleBox->SetStretchDirection(EStretchDirection::DownOnly);
	SafeZonePanel->AddChild(SettingsScaleBox);

	// Both dimensions depend on the mode, and ApplyFrameSizeForMode owns that. The
	// settings page needs a definite size: a fixed width so the category rail and
	// binding columns keep a stable layout, and a definite height so its scroll area
	// has something to fill. The system-menu root is four buttons and a title, so it
	// takes a narrow card and shrink-wraps its height rather than sitting in the middle
	// of wide empty gutters.
	FrameSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SettingsFrameSize"));
	FrameSize->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	SettingsScaleBox->AddChild(FrameSize);
	if (UScaleBoxSlot* FrameSlot = Cast<UScaleBoxSlot>(FrameSize->Slot))
	{
		FrameSlot->SetHorizontalAlignment(HAlign_Center);
		FrameSlot->SetVerticalAlignment(VAlign_Center);
	}

	// #8689: a skin with window art dresses the card as one of its windows (its title bar behind the shown title).
	FramePanel = AcTextStyle::MakePanel(
		WidgetTree, TEXT("SettingsFrame"), AcTextStyle::Panel(), FMargin(14.0f), UAcUiSkinPanel::StaticClass());
	FrameSize->AddChild(FramePanel);
	UVerticalBox* Main = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("SettingsMain"));
	FramePanel->SetContent(Main);

	// No wordmark here. The pre-world screens brand the product; an in-world panel the
	// player opens mid-fight spends that space on content.
	HeaderRule = AcTextStyle::MakeRule(WidgetTree, TEXT("SettingsRule"));
	AddVertical(Main, HeaderRule, FMargin(0.0f, 0.0f, 0.0f, 8.0f));
	ApplyHeaderRuleTheme();

	RootPanel = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("SystemMenuPanel"));
	AddVertical(Main, RootPanel);
	const FText RootTitleCanonical = NSLOCTEXT("MattekarSettings", "SystemMenuTitle", "System Menu");
	UTextBlock* RootTitle = AcTextStyle::MakeText(
		WidgetTree, TEXT("SystemMenuTitle"), RootTitleCanonical,
		EAcTextRole::Title, AcTextStyle::EAcTextSurface::Settings);
	AcSettingsWidgetPrivate::RegisterHeadingText(RootTitle, RootTitleCanonical);
	RootTitle->SetJustification(ETextJustify::Center);
	AddVertical(RootPanel, RootTitle, FMargin(0.0f, 0.0f, 0.0f, 14.0f));
	ResumeButton = MakeActionButton(TEXT("SystemResume"),
		NSLOCTEXT("MattekarSettings", "Resume", "Resume"), true);
	SettingsButton = MakeActionButton(TEXT("SystemSettings"),
		NSLOCTEXT("MattekarSettings", "Settings", "Settings"));
	EditHudButton = MakeActionButton(TEXT("SystemEditHud"),
		NSLOCTEXT("MattekarSettings", "EditHud", "Edit HUD"));
	SystemGamepadButton = MakeActionButton(TEXT("SystemGamepadControls"),
		NSLOCTEXT("MattekarSettings", "SystemGamepadControls", "Gamepad Controls"));
	// Known before the first paint, or the menu grows by this button a frame after it opens.
	bHasGamepadPage = AcGamepad::IsEnabled();
	SystemGamepadButton->SetVisibility(bHasGamepadPage ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	SystemGamepadButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleShowGamepadControls);
	CreditsButton = MakeActionButton(TEXT("SystemCredits"),
		NSLOCTEXT("MattekarSettings", "Credits", "Credits"));
	FeedbackButton = MakeActionButton(TEXT("SystemFeedback"),
		NSLOCTEXT("MattekarSettings", "Feedback", "Send Feedback"));
	ReturnButton = MakeActionButton(TEXT("SystemReturn"), FText::GetEmpty());
	QuitButton = MakeActionButton(TEXT("SystemQuit"),
		AcCharacterScreens::IsEnabled() ? NSLOCTEXT("MattekarSettings", "QuitToDesktop", "Quit to Desktop")
			: NSLOCTEXT("MattekarSettings", "QuitDesktop", "Quit Desktop"), false, true);
	for (UButton* Button : {ResumeButton, SettingsButton, SystemGamepadButton, EditHudButton, CreditsButton, FeedbackButton, ReturnButton,
		QuitButton})
	{
		AddVertical(RootPanel, Button, FMargin(0.0f, 5.0f));
	}
	SystemLatencyText = MakeBody(WidgetTree, TEXT("SystemLatency"),
		NSLOCTEXT("MattekarSettings", "LatencyUnavailable", "Latency: Unavailable"), true);
	SystemLatencyText->SetJustification(ETextJustify::Center);
	// This is a compact status value, not body copy. Caption styling enables wrapping by
	// default, which could split "Latency: 19 ms" even though the system card has room.
	SystemLatencyText->SetAutoWrapText(false);
	SystemLatencyHitArea = WidgetTree->ConstructWidget<UAcLinkStatusHoverButton>(
		UAcLinkStatusHoverButton::StaticClass(), TEXT("SystemLatencyHitArea"));
	{
		// A hover area for the latency line's tooltip, not a control: no plate in any state (#2397; the engine's
		// grey default style was only hidden by the transparent tint).
		FSlateBrush NoPlate;
		NoPlate.DrawAs = ESlateBrushDrawType::NoDrawType;
		FButtonStyle HitAreaStyle;
		HitAreaStyle.SetNormal(NoPlate);
		HitAreaStyle.SetHovered(NoPlate);
		HitAreaStyle.SetPressed(NoPlate);
		HitAreaStyle.SetDisabled(NoPlate);
		HitAreaStyle.SetNormalPadding(FMargin(0.0f));
		HitAreaStyle.SetPressedPadding(FMargin(0.0f));
		SystemLatencyHitArea->SetStyle(HitAreaStyle);
	}
	SystemLatencyHitArea->SetBackgroundColor(FLinearColor::Transparent);
	SystemLatencyHitArea->SetContent(SystemLatencyText);
	if (UButtonSlot* LatencySlot = Cast<UButtonSlot>(SystemLatencyText->Slot))
	{
		// UButtonSlot centers its child at the child's desired width by default. Caption
		// text can then choose a word-sized width despite the button filling the card.
		LatencySlot->SetHorizontalAlignment(HAlign_Fill);
		LatencySlot->SetVerticalAlignment(VAlign_Center);
	}
	AddVertical(RootPanel, SystemLatencyHitArea, FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	ResumeButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleResume);
	SettingsButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleOpenSettings);
	EditHudButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleEditHud);
	CreditsButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleOpenCredits);
	FeedbackButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleOpenFeedback);
	ReturnButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleReturnToCharacterSelect);
	QuitButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleQuitDesktop);
	SystemStatusText = MakeBody(WidgetTree, TEXT("SystemMenuStatus"), FText::GetEmpty(), true);
	SystemStatusText->SetJustification(ETextJustify::Center);
	AddVertical(RootPanel, SystemStatusText, FMargin(0.0f, 10.0f, 0.0f, 4.0f));

	QuitRecoveryPanel = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("QuitRecoveryPanel"));
	AddVertical(RootPanel, QuitRecoveryPanel, FMargin(0.0f, 2.0f));
	RetryQuitButton = MakeActionButton(TEXT("QuitRetry"),
		NSLOCTEXT("MattekarSettings", "RetryQuit", "Retry"), true);
	ResumeAfterQuitButton = MakeActionButton(TEXT("QuitResume"),
		NSLOCTEXT("MattekarSettings", "ResumeAfterQuit", "Resume"));
	ExitAnywayButton = MakeActionButton(TEXT("QuitExitAnyway"),
		NSLOCTEXT("MattekarSettings", "ExitAnyway", "Exit Anyway"), false, true);
	AddVertical(QuitRecoveryPanel, RetryQuitButton, FMargin(0.0f, 3.0f));
	AddVertical(QuitRecoveryPanel, ResumeAfterQuitButton, FMargin(0.0f, 3.0f));
	AddVertical(QuitRecoveryPanel, ExitAnywayButton, FMargin(0.0f, 3.0f));
	RetryQuitButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleRetryQuitDesktop);
	ResumeAfterQuitButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleResumeAfterQuitFailure);
	ExitAnywayButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleExitAnyway);

	SettingsPanel = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("SettingsPanel"));
	if (UVerticalBoxSlot* SettingsSlot = Main->AddChildToVerticalBox(SettingsPanel))
	{
		SettingsSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	const FText SettingsTitleCanonical = NSLOCTEXT("MattekarSettings", "SettingsTitle", "Settings");
	SettingsTitle = AcTextStyle::MakeText(
		WidgetTree, TEXT("SettingsTitle"), SettingsTitleCanonical,
		EAcTextRole::Title, AcTextStyle::EAcTextSurface::Settings);
	AcSettingsWidgetPrivate::RegisterHeadingText(SettingsTitle, SettingsTitleCanonical);
	SettingsTitle->SetJustification(ETextJustify::Center);
	BuildTitleLine();

	DisplayConfirmationPanel = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("DisplayConfirmationPanel"));
	DisplayConfirmationText = MakeBody(WidgetTree, TEXT("DisplayConfirmationText"),
		NSLOCTEXT("MattekarSettings", "KeepDisplayPrompt", "Keep these display settings?"));
	DisplayConfirmationText->SetJustification(ETextJustify::Center);
	AddVertical(DisplayConfirmationPanel, DisplayConfirmationText, FMargin(40.0f, 18.0f));
	UHorizontalBox* DisplayActions = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("DisplayConfirmationActions"));
	AddVertical(DisplayConfirmationPanel, DisplayActions, FMargin(120.0f, 8.0f));
	KeepDisplayButton = MakeActionButton(TEXT("KeepDisplaySettings"),
		NSLOCTEXT("MattekarSettings", "KeepDisplay", "Keep"), true);
	RevertDisplayButton = MakeActionButton(TEXT("RevertDisplaySettings"),
		NSLOCTEXT("MattekarSettings", "RevertDisplay", "Revert"), false, true);
	for (UButton* Button : {KeepDisplayButton, RevertDisplayButton})
	{
		if (UHorizontalBoxSlot* DisplayActionSlot =
			DisplayActions->AddChildToHorizontalBox(Button))
		{
			DisplayActionSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			DisplayActionSlot->SetPadding(FMargin(5.0f));
		}
	}
	KeepDisplayButton->OnClicked.AddUniqueDynamic(
		this, &UAcSettingsWidget::HandleKeepDisplayChanges);
	RevertDisplayButton->OnClicked.AddUniqueDynamic(
		this, &UAcSettingsWidget::HandleRevertDisplayChanges);
	AddVertical(SettingsPanel, DisplayConfirmationPanel);
	BuildLeaveQuestion(*SettingsPanel);

	SettingsBody = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("SettingsBody"));
	if (UVerticalBoxSlot* BodySlot = SettingsPanel->AddChildToVerticalBox(SettingsBody))
	{
		BodySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	UVerticalBox* Rail = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("SettingsCategoryRail"));
	if (UHorizontalBoxSlot* RailSlot = SettingsBody->AddChildToHorizontalBox(Rail))
	{
		RailSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
		RailSlot->SetPadding(FMargin(0.0f, 0.0f, CategoryRailGutter, 0.0f));
	}
	PresentationButton = MakeActionButton(TEXT("CategoryPresentation"),
		CategoryDisplayName(TEXT("Presentation")));
	GraphicsButton = MakeActionButton(TEXT("CategoryGraphics"), CategoryDisplayName(TEXT("Graphics")));
	ControlsButton = MakeActionButton(TEXT("CategoryControls"), CategoryDisplayName(TEXT("Controls")));
	GamepadButton = MakeActionButton(TEXT("CategoryGamepad"), CategoryDisplayName(TEXT("Gamepad")));
	InterfaceButton = MakeActionButton(TEXT("CategoryInterface"), CategoryDisplayName(TEXT("Interface")));
	AccessibilityButton = MakeActionButton(TEXT("CategoryAccessibility"), CategoryDisplayName(TEXT("Accessibility")));
	AudioButton = MakeActionButton(TEXT("CategoryAudio"), CategoryDisplayName(TEXT("Audio")));
	GameplayButton = MakeActionButton(TEXT("CategoryGameplay"), CategoryDisplayName(TEXT("Gameplay")));
	// #2974: Interface heads the rail, the page Settings opens on the first time.
	for (UButton* Button : {InterfaceButton, PresentationButton, GraphicsButton, ControlsButton, GamepadButton,
		AccessibilityButton, AudioButton, GameplayButton})
	{
		USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Width->AddChild(Button);
		CategoryWidthBoxes.Add(Width);
		AddVertical(Rail, Width, FMargin(0.0f, 4.0f));
	}
	GamepadButton->GetParent()->SetVisibility(
		bHasGamepadPage ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	GamepadButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCategoryGamepad);
	PresentationButton->OnClicked.AddUniqueDynamic(
		this, &UAcSettingsWidget::HandleCategoryPresentation);
	GraphicsButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCategoryGraphics);
	ControlsButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCategoryControls);
	InterfaceButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCategoryInterface);
	AccessibilityButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCategoryAccessibility);
	AudioButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCategoryAudio);
	GameplayButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCategoryGameplay);

	SettingsScroll = WidgetTree->ConstructWidget<UScrollBox>(
		UScrollBox::StaticClass(), TEXT("SettingsScroll"));
	if (UHorizontalBoxSlot* ScrollSlot =
		SettingsBody->AddChildToHorizontalBox(SettingsScroll))
	{
		ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	// #2509: each page's rows are a box of their own under this one, built when the page first shows (ShowSettingsPage).
	SettingsPages = WidgetTree->ConstructWidget<UAcSettingsPageBox>(
		UAcSettingsPageBox::StaticClass(), TEXT("SettingsPages"));
	SettingsScroll->AddChild(SettingsPages);
	SettingsRows = nullptr;

	// #2637: the binding capture's prompt sits over the status line, in view wherever the page is scrolled.
	BuildBindingCapturePrompt(*SettingsPanel);
	StatusText = MakeBody(WidgetTree, TEXT("SettingsStatus"), FText::GetEmpty(), true);
	StatusText->SetMinDesiredWidth(460.0f);
	AddVertical(SettingsPanel, StatusText, FMargin(0.0f, 4.0f, 0.0f, 2.0f));
	SettingsActions = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("SettingsActions"));
	AddVertical(SettingsPanel, SettingsActions, FMargin(0.0f, 0.0f, 0.0f, 0.0f));
	DefaultsButton = MakeActionButton(TEXT("SettingsDefaults"),
		NSLOCTEXT("MattekarSettings", "Defaults", "Defaults"));
	CancelButton = MakeActionButton(TEXT("SettingsCancel"),
		NSLOCTEXT("MattekarSettings", "Cancel", "Cancel"));
	ApplyButton = MakeActionButton(TEXT("SettingsApply"),
		NSLOCTEXT("MattekarSettings", "Apply", "Apply"), true);
	for (UButton* Button : {DefaultsButton, CancelButton, ApplyButton})
	{
		if (UHorizontalBoxSlot* ActionSlot = SettingsActions->AddChildToHorizontalBox(Button))
		{
			ActionSlot->SetPadding(FMargin(4.0f));
			ActionSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
	}
	DefaultsButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleDefaults);
	CancelButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCancel);
	ApplyButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleApply);

	BuildCreditsPage(Main);
	if (UAcUiSkinPanel* SkinPanel = Cast<UAcUiSkinPanel>(FramePanel))
	{
		SkinPanel->SetTitleWidgets({RootTitle, SettingsTitle->GetParent(), CreditsTitle});
	}
	ApplyScrollBarTheme();
	BuildBrightnessCalibration(*Root);
	BuildThemePicker(*Root);

	// Seed the watcher from the scale this layout was actually built at. Left at 1.0,
	// a profile with a persisted non-default scale spent its first tick rebuilding
	// everything it had just constructed.
	Presentation.LastLaidOutTextScale = AcUiPresentation::GetTextScale();
	ApplyCategoryRailWidth();
	ApplyFooterSpacing();
	// #2425: the menu opens on its root, so a Settings page's rows are built when the page shows (ShowSettings,
	// SetCategory), not on every open of the System Menu.
	if (Shell.bShowingSettings)
	{
		RebuildSettingsRows();
	}
	else
	{
		ResetFocusLists();
	}
	RootPanel->SetVisibility(Shell.bShowingSettings || Shell.bShowingCredits
		? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	SettingsPanel->SetVisibility(Shell.bShowingSettings ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (Shell.bShowingCredits)
	{
		PopulateCredits();
		CreditsPanel->SetVisibility(ESlateVisibility::Visible);
	}
	ApplyFrameSizeForMode();
	// Populate the unavailable state even when no link-status domain exists yet.
	RefreshLinkStatus();
}

bool UAcSettingsWidget::ApplyScrollBarTheme()
{
	bool bChanged = false;
	const auto SyncScroll = [&bChanged](UScrollBox* Scroll, bool& bSkinned)
	{
		if (Scroll == nullptr)
		{
			return;
		}
		if (AcUiKitStyle::ApplyScrollBarSkin(*Scroll, EAcUiScrollLook::Standard))
		{
			bChanged |= !bSkinned;
			bSkinned = true;
			return;
		}
		if (!bSkinned)
		{
			return;
		}
		bSkinned = false;
		bChanged = true;
		const UScrollBox* Defaults = GetDefault<UScrollBox>();
		Scroll->SetWidgetBarStyle(Defaults->GetWidgetBarStyle());
		Scroll->SetScrollbarThickness(Defaults->GetScrollbarThickness());
	};
	SyncScroll(SettingsScroll, bSettingsScrollSkinned);
	SyncScroll(CreditsScroll, bCreditsScrollSkinned);
	return bChanged;
}

void UAcSettingsWidget::ApplyHeaderRuleTheme()
{
	// #8689: a skin with window art dresses the card with its title bar, which already rules the head; Mattekar's
	// rule would show as a band across that bar, above the title (gvbz standards/04_frames.md "The title bar").
	if (HeaderRule)
	{
		HeaderRule->SetVisibility(AcUiSkinFrame::IsShown() ? ESlateVisibility::Collapsed
			: ESlateVisibility::Visible);
	}
}

void UAcSettingsWidget::ApplyFooterSpacing()
{
	const float ThemeGap = AcUiTheme::Get().Refs.Size.ButtonGap;
	const bool bUseTheme = ThemeGap > 0.0f;
	if (SettingsActions != nullptr)
	{
		const int32 Count = SettingsActions->GetChildrenCount();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (UWidget* Child = SettingsActions->GetChildAt(Index))
			{
				if (UHorizontalBoxSlot* ActionSlot = Cast<UHorizontalBoxSlot>(Child->Slot))
				{
					if (bUseTheme)
					{
						const float HalfGap = ThemeGap * 0.5f;
						ActionSlot->SetPadding(FMargin(Index > 0 ? HalfGap : 0.0f, 4.0f,
							Index + 1 < Count ? HalfGap : 0.0f, 4.0f));
					}
					else
					{
						ActionSlot->SetPadding(FMargin(4.0f));
					}
				}
			}
		}
		if (UVerticalBoxSlot* RowSlot = Cast<UVerticalBoxSlot>(SettingsActions->Slot))
		{
			FMargin SlotPadding = RowSlot->GetPadding();
			SlotPadding.Bottom = bUseTheme ? 6.0f : 0.0f;
			RowSlot->SetPadding(SlotPadding);
		}
	}
}

bool UAcSettingsWidget::SplitAroundHole(const FVector2D& Size, const FBox2D& Hole, TArray<FBox2D>& OutPieces)
{
	OutPieces.Reset();
	const FBox2D Whole(FVector2D::ZeroVector, Size);
	const bool bHole = Hole.bIsValid && Hole.Max.X > 0.0 && Hole.Max.Y > 0.0 && Hole.Min.X < Size.X &&
		Hole.Min.Y < Size.Y && Hole.Max.X > Hole.Min.X && Hole.Max.Y > Hole.Min.Y;
	if (!bHole)
	{
		OutPieces.Add(Whole);
		return false;
	}
	const FVector2D Min(FMath::Max(Hole.Min.X, 0.0), FMath::Max(Hole.Min.Y, 0.0));
	const FVector2D Max(FMath::Min(Hole.Max.X, Size.X), FMath::Min(Hole.Max.Y, Size.Y));
	const FBox2D Candidates[] = {
		FBox2D(FVector2D(0.0, 0.0), FVector2D(Size.X, Min.Y)),
		FBox2D(FVector2D(0.0, Max.Y), FVector2D(Size.X, Size.Y)),
		FBox2D(FVector2D(0.0, Min.Y), FVector2D(Min.X, Max.Y)),
		FBox2D(FVector2D(Max.X, Min.Y), FVector2D(Size.X, Max.Y)),
	};
	for (const FBox2D& Piece : Candidates)
	{
		if (Piece.Max.X > Piece.Min.X && Piece.Max.Y > Piece.Min.Y)
		{
			OutPieces.Add(Piece);
		}
	}
	return true;
}

const UWidget* UAcSettingsWidget::FindPointerPassThrough() const
{
	// On a page (Settings, Credits) Escape backs out first (ADR 0046 section 7), and a binding capture takes the
	// next press as the chord: the button opens only where it and Escape both close the menu.
	if (Shell.bShowingSettings || Shell.bShowingCredits || BindingCapture.bActive ||
		BindingCapture.PendingConflictChord.IsValid())
	{
		return nullptr;
	}
	if (const UWidget* Override = PointerPassThroughOverride.Get())
	{
		return Override->IsVisible() && Override->GetIsEnabled() ? Override : nullptr;
	}
	UWorld* World = GetWorld();
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcMenuBarDomain* MenuBar = Bridge ? Bridge->GetDomain<UAcMenuBarDomain>() : nullptr;
	const UAcMenuBarWidget* Bar = MenuBar ? MenuBar->GetWidget() : nullptr;
	const UWidget* Button = Bar && Bar->IsEffectivelyShown() ? Bar->GetButton(TEXT("SystemMenu")) : nullptr;
	return Button && Button->IsVisible() && Button->GetIsEnabled() ? Button : nullptr;
}

void UAcSettingsWidget::UpdatePointerPassThrough()
{
	if (!PointerBlocker || PointerBlockerPieces.Num() != 4)
	{
		return;
	}
	const FGeometry& Space = PointerBlocker->GetCachedGeometry();
	const FVector2D Size(Space.GetLocalSize());
	FBox2D Hole(ForceInit);
	if (const UWidget* Target = Size.X > 0.0 && Size.Y > 0.0 ? FindPointerPassThrough() : nullptr)
	{
		const FGeometry& Button = Target->GetCachedGeometry();
		const FVector2D TopLeft(Button.GetAbsolutePosition());
		const FVector2D BottomRight(TopLeft + FVector2D(Button.GetAbsoluteSize()));
		Hole = FBox2D(FVector2D(Space.AbsoluteToLocal(TopLeft)), FVector2D(Space.AbsoluteToLocal(BottomRight)));
	}
	TArray<FBox2D> Pieces;
	const bool bHole = SplitAroundHole(Size, Hole, Pieces);
	const FBox2D Applied = bHole ? Hole : FBox2D(ForceInit);
	if (Applied.bIsValid == AppliedPassThrough.bIsValid && (!Applied.bIsValid ||
		(Applied.Min.Equals(AppliedPassThrough.Min, 0.25) && Applied.Max.Equals(AppliedPassThrough.Max, 0.25))))
	{
		return;
	}
	AppliedPassThrough = Applied;
	for (int32 Index = 0; Index < PointerBlockerPieces.Num(); ++Index)
	{
		UBorder* Piece = PointerBlockerPieces[Index];
		UCanvasPanelSlot* PieceSlot = Piece ? Cast<UCanvasPanelSlot>(Piece->Slot) : nullptr;
		if (!PieceSlot)
		{
			continue;
		}
		if (!bHole)
		{
			// No hole: the first piece covers the whole viewport at any size.
			PieceSlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
			PieceSlot->SetOffsets(FMargin(0.0f));
			Piece->SetVisibility(Index == 0 ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
			continue;
		}
		if (!Pieces.IsValidIndex(Index))
		{
			Piece->SetVisibility(ESlateVisibility::Collapsed);
			continue;
		}
		const FBox2D& Rect = Pieces[Index];
		PieceSlot->SetAnchors(FAnchors(0.0f, 0.0f, 0.0f, 0.0f));
		PieceSlot->SetOffsets(FMargin(static_cast<float>(Rect.Min.X), static_cast<float>(Rect.Min.Y),
			static_cast<float>(Rect.GetSize().X), static_cast<float>(Rect.GetSize().Y)));
		Piece->SetVisibility(ESlateVisibility::Visible);
	}
}

/**
 * Seat a row's label/description column at a bounded width.
 *
 * Every settings row is a horizontal band of "copy on the left, control on the right".
 * The copy column previously took ESlateSizeRule::Fill, and so did the control that
 * followed it -- two siblings competing for the same space. A description long enough to
 * wrap then spilled under the control instead of stopping at its own column edge.
 * A fixed column keeps the controls aligned down the page as a bonus.
 */
float UAcSettingsWidget::ScaledUnits(float BaseUnits)
{
	return BaseUnits * FMath::Max(
		0.1f, AcUiPresentation::GetTextScale());
}

void UAcSettingsWidget::AddCopyColumn(
	UHorizontalBox* Row, UVerticalBox* Copy, FName Name, bool bFillRow)
{
	UWidget* Child = Copy;
	// #2468: the copy's width, known before any paint, for ApplyRowWrapWidths. A filling copy gets the row less its
	// gutter and the control column beside it (AddControlColumn, the only control a filling row has).
	FCopyColumn& Column = CopyColumns.Add(Row);
	Column.Copy = Copy;
	Column.FixedWidth = bFillRow ? 0.0f : ScaledUnits(SettingsCopyColumnWidth);
	Column.Reserve = bFillRow ? ScaledUnits(SettingsCopyColumnGutter) + ScaledUnits(SettingsChoiceColumnWidth) +
		2.0f * SettingsControlColumnPadding : 0.0f;
	if (!bFillRow)
	{
		USizeBox* CopyWidth = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), *FString::Printf(TEXT("%sCopy"), *Name.ToString()));
		CopyWidth->SetWidthOverride(ScaledUnits(SettingsCopyColumnWidth));
		CopyWidth->AddChild(Copy);
		Child = CopyWidth;
	}
	if (UHorizontalBoxSlot* CopySlot = Row->AddChildToHorizontalBox(Child))
	{
		CopySlot->SetSize(FSlateChildSize(bFillRow
			? ESlateSizeRule::Fill : ESlateSizeRule::Automatic));
		CopySlot->SetVerticalAlignment(VAlign_Center);
		CopySlot->SetPadding(FMargin(0.0f, 0.0f, ScaledUnits(SettingsCopyColumnGutter), 0.0f));
	}
}

UHorizontalBox* UAcSettingsWidget::MakeSliderRow(
	FName Name, const FText& Label, const FText& Description,
	TObjectPtr<UAcUiSlider>& OutSlider, TObjectPtr<UTextBlock>& OutValue,
	float MinValue, float MaxValue, float Step, float ValueColumnWidth)
{
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), Name);
	UVerticalBox* Copy = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	AddVertical(Copy, MakeRowLabel(WidgetTree, *FString::Printf(TEXT("%sLabel"), *Name.ToString()),
		Label));
	AddVertical(Copy, MakeBody(WidgetTree, *FString::Printf(TEXT("%sDescription"), *Name.ToString()),
		Description, true), FMargin(0.0f, 3.0f, 0.0f, 0.0f));
	AddCopyColumn(Row, Copy, Name);
	UAcUiButton* Down = MakeStepButton(*FString::Printf(TEXT("%sDown"), *Name.ToString()),
		NSLOCTEXT("MattekarSettings", "DecreaseSymbol", "-"), FText::Format(
		NSLOCTEXT("MattekarSettings", "DecreaseSetting", "Decrease {0}"), Label));
	OutSlider = WidgetTree->ConstructWidget<UAcUiSlider>(UAcUiSlider::StaticClass(),
		*FString::Printf(TEXT("%sSlider"), *Name.ToString()));
	// The kit slider (#2397), built for the shell: it takes the keyboard and draws the shell focus edge. Build time
	// only, so before anything builds it.
	OutSlider->SetShellFocusable(true);
	OutSlider->SetMinValue(MinValue);
	OutSlider->SetMaxValue(MaxValue);
	OutSlider->SetStepSize(Step);
	// A mouse sends bursts of moves, over a hundred in a frame: only one that crosses a step should cost a refresh.
	OutSlider->MouseUsesStep = true;
	UAcTooltipWidget::Apply(OutSlider, FText::Format(
		NSLOCTEXT("MattekarSettings", "LabelDescription", "{0}. {1}"), Label, Description));
	FocusControls.Add(OutSlider);
	OutValue = MakeBody(WidgetTree, *FString::Printf(TEXT("%sValue"), *Name.ToString()), FText::GetEmpty());
	// Fixed, and never wrapping. This label is inches from the slider handle: as a
	// wrapping, min-width block, appending "(changed)" on the first drag delta pushed it
	// onto a second line, which re-flowed the row and moved the handle out from under
	// the cursor. A readout beside a control it can displace has to be metrically inert.
	OutValue->SetAutoWrapText(false);
	USizeBox* ValueWidth = WidgetTree->ConstructWidget<USizeBox>(
		USizeBox::StaticClass(), *FString::Printf(TEXT("%sValueWidth"), *Name.ToString()));
	ValueWidth->SetWidthOverride(ScaledUnits(ValueColumnWidth));
	ValueWidth->AddChild(OutValue);
	UAcUiButton* Up = MakeStepButton(*FString::Printf(TEXT("%sUp"), *Name.ToString()),
		NSLOCTEXT("MattekarSettings", "IncreaseSymbol", "+"), FText::Format(
		NSLOCTEXT("MattekarSettings", "IncreaseSetting", "Increase {0}"), Label));
	for (UWidget* Widget : {static_cast<UWidget*>(Down), static_cast<UWidget*>(OutSlider.Get()),
		static_cast<UWidget*>(ValueWidth), static_cast<UWidget*>(Up)})
	{
		if (UHorizontalBoxSlot* ControlSlot = Row->AddChildToHorizontalBox(Widget))
		{
			// The slider's room clears its focus edge, drawn just outside it.
			ControlSlot->SetPadding(Widget == OutSlider ? FMargin(10.0f, 5.0f) : FMargin(5.0f));
			ControlSlot->SetVerticalAlignment(VAlign_Center);
			if (Widget == OutSlider) { ControlSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill)); }
		}
	}
	if (Name == TEXT("UiScale"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleUiScaleDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleUiScaleUp);
	}
	else if (Name == TEXT("RynthWindowSize"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleRynthWindowSizeDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleRynthWindowSizeUp);
	}
	else if (Name == TEXT("TextScale"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleTextScaleDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleTextScaleUp);
	}
	else if (Name == TEXT("FrameRateLimit"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleFrameRateDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleFrameRateUp);
	}
	else if (Name == TEXT("BackgroundFrameRateLimit"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleBackgroundFrameRateDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleBackgroundFrameRateUp);
	}
	else if (Name == TEXT("ResolutionScale"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleResolutionScaleDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleResolutionScaleUp);
	}
	else if (Name == TEXT("Brightness"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleBrightnessDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleBrightnessUp);
	}
	else if (Name == TEXT("LookHorizontal"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLookHorizontalDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLookHorizontalUp);
	}
	else if (Name == TEXT("LookVertical"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLookVerticalDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLookVerticalUp);
	}
	else if (Name == TEXT("WorldVolume"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleWorldVolumeDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleWorldVolumeUp);
	}
	else if (Name == TEXT("AmbienceVolume"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleAmbienceVolumeDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleAmbienceVolumeUp);
	}
	else if (Name == TEXT("WeatherVolume"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleWeatherVolumeDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleWeatherVolumeUp);
	}
	else if (Name == TEXT("InterfaceVolume"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleInterfaceVolumeDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleInterfaceVolumeUp);
	}
	else if (Name == TEXT("TerrainHighlightDistance"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleTerrainHighlightDistanceDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleTerrainHighlightDistanceUp);
	}
	else if (Name == TEXT("TerrainHighlightOpacity"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleTerrainHighlightOpacityDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleTerrainHighlightOpacityUp);
	}
	else if (Name == TEXT("NameplateDistance"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNameplateDistanceDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNameplateDistanceUp);
	}
	else if (Name == TEXT("NameplateEffectIconSize"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNameplateEffectIconSizeDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNameplateEffectIconSizeUp);
	}
	else if (Name == TEXT("LowHealthWarningThreshold"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLowHealthWarningThresholdDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLowHealthWarningThresholdUp);
	}
	else if (Name == TEXT("DefaultCameraDistance"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleDefaultCameraDistanceDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleDefaultCameraDistanceUp);
	}
	else if (Name == TEXT("GamepadLook"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadLookDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadLookUp);
	}
	else if (Name == TEXT("GamepadDeadZone"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadDeadZoneDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadDeadZoneUp);
	}
	else if (Name == TEXT("GamepadVibration"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadVibrationDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadVibrationUp);
	}
	else if (Name == TEXT("MusicVolume"))
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleMusicVolumeDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleMusicVolumeUp);
	}
	else
	{
		Down->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleEffectsVolumeDown);
		Up->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleEffectsVolumeUp);
	}
	return Row;
}

UHorizontalBox* UAcSettingsWidget::MakeToggleRow(
	FName Name, const FText& Label, const FText& Description,
	TObjectPtr<UAcUiCheckBox>& OutCheckBox)
{
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), Name);
	UVerticalBox* Copy = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	AddVertical(Copy, MakeRowLabel(WidgetTree, *FString::Printf(TEXT("%sLabel"), *Name.ToString()),
		Label));
	AddVertical(Copy, MakeBody(WidgetTree, *FString::Printf(TEXT("%sDescription"), *Name.ToString()),
		Description, true), FMargin(0.0f, 3.0f, 0.0f, 0.0f));
	AddCopyColumn(Row, Copy, Name, true);
	// The kit check box (#2397), built for the shell at the Settings density; its label stays in the copy column (the
	// user's call), so the box has none of its own.
	OutCheckBox = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(),
		*FString::Printf(TEXT("%sCheck"), *Name.ToString()));
	OutCheckBox->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
	// Large (#2466, review 26): the Regular box read small beside the Settings stepper arrows.
	OutCheckBox->SetBoxSize(EAcUiCheckBoxSize::Large);
	UAcTooltipWidget::Apply(OutCheckBox, FText::Format(
		NSLOCTEXT("MattekarSettings", "ToggleLabelDescription", "{0}. {1}"), Label, Description));
	FocusControls.Add(OutCheckBox);
	// The unapplied-change marker sits just left of the box, as a choice row's sits after its value; there is no
	// On/Off line (the box says it). Collapsed while there is no change, so the box lands where it always has and
	// an empty line never grows the row (SetToggleChanged).
	UTextBlock* ChangedMark = MakeBody(WidgetTree, *FString::Printf(TEXT("%sChanged"), *Name.ToString()),
		FText::GetEmpty());
	ChangedMark->SetAutoWrapText(false);
	ChangedMark->SetVisibility(ESlateVisibility::Collapsed);
	ToggleChangedMarks.Add(OutCheckBox, ChangedMark);
	UHorizontalBox* Control = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		*FString::Printf(TEXT("%sControl"), *Name.ToString()));
	if (UHorizontalBoxSlot* MarkSlot = Control->AddChildToHorizontalBox(ChangedMark))
	{
		MarkSlot->SetPadding(FMargin(0.0f, 0.0f, 4.0f, 0.0f));
		MarkSlot->SetVerticalAlignment(VAlign_Center);
	}
	if (UHorizontalBoxSlot* BoxSlot = Control->AddChildToHorizontalBox(OutCheckBox))
	{
		BoxSlot->SetVerticalAlignment(VAlign_Center);
	}
	// In the choice rows' control column, at its right edge: the box ends where a stepper's arrows do (#2468).
	AddControlColumn(Row, Control, *FString::Printf(TEXT("%sCheckWidth"), *Name.ToString()), 12.0f);
	return Row;
}

void UAcSettingsWidget::AddControlColumn(UHorizontalBox* Row, UWidget* Control, FName Name, float VerticalPadding,
	float WidthUnits)
{
	USizeBox* Column = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), Name);
	// Fixed, not a minimum (#2468): a longer value is cut short with an ellipsis rather than widening the column,
	// and the copy beside it has a known width (AddCopyColumn's reserve).
	Column->SetWidthOverride(ScaledUnits(WidthUnits));
	Column->AddChild(Control);
	if (USizeBoxSlot* ControlSlot = Cast<USizeBoxSlot>(Control->Slot))
	{
		// A stepper fills the column; a toggle's marker and check box (MakeToggleRow) keep their size at its right edge.
		ControlSlot->SetHorizontalAlignment(Control->IsA<UAcUiCheckBox>() || Control->IsA<UHorizontalBox>()
			? HAlign_Right : HAlign_Fill);
		ControlSlot->SetVerticalAlignment(VAlign_Center);
	}
	if (UHorizontalBoxSlot* ColumnSlot = Row->AddChildToHorizontalBox(Column))
	{
		ColumnSlot->SetPadding(FMargin(SettingsControlColumnPadding, VerticalPadding));
		ColumnSlot->SetVerticalAlignment(VAlign_Center);
	}
}

UHorizontalBox* UAcSettingsWidget::MakeChoiceRow(
	FName Name, FName SettingId, const FText& Label, const FText& Description, const FText& Tooltip)
{
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), Name);
	UVerticalBox* Copy = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	AddVertical(Copy, MakeRowLabel(
		WidgetTree, *FString::Printf(TEXT("%sLabel"), *Name.ToString()), Label));
	AddVertical(Copy, MakeBody(
		WidgetTree, *FString::Printf(TEXT("%sDescription"), *Name.ToString()),
		Description, true), FMargin(0.0f, 3.0f, 0.0f, 0.0f));
	// The stepper is fixed too, so the copy takes the slack here as well.
	AddCopyColumn(Row, Copy, Name, true);

	// A kit stepper in Choice mode (#2397): "<" the value ">", each arrow asking the draft to move (the subsystem owns
	// the list); its payload's Key is the setting. Shell-focusable at the Settings density, both build time only.
	UAcUiStepper* Stepper = WidgetTree->ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(),
		*FString::Printf(TEXT("%sChoice"), *Name.ToString()));
	Stepper->SetMode(EAcUiStepperMode::Choice);
	Stepper->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
	Stepper->SetValueName(Label);
	FAcUiPayload Payload;
	Payload.Key = SettingId;
	Stepper->SetPayload(Payload);
	Stepper->OnStepperStepRequested().AddUObject(this, &UAcSettingsWidget::HandleChoiceStepRequested);
	// Its arrows now, for the row's focus, accessible text and deep links; its Slate when the page's is built (#2511).
	Stepper->BuildControls();
	ChoiceSteppers.Add(SettingId, Stepper);
	for (UAcUiButton* Arrow : {Stepper->GetDecreaseButton(), Stepper->GetIncreaseButton()})
	{
		if (Arrow != nullptr)
		{
			FocusButtons.Add(Arrow);
		}
	}
	// A value longer than the column is cut short with an ellipsis; the row's accessible text says it in full.
	AddControlColumn(Row, Stepper, *FString::Printf(TEXT("%sChoiceWidth"), *Name.ToString()),
		SettingsControlColumnPadding);
	if (!Tooltip.IsEmpty())
	{
		// On the row, not the stepper: the label and caption are hit-testable text, so hovering the words shows it,
		// and the arrows (their own tooltips cleared by SetChoiceRow) bubble up to it too.
		UAcTooltipWidget::Apply(Row, FText::Format(
			NSLOCTEXT("MattekarSettings", "ChoiceLabelTooltip", "{0}. {1}"), Label, Tooltip));
		SearchIndex->Notes.FindOrAdd(Row).Tooltip = Tooltip;
	}
	return Row;
}

float UAcSettingsWidget::SettingsRowsWidth(float ScrollBarRoom) const
{
	if (!FrameSize || !FrameSize->IsWidthOverride() || !FramePanel || !SettingsBody || !SettingsScroll)
	{
		return 0.0f;
	}
	// Read from the boxes as they are set, so a padding changed elsewhere never leaves this behind.
	float Width = FrameSize->GetWidthOverride();
	const FMargin FramePadding = FramePanel->GetPadding();
	Width -= FramePadding.Left + FramePadding.Right;
	for (int32 Index = 0; Index < SettingsBody->GetChildrenCount(); ++Index)
	{
		const UWidget* Column = SettingsBody->GetChildAt(Index);
		const UHorizontalBoxSlot* ColumnSlot = Column ? Cast<UHorizontalBoxSlot>(Column->Slot) : nullptr;
		if (ColumnSlot == nullptr)
		{
			continue;
		}
		Width -= ColumnSlot->GetPadding().Left + ColumnSlot->GetPadding().Right;
		if (Column != SettingsScroll)
		{
			// The category rail: as wide as its buttons' fixed widths (ApplyCategoryRailWidth).
			Width -= CategoryWidthBoxes.Num() > 0 && CategoryWidthBoxes[0] ? CategoryWidthBoxes[0]->GetWidthOverride() : 0.0f;
		}
	}
	const FMargin Scrolled = SettingsScroll->GetWidgetStyle().VerticalScrolledContentPadding;
	return Width - Scrolled.Left - Scrolled.Right - ScrollBarRoom;
}

void UAcSettingsWidget::ApplyRowWrapWidths()
{
	if (!SettingsPages || !SettingsScroll || !Shell.bShowingSettings || !Shell.bUsesNativeLayout)
	{
		return;
	}
	const float RowsWidth = SettingsRowsWidth(AcUiTextWrap::ReserveScrollBarRoom(*SettingsScroll));
	if (RowsWidth <= 1.0f)
	{
		return;
	}
	TArray<UWidget*> Rows;
	if (IsSearching())
	{
		for (UWidget* Page : SettingsPages->GetShownChildren())
		{
			const UAcSettingsPageBox* PageBox = Cast<UAcSettingsPageBox>(Page);
			Rows.Append(PageBox ? PageBox->GetShownChildren() : TArray<UWidget*>{Page});
		}
	}
	else if (SettingsRows)
	{
		Rows = SettingsRows->GetAllChildren();
	}
	for (UWidget* Row : Rows)
	{
		if (Row == nullptr)
		{
			continue;
		}
		const UVerticalBoxSlot* RowSlot = Cast<UVerticalBoxSlot>(Row->Slot);
		const float Width = RowsWidth - (RowSlot != nullptr ? RowSlot->GetPadding().Left + RowSlot->GetPadding().Right : 0.0f);
		if (const FCopyColumn* Column = CopyColumns.Find(Row))
		{
			if (UVerticalBox* Copy = Column->Copy.Get())
			{
				AcUiTextWrap::SetKnownWrapWidthUnder(*Copy, Column->FixedWidth > 0.0f ? Column->FixedWidth : Width - Column->Reserve);
			}
			continue;
		}
		AcUiTextWrap::SetKnownWrapWidthUnder(*Row, Width);
	}
}

/**
 * The columns of a page's binding rows. While ac.Gamepad is on, the pad's two are on the Gamepad page, not on Controls.
 */
static TConstArrayView<EAcInputBindingDevice> BindingRowDevices(bool bGamepadPage, bool bHasGamepadPage)
{
	static const EAcInputBindingDevice Devices[] = {EAcInputBindingDevice::KeyboardMouse, EAcInputBindingDevice::Gamepad};
	return bGamepadPage ? MakeArrayView(Devices + 1, 1) : MakeArrayView(Devices, bHasGamepadPage ? 1 : 2);
}

/**
 * One binding row: the action name in the shared copy column, then two or four fixed-width
 * cells. The cells are what let MakeBindingHeader's labels sit over real columns --
 * previously the four device/slot names were a single run of text above buttons that
 * happened to be laid out horizontally, so they aligned to nothing.
 *
 * The action's internal id (move.forward) is deliberately not shown. It is a lookup key
 * for the binding store, not something a player needs or can act on.
 */
UHorizontalBox* UAcSettingsWidget::MakeBindingHeader(bool bGamepadPage)
{
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), bGamepadPage ? TEXT("GamepadBindingColumns") : TEXT("BindingColumns"));
	USizeBox* NameGutter = WidgetTree->ConstructWidget<USizeBox>(
		USizeBox::StaticClass(), bGamepadPage ? TEXT("GamepadBindingColumnsGutter") : TEXT("BindingColumnsGutter"));
	NameGutter->SetWidthOverride(ScaledUnits(SettingsCopyColumnWidth));
	if (UHorizontalBoxSlot* GutterSlot = Header->AddChildToHorizontalBox(NameGutter))
	{
		GutterSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
		// Must match AddCopyColumn's padding exactly, or the headers drift off the cells.
		GutterSlot->SetPadding(FMargin(0.0f, 0.0f, ScaledUnits(SettingsCopyColumnGutter), 0.0f));
	}
	SearchIndex->Notes.FindOrAdd(Header).bColumns = true;
	const FText Labels[] = {
		NSLOCTEXT("MattekarSettings", "BindingColumnKeyboardPrimary", "Key 1"),
		NSLOCTEXT("MattekarSettings", "BindingColumnKeyboardSecondary", "Key 2"),
		bGamepadPage ? NSLOCTEXT("MattekarSettings", "BindingColumnButtonPrimary", "Button")
			: NSLOCTEXT("MattekarSettings", "BindingColumnGamepadPrimary", "Pad 1"),
		bGamepadPage ? NSLOCTEXT("MattekarSettings", "BindingColumnButtonSecondary", "Second")
			: NSLOCTEXT("MattekarSettings", "BindingColumnGamepadSecondary", "Pad 2")};
	const TConstArrayView<EAcInputBindingDevice> Devices = BindingRowDevices(bGamepadPage, bHasGamepadPage);
	const int32 First = bGamepadPage ? 2 : 0;
	for (int32 Index = First; Index < First + 2 * Devices.Num(); ++Index)
	{
		UTextBlock* Cell = MakeBody(WidgetTree,
			*FString::Printf(TEXT("%sBindingColumn%d"), bGamepadPage ? TEXT("Gamepad") : TEXT(""), Index),
			Labels[Index], true);
		Cell->SetJustification(ETextJustify::Center);
		USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Width->SetWidthOverride(ScaledUnits(BindingCellWidth));
		Width->AddChild(Cell);
		if (UHorizontalBoxSlot* CellSlot = Header->AddChildToHorizontalBox(Width))
		{
			CellSlot->SetPadding(FMargin(3.0f, 0.0f));
		}
	}
	return Header;
}

UHorizontalBox* UAcSettingsWidget::MakeBindingRow(
	const FAcInputActionDefinition& Definition, bool bGamepadPage)
{
	FString SafeId = Definition.Id.ToString();
	SafeId.ReplaceInline(TEXT("."), TEXT("_"));
	// An action has a row on both pages, so the Gamepad page's names are its own; the buttons' name their device.
	const TCHAR* const Prefix = bGamepadPage ? TEXT("Gamepad") : TEXT("");
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), *FString::Printf(TEXT("%sBindingRow_%s"), Prefix, *SafeId));
	UVerticalBox* Copy = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass());
	AddVertical(Copy, MakeRowLabel(WidgetTree,
		*FString::Printf(TEXT("%sBindingLabel_%s"), Prefix, *SafeId), Definition.DisplayName));
	if (bGamepadPage)
	{
		if (Definition.CombatModes != EAcInputCombatModes::Any)
		{
			AddVertical(Copy, MakeBody(WidgetTree, *FString::Printf(TEXT("GamepadBindingModes_%s"), *SafeId),
				FText::Format(NSLOCTEXT("MattekarSettings", "GamepadBindingModes", "In {0}."),
					AcSettingsWidgetPrivate::CombatModesText(Definition.CombatModes)), true));
		}
	}
	else if (Definition.CombatModes == EAcInputCombatModes::Any)
	{
		// #3698: which of its keys a mode-specific action takes over, and in which modes.
		UTextBlock* LayerNote = MakeBody(WidgetTree, *FString::Printf(TEXT("BindingLayerNote_%s"), *SafeId),
			FText::GetEmpty(), true);
		AddVertical(Copy, LayerNote);
		BindingLayerNotes.Add(Definition.Id, LayerNote);
		if (const UAcSettingsModel* Model = GetSettingsModel())
		{
			RefreshBindingLayerNote(Definition.Id, *LayerNote, *Model);
		}
		else
		{
			LayerNote->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
	AddCopyColumn(Row, Copy, *FString::Printf(TEXT("%sBindingName_%s"), Prefix, *SafeId));
	UHorizontalBox* Slots = Row;
	for (const EAcInputBindingDevice Device : BindingRowDevices(bGamepadPage, bHasGamepadPage))
	{
		for (EAcInputBindingSlot BindingSlotValue : {
			EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
		{
			const FString Name = FString::Printf(TEXT("Binding_%s_%s_%s"), *SafeId,
				AcInputActionCatalog::DeviceName(Device), AcInputActionCatalog::SlotName(BindingSlotValue));
			UAcSettingsBindingButton* Button =
				WidgetTree->ConstructWidget<UAcSettingsBindingButton>(
					UAcSettingsBindingButton::StaticClass(), *Name);
			// A kit word button (#2397), built as MakeActionButton's; its label is the bound chord, which shrinks
			// to fit the cell (the kit's label-fit rule), and its accessible label is set with its value.
			Button->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
			Button->SetRole(EAcUiButtonRole::Secondary);
			Button->SetLow(true);
			Button->Configure(this, Definition.Id, Device, BindingSlotValue);
			UWidget* Cell = Button;
			if (bGamepadPage)
			{
				UAcUiButtonPrompt* const Picture = WidgetTree->ConstructWidget<UAcUiButtonPrompt>();
				Picture->ShowOnly(EAcInputDevice::Gamepad);
				Picture->SetPictureHeight(20.0f);
				Button->SetPicture(Picture);
				UOverlay* const Both = WidgetTree->ConstructWidget<UOverlay>();
				for (UWidget* const Part : {static_cast<UWidget*>(Button), static_cast<UWidget*>(Picture)})
				{
					UOverlaySlot* const PartSlot = Both->AddChildToOverlay(Part);
					PartSlot->SetHorizontalAlignment(Part == Button ? HAlign_Fill : HAlign_Center);
					PartSlot->SetVerticalAlignment(Part == Button ? VAlign_Fill : VAlign_Center);
				}
				Cell = Both;
			}
			// #2511: built with its chord, so showing the page sets no label (each set restyles the button).
			if (const UAcSettingsModel* Model = GetSettingsModel())
			{
				RefreshBindingButton(*Button, *Model);
			}
			else
			{
				Button->SetLabel(NSLOCTEXT("MattekarSettings", "Unbound", "None"));
			}
			const bool bBindingsWritable = SettingsSubsystem != nullptr &&
				SettingsSubsystem->GetAccountBindingScope().bWritable;
			Button->SetIsEnabled(bBindingsWritable);
			BindingButtons.Add(Button);
			FocusButtons.Add(Button);
			USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
			Width->SetWidthOverride(ScaledUnits(BindingCellWidth));
			Width->AddChild(Cell);
			if (UHorizontalBoxSlot* ButtonSlot = Slots->AddChildToHorizontalBox(Width))
			{
				ButtonSlot->SetPadding(FMargin(3.0f));
				ButtonSlot->SetVerticalAlignment(VAlign_Center);
			}
		}
	}
	return Row;
}
