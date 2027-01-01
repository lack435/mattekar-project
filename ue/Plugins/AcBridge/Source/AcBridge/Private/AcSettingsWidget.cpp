#include "AcSettingsWidget.h"

#include "AcGamepad.h"

#include "AcHudPanel.h"
#include "AcBridgeLog.h"
#include "AcAudioDomain.h"
#include "AcBrightnessCalibrationLayer.h"
#include "AcUiThemePickerLayer.h"
#include "AcBridgeSubsystem.h"
#include "AcLinkStatusModel.h"
#include "AcLinkStatusText.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"

#include "AcSettingsWidgetHelpers.h"
#include "AcSettingsModel.h"
#include "AcSettingsPadPane.h"
#include "AcSeasonDomain.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/NamedSlot.h"
#include "Components/PanelWidget.h"
#include "Components/SafeZone.h"
#include "Components/ScaleBox.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Kismet/GameplayStatics.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
using AcSettingsWidgetPrivate::IsCertificationWidgetRendered;

UAcLinkStatusHoverButton::UAcLinkStatusHoverButton(
	const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InitIsFocusable(false);
}

void UAcSettingsBindingButton::Configure(UAcSettingsWidget* InOwner,
	FName InActionId, EAcInputBindingDevice InDevice, EAcInputBindingSlot InSlot)
{
	Owner = InOwner;
	ActionId = InActionId;
	Device = InDevice;
	BindingSlot = InSlot;
	OnClicked.AddUniqueDynamic(this, &UAcSettingsBindingButton::HandleBindingClicked);
}

bool UAcSettingsBindingButton::SetShownBinding(bool bBound, const FString& Chord, bool bChanged,
	bool bChangedMarkersSuppressed)
{
	if (bHasShownBinding && bShownBound == bBound && ShownChord == Chord && bShownChanged == bChanged &&
		bShownChangedMarkersSuppressed == bChangedMarkersSuppressed)
	{
		return false;
	}
	bHasShownBinding = true;
	bShownBound = bBound;
	ShownChord = Chord;
	bShownChanged = bChanged;
	bShownChangedMarkersSuppressed = bChangedMarkersSuppressed;
	return true;
}

void UAcSettingsBindingButton::HandleBindingClicked()
{
	if (Owner != nullptr)
	{
		Owner->BeginBindingCapture(ActionId, Device, BindingSlot);
	}
}

void UAcSettingsWidget::SetSettingsSubsystem(UMattekarSettingsSubsystem* InSubsystem)
{
	if (SettingsSubsystem != nullptr && SettingsSubsystem->GetSettingsModel() != nullptr)
	{
		SettingsSubsystem->GetSettingsModel()->OnSettingsChanged.RemoveDynamic(
			this, &UAcSettingsWidget::HandleModelChanged);
	}
	SettingsSubsystem = InSubsystem;
	if (SettingsSubsystem != nullptr && SettingsSubsystem->GetSettingsModel() != nullptr)
	{
		SettingsSubsystem->GetSettingsModel()->OnSettingsChanged.AddUniqueDynamic(
			this, &UAcSettingsWidget::HandleModelChanged);
	}
	RefreshFromModel();
	if (UAcAudioDomain* Audio = UAcAudioDomain::FindInterfaceAudio(*this))
	{
		Audio->BindInterfaceControls(this);
	}
}

UAcSettingsModel* UAcSettingsWidget::GetSettingsModel() const
{
	return SettingsSubsystem != nullptr ? SettingsSubsystem->GetSettingsModel() : nullptr;
}

bool UAcSettingsWidget::SupportsAuthoredPresentation_Implementation() const
{
	return false;
}

void UAcSettingsWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	SetIsFocusable(true);
	// #9692: past the menu's last control Slate would go on to whatever is that way on the screen, such as the chat entry.
	for (const EUINavigation Way : {EUINavigation::Up, EUINavigation::Down, EUINavigation::Left, EUINavigation::Right})
	{
		SetNavigationRuleBase(Way, EUINavigationRule::Stop);
	}
	if (WidgetTree == nullptr || WidgetTree->RootWidget == nullptr)
	{
		Shell.bUsesNativeLayout = true;
		BuildLayout();
	}
	else if (UNamedSlot* Host = Cast<UNamedSlot>(
		WidgetTree->FindWidget(TEXT("MattekarSettingsContent"))))
	{
		Shell.bUsesNativeLayout = true;
		BuildLayout(Host);
	}
	else if (SupportsAuthoredPresentation())
	{
		Shell.bUsesNativeLayout = false;
	}
	else
	{
		UE_LOG(LogAcUi, Warning,
			TEXT("Settings authored tree has no MattekarSettingsContent slot or functional-presentation opt-in; using native layout"));
		WidgetTree->RootWidget = nullptr;
		Shell.bUsesNativeLayout = true;
		BuildLayout();
	}
	RefreshFromModel();
}

void UAcSettingsWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// ADR 0046 P5-4: as the pre-world screen, the menu is HUD under the pointer (ac_ui presses its controls).
	UAcHudPanel::RegisterHudPointerBlocker(this);
	ApplyScrollBarTheme();
	ApplyFooterSpacing();
	ApplyHeaderRuleTheme();
	AcSettingsWidgetPrivate::RefreshHeadingTexts();
	// #2468: a rebuilt Slate tree has a new scroll bar, which keeps its room again.
	ApplyRowWrapWidths();
	ApplyCreditsWrapWidth();
	if (!PresentationRefreshHandle.IsValid())
	{
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
		{
			ApplyFooterSpacing();
			ApplyHeaderRuleTheme();
			ApplyCategorySelection();
			MarkSearchResults();
			AcSettingsWidgetPrivate::RefreshHeadingTexts();
			if (ApplyScrollBarTheme())
			{
				ApplyRowWrapWidths();
				ApplyCreditsWrapWidth();
			}
		});
	}
	// #2511: the pages are built ahead again from a frame or two after the menu shows.
	ResetPagePrebuild();
	StartPad();
}

void UAcSettingsWidget::NativeDestruct()
{
	StopPad();
	if (PresentationRefreshHandle.IsValid())
	{
		AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
		PresentationRefreshHandle.Reset();
	}
	UAcHudPanel::UnregisterHudPointerBlocker(this);
	// #2425: a menu kept for its next open shows its root first (so a model refresh before then treats no page as
	// on screen). #2509: its pages leave the tree, so the next open builds no page's Slate until that page shows,
	// and are kept, so showing one builds none of its widgets. #2591: the shown page keeps its offset for then.
	RememberPageScroll();
	StopSearch();
	Shell.bShowingSettings = false;
	Shell.bShowingCredits = false;
	Shell.bDirectSettingsEntry = false;
	DetachSettingsPages();
	if (BoundLinkStatusModel != nullptr)
	{
		BoundLinkStatusModel->OnLinkStatusChanged.RemoveDynamic(
			this, &UAcSettingsWidget::HandleLinkStatusChanged);
		BoundLinkStatusModel = nullptr;
	}
	if (SettingsSubsystem != nullptr && SettingsSubsystem->GetSettingsModel() != nullptr)
	{
		SettingsSubsystem->GetSettingsModel()->OnSettingsChanged.RemoveDynamic(
			this, &UAcSettingsWidget::HandleModelChanged);
	}
	Super::NativeDestruct();
}

void UAcSettingsWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	EnsureLinkStatusBinding();
	TickStatusDismissal(InDeltaTime);
	UpdatePointerPassThrough();
	// #2397: the card follows the room the viewport leaves it (a resize, a UI Scale change).
	UpdateFrameRoom();
	// ADR 0046 P5-4: the layout rows follow the world and the profile (a no-op until either changes).
	RefreshLayoutProfileRows(false);
	// #2511: a little of the pages not built yet, while the menu shows.
	FollowGamepadSwitch();
	TickPagePrebuild();
	TickVideoMemoryRow();
	FollowSeasonAvailability();
	FollowRynthAvailability();
	TickPad();
	if (BrightnessCalibration)
	{
		BrightnessCalibration->Tick();
	}
	const float AppliedTextScale = AcUiPresentation::GetTextScale();
	if (!FMath::IsNearlyEqual(AppliedTextScale, Presentation.LastLaidOutTextScale))
	{
		Presentation.LastLaidOutTextScale = AppliedTextScale;
		// RebuildSettingsRows discards every row widget, including whichever one holds
		// keyboard focus. A player changing text scale from the keyboard would otherwise
		// be dropped out of the list mid-adjustment, which is precisely the player most
		// likely to be using this setting.
		const FName FocusedBefore = FocusedControlName();
		ApplyCategoryRailWidth();
		RebuildSettingsRows();
		ApplyFrameSizeForMode();
		RefreshFromModel();
		RestoreFocusByName(FocusedBefore);
	}
	if (DisplayConfirmationText != nullptr && SettingsSubsystem != nullptr &&
		SettingsSubsystem->IsDisplayConfirmationPending())
	{
		if (Presentation.LastAnnouncedDisplayConfirmationSeconds == INDEX_NONE)
		{
			if (UWorld* World = GetWorld())
			{
				if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
				{
					if (UAcAudioDomain* Audio = Bridge->GetDomain<UAcAudioDomain>())
					{
						Audio->PlayInterfaceSound(EAcInterfaceSoundCue::DialogQuery);
					}
				}
			}
		}
		const int32 Seconds = SettingsSubsystem->GetDisplayConfirmationSecondsRemaining();
		const FText SecondsText = FText::AsNumber(Seconds);
		const FText Confirmation = FText::Format(
			NSLOCTEXT("MattekarSettings", "DisplayCountdown",
				"Keep these display settings? Reverting in {0} seconds."),
			SecondsText);
		DisplayConfirmationText->SetText(Confirmation);
		if (Seconds != Presentation.LastAnnouncedDisplayConfirmationSeconds)
		{
			Presentation.LastAnnouncedDisplayConfirmationSeconds = Seconds;
			SetSettingsAccessibleText(DisplayConfirmationText, Confirmation);
			SetSettingsAccessibleText(KeepDisplayButton, FText::Format(
				NSLOCTEXT("MattekarSettings", "KeepDisplayCountdown",
					"Keep display settings. The preview will revert in {0} seconds unless kept."),
				SecondsText));
			SetSettingsAccessibleText(RevertDisplayButton, FText::Format(
				NSLOCTEXT("MattekarSettings", "RevertDisplayCountdown",
					"Revert display settings now. Automatic reversion occurs in {0} seconds."),
				SecondsText));
			if (Seconds == 15 || Seconds == 10 || Seconds <= 5)
			{
				AnnounceAccessibility(Confirmation);
			}
		}
	}
	else
	{
		Presentation.LastAnnouncedDisplayConfirmationSeconds = INDEX_NONE;
	}
}

void UAcSettingsWidget::EnsureLinkStatusBinding()
{
	UAcLinkStatusModel* CurrentModel = nullptr;
	if (UWorld* World = GetWorld())
	{
		if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
		{
			CurrentModel = Bridge->GetLinkStatusModel();
		}
	}
	if (CurrentModel == BoundLinkStatusModel) return;
	if (BoundLinkStatusModel != nullptr)
	{
		BoundLinkStatusModel->OnLinkStatusChanged.RemoveDynamic(
			this, &UAcSettingsWidget::HandleLinkStatusChanged);
	}
	BoundLinkStatusModel = CurrentModel;
	if (BoundLinkStatusModel != nullptr)
	{
		BoundLinkStatusModel->OnLinkStatusChanged.AddDynamic(
			this, &UAcSettingsWidget::HandleLinkStatusChanged);
	}
	RefreshLinkStatus();
}

void UAcSettingsWidget::HandleLinkStatusChanged()
{
	RefreshLinkStatus();
}

void UAcSettingsWidget::RefreshLinkStatus()
{
	if (SystemLatencyText == nullptr) return;
	// One formatter for the System Menu line and the HUD dot (ADR 0039; AcLinkStatusText).
	const FAcLinkStatusText Status = AcLinkStatusText::Describe(BoundLinkStatusModel);
	SystemLatencyText->SetText(Status.MainLine);
	SetSettingsAccessibleText(SystemLatencyText, Status.Accessible);
	if (SystemLatencyHitArea != nullptr)
	{
		SetSettingsAccessibleText(SystemLatencyHitArea, Status.Accessible);
	}
	UAcTooltipWidget::Apply(SystemLatencyHitArea, Status.Detail);
}

void UAcSettingsWidget::AnnounceAccessibility(const FText& Announcement)
{
	if (Announcement.IsEmpty())
	{
		return;
	}
	Presentation.LastAccessibilityAnnouncement = Announcement;
	++Presentation.AccessibilityAnnouncementSerial;
	if (Presentation.AccessibilityAnnouncementSerial == 0u)
	{
		++Presentation.AccessibilityAnnouncementSerial;
	}
	UGameplayStatics::AnnounceAccessibleString(Announcement.ToString());
}

bool UAcSettingsWidget::HasCertificationLayout() const
{
	return SafeZonePanel != nullptr && SettingsScaleBox != nullptr &&
		FramePanel != nullptr && SettingsScroll != nullptr && SettingsActions != nullptr;
}

bool UAcSettingsWidget::IsCertificationLayoutContainedInSafeZone() const
{
	if (!HasCertificationLayout() ||
		!IsCertificationWidgetRendered(SafeZonePanel) ||
		!IsCertificationWidgetRendered(SettingsScaleBox) ||
		!IsCertificationWidgetRendered(FramePanel))
	{
		return false;
	}
	const FSlateRect SafeRect =
		SafeZonePanel->GetCachedGeometry().GetRenderBoundingRect();
	const FSlateRect FrameRect =
		FramePanel->GetCachedGeometry().GetRenderBoundingRect();
	constexpr float Tolerance = 1.0f;
	return FrameRect.Right - FrameRect.Left > 1.0f &&
		FrameRect.Bottom - FrameRect.Top > 1.0f &&
		FrameRect.Left >= SafeRect.Left - Tolerance &&
		FrameRect.Top >= SafeRect.Top - Tolerance &&
		FrameRect.Right <= SafeRect.Right + Tolerance &&
		FrameRect.Bottom <= SafeRect.Bottom + Tolerance;
}

bool UAcSettingsWidget::AreCertificationActionsVisible() const
{
	return IsCertificationWidgetRendered(SettingsActions) &&
		IsCertificationWidgetRendered(ApplyButton) &&
		IsCertificationWidgetRendered(CancelButton) &&
		IsCertificationWidgetRendered(DefaultsButton);
}

FVector2D UAcSettingsWidget::GetCertificationLocalSize() const
{
	if (!IsCertificationWidgetRendered(FramePanel))
	{
		return FVector2D::ZeroVector;
	}
	const FSlateRect FrameRect =
		FramePanel->GetCachedGeometry().GetRenderBoundingRect();
	return FVector2D(
		FrameRect.Right - FrameRect.Left, FrameRect.Bottom - FrameRect.Top);
}

int32 UAcSettingsWidget::GetCertificationFocusableControlCount() const
{
	int32 Count = 0;
	for (UButton* Button : FocusButtons)
	{
		Count += IsCertificationWidgetRendered(Button) && Button->GetIsEnabled() ? 1 : 0;
	}
	for (const TObjectPtr<UWidget>& Control : FocusControls)
	{
		Count += IsCertificationWidgetRendered(Control.Get()) && Control->GetIsEnabled() ? 1 : 0;
	}
	return Count;
}

int32 UAcSettingsWidget::GetCertificationAccessibleControlCount() const
{
	int32 Count = 0;
#if WITH_ACCESSIBILITY
	TSet<const UWidget*> Counted;
	auto CountWidget = [&Count, &Counted](UWidget* Widget)
	{
		const TSharedPtr<SWidget> CachedWidget = IsValid(Widget)
			? Widget->GetCachedWidget() : nullptr;
		if (IsCertificationWidgetRendered(Widget) && !Counted.Contains(Widget) &&
			CachedWidget.IsValid() &&
			CachedWidget->GetAccessibleBehavior() == EAccessibleBehavior::Custom &&
			!CachedWidget->GetAccessibleText().IsEmpty())
		{
			Counted.Add(Widget);
			++Count;
		}
	};
	for (UButton* Button : FocusButtons) { CountWidget(Button); }
	for (const TObjectPtr<UWidget>& Control : FocusControls)
	{
		CountWidget(Control.Get());
	}
#endif
	return Count;
}

FString UAcSettingsWidget::GetCertificationFocusedControl() const
{
	if (PadPane && PadPane->IsEntered())
	{
		const UWidget* const On = PadPane->GetControl();
		return On ? On->GetName() : FString();
	}
	for (UButton* Button : FocusButtons)
	{
		if (IsCertificationWidgetRendered(Button) && Button->HasAnyUserFocus())
		{
			// A choice row's arrow or a strip's segment by the name tooling reaches it by
			// (WorldTooltipAnchorChoice/Increase, SeasonMode/Tab1).
			const UObject* Outer = Button->GetOuter();
			return Cast<UAcUiStepper>(Outer) || Cast<UAcUiTabStrip>(Outer) ? Outer->GetName() + TEXT("/") +
				Button->GetName() : Button->GetName();
		}
	}
	for (const TObjectPtr<UWidget>& Control : FocusControls)
	{
		if (IsCertificationWidgetRendered(Control.Get()) && Control->HasAnyUserFocus())
		{
			return Control->GetName();
		}
	}
	return FString();
}

FReply UAcSettingsWidget::NativeOnPreviewKeyDown(
	const FGeometry&, const FKeyEvent& InKeyEvent)
{
	if (BindingCapture.bActive)
	{
		const FKey Key = InKeyEvent.GetKey();
		// #9506: B is a button like any other to bind; Start (the menu's own button) cancels.
		const bool bGamepadCapture = IsGamepadCapture();
		if (bGamepadCapture && InKeyEvent.IsRepeat())
		{
			// The A that began this, still held.
			return FReply::Handled();
		}
		if (Key == EKeys::Escape || Key == (bGamepadCapture ? EKeys::Gamepad_Special_Right : EKeys::Gamepad_FaceButton_Right))
		{
			CancelBindingCapture(NSLOCTEXT(
				"MattekarSettings", "BindingCaptureCancelled", "Binding capture cancelled."));
			return FReply::Handled();
		}
		// #2637: every other key is a binding, Delete and Backspace too; clearing is the prompt's Clear button.
		FAcInputChord Chord;
		if (AcInputActionCatalog::IsModifierKey(Key))
		{
			if (BindingCapture.bMultipleModifiers)
			{
				// Keep waiting for a non-modifier; never turn the last key in a modifier
				// sequence into an accidental bare binding.
			}
			else if (BindingCapture.PendingModifierKey.IsValid() && BindingCapture.PendingModifierKey != Key)
			{
				BindingCapture.PendingModifierKey = FKey();
				BindingCapture.bBareModifierEligible = false;
				BindingCapture.bMultipleModifiers = true;
			}
			else
			{
				BindingCapture.PendingModifierKey = Key;
				BindingCapture.bBareModifierEligible = true;
			}
			if (UAcSettingsModel* Model = GetSettingsModel())
			{
				Model->SetStatus(!BindingCapture.bMultipleModifiers
					? FText::Format(
						NSLOCTEXT("MattekarSettings", "ModifierHeld",
							"{0} held; press another key, or release it to bind the modifier alone."),
						Key.GetDisplayName())
					: NSLOCTEXT("MattekarSettings", "MultipleModifiersHeld",
						"Multiple modifiers held; press a non-modifier key to complete the chord."));
			}
			return FReply::Handled();
		}
		if (!AcInputActionCatalog::TryBuildCaptureChord(InKeyEvent, Chord))
		{
			return FReply::Handled();
		}
		BindingCapture.PendingModifierKey = FKey();
		BindingCapture.bBareModifierEligible = false;
		BindingCapture.bMultipleModifiers = false;
		HandleCapturedChord(Chord);
		return FReply::Handled();
	}
	if (HandleSearchKey(InKeyEvent) || HandlePadKey(InKeyEvent))
	{
		return FReply::Handled();
	}
	if (InKeyEvent.GetKey() == EKeys::Escape ||
		InKeyEvent.GetKey() == EKeys::Gamepad_FaceButton_Right)
	{
		return HandleShellEscape(InKeyEvent.GetKey() == EKeys::Gamepad_FaceButton_Right) ? FReply::Handled() : FReply::Unhandled();
	}
	// #2637: outside a capture, Delete or Backspace clears the binding button that holds the keyboard.
	if ((InKeyEvent.GetKey() == EKeys::Delete || InKeyEvent.GetKey() == EKeys::BackSpace) &&
		ClearFocusedBinding())
	{
		return FReply::Handled();
	}
	// #2440: the brightness calibration owns the keys while it is open (Left and Right step it, Up, Down and Tab
	// move between its buttons; Enter and Space reach the focused button).
	if (IsBrightnessCalibrationOpen() && BrightnessCalibration->HandleKey(InKeyEvent))
	{
		return FReply::Handled();
	}
	// #7636: the theme picker the same way (the arrows and Tab move between its cards and buttons).
	if (IsThemePickerOpen() && ThemePicker->HandleKey(InKeyEvent))
	{
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply UAcSettingsWidget::NativeOnKeyUp(
	const FGeometry&, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	if (!BindingCapture.bActive || !BindingCapture.bBareModifierEligible ||
		Key != BindingCapture.PendingModifierKey ||
		!AcInputActionCatalog::IsModifierKey(Key))
	{
		return FReply::Unhandled();
	}
	BindingCapture.PendingModifierKey = FKey();
	BindingCapture.bBareModifierEligible = false;
	BindingCapture.bMultipleModifiers = false;
	FAcInputChord Chord;
	Chord.Key = Key;
	HandleCapturedChord(Chord);
	return FReply::Handled();
}

FReply UAcSettingsWidget::NativeOnPreviewMouseButtonDown(
	const FGeometry&, const FPointerEvent& InMouseEvent)
{
	// #2637: the capture prompt's own buttons (Clear, Cancel) take their press; anywhere else it is the binding.
	if (!BindingCapture.bActive || IsCapturePromptButtonAt(InMouseEvent.GetScreenSpacePosition()))
	{
		return FReply::Unhandled();
	}
	FAcInputChord Chord;
	Chord.Key = InMouseEvent.GetEffectingButton();
	Chord.bShift = InMouseEvent.IsShiftDown();
	Chord.bControl = InMouseEvent.IsControlDown();
	Chord.bAlt = InMouseEvent.IsAltDown();
	Chord.bCommand = InMouseEvent.IsCommandDown();
	BindingCapture.PendingModifierKey = FKey();
	BindingCapture.bBareModifierEligible = false;
	BindingCapture.bMultipleModifiers = false;
	HandleCapturedChord(Chord);
	return FReply::Handled();
}

FReply UAcSettingsWidget::NativeOnAnalogValueChanged(
	const FGeometry&, const FAnalogInputEvent& InAnalogEvent)
{
	if (!BindingCapture.bActive || FMath::Abs(InAnalogEvent.GetAnalogValue()) < 0.6f)
	{
		return FReply::Unhandled();
	}
	FAcInputChord Chord;
	Chord.Key = InAnalogEvent.GetKey();
	if (IsGamepadCapture() && !AcGamepad::IsWholeStick(AcGamepad::PhysicalControl(Chord.Key)))
	{
		// #9506: a trigger sends its travel before its press.
		Chord.Key = AcGamepad::PhysicalControl(Chord.Key);
	}
	BindingCapture.PendingModifierKey = FKey();
	BindingCapture.bBareModifierEligible = false;
	BindingCapture.bMultipleModifiers = false;
	HandleCapturedChord(Chord);
	return FReply::Handled();
}
