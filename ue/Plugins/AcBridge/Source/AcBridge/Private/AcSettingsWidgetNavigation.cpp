#include "AcSettingsWidget.h"

#include "AcSettingsPageBox.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcBrightnessCalibrationLayer.h"
#include "AcBridgeSubsystem.h"
#include "AcSeasonDomain.h"
#include "AcSettingsModel.h"
#include "AcShellGamepad.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiSkinFrame.h"
#include "Components/HorizontalBox.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Components/VerticalBox.h"
#include "MattekarFeedbackSubsystem.h"
#include "MattekarSettingsSubsystem.h"
#include "Engine/GameInstance.h"

using AcSettingsWidgetPrivate::CategoryDisplayName;

void UAcSettingsWidget::SetCategory(FName CategoryId)
{
	if (BindingCapture.bActive || BindingCapture.PendingConflictChord.IsValid())
	{
		CancelBindingCapture();
	}
	// #9542: out of a search a page shows where the player left it, the one they came from too.
	const bool bOtherPage = StopSearch() || Shell.ActiveCategory != CategoryId;
	if (bOtherPage)
	{
		RememberPageScroll();
	}
	Shell.ActiveCategory = CategoryId;
	if (SettingsSubsystem != nullptr && SettingsSubsystem->GetSettingsModel() != nullptr)
	{
		TGuardValue<bool> Switching(Shell.bSwitchingPage, true);
		SettingsSubsystem->GetSettingsModel()->SetDeepLink(CategoryId, NAME_None);
	}
	// #2509: a page shown before in this menu shows its kept rows.
	ShowSettingsPage();
	// #2591 (replacing #2561's top on every switch): every page shares one scroll box, so a switched-to page shows at
	// its own kept offset (the top on its first show), not at the last page's. Before this frame's paint, so the page
	// never shows at another offset first. A click on the page shown keeps its place.
	if (bOtherPage)
	{
		RestorePageScroll();
	}
	AnnounceAccessibility(FText::Format(
		NSLOCTEXT("MattekarSettings", "CategoryAnnouncement", "{0} settings"),
		CategoryDisplayName(CategoryId)));
}

bool UAcSettingsWidget::IsGameplayPageStale() const
{
	const UAcSettingsModel* Model = SettingsSubsystem != nullptr ? SettingsSubsystem->GetSettingsModel() : nullptr;
	return Model != nullptr && SettingsPageRows.Contains(TEXT("Gameplay")) &&
		Model->IsGameplayAvailable() == GameplayCheckBoxes.IsEmpty();
}

void UAcSettingsWidget::DetachSettingsPages()
{
	// #2511: a page built ahead but not in the tree yet lets its rows' Slate go too, and is built again when shown.
	for (TPair<FName, FSettingsPage>& Kept : SettingsPageCache)
	{
		Kept.Value.WarmedRows = 0;
		UVerticalBox* Rows = SettingsPageRows.FindRef(Kept.Key);
		if (Rows != nullptr && Rows->GetParent() != SettingsPages)
		{
			// Through UVisual, where it is public (the box's own override is protected).
			static_cast<UVisual*>(Rows)->ReleaseSlateResources(true);
		}
	}
	if (SettingsPages != nullptr)
	{
		SettingsPages->ClearChildren();
	}
	SettingsRows = nullptr;
	ResetFocusLists();
}

void UAcSettingsWidget::RememberPageScroll()
{
	if (!Shell.bShowingSettings || !SettingsScroll)
	{
		return;
	}
	FSettingsPage* Page = SettingsPageCache.Find(Shell.ActiveCategory);
	if (!Page || SettingsRows != SettingsPageRows.FindRef(Shell.ActiveCategory))
	{
		return;
	}
	// The scroll box keeps the offset asked of it, which may be past a page that got shorter; it paints held to its end.
	Page->ScrollOffset = FMath::Clamp(SettingsScroll->GetScrollOffset(), 0.0f, SettingsScroll->GetScrollOffsetOfEnd());
}

void UAcSettingsWidget::RestorePageScroll()
{
	if (!SettingsScroll)
	{
		return;
	}
	const FSettingsPage* Page = SettingsPageCache.Find(Shell.ActiveCategory);
	// Kept on the UMG box too, so a scroll box whose Slate is built after this (a reopen) starts there as well.
	SettingsScroll->SetScrollOffset(Page ? Page->ScrollOffset : 0.0f);
}

void UAcSettingsWidget::ShowSettingsPage()
{
	if (SettingsPages == nullptr)
	{
		return;
	}
	ApplyCategorySelection();
	// A layout question belongs to the page it was asked on: a page switch answers it no, as the rebuild that went
	// with every switch did. The answer hands focus back to the asking button, on the page going away, so the shown
	// page's category takes it instead.
	if (DismissLayoutPrompts())
	{
		FocusActiveCategoryButton();
	}
	DismissBindingProfileName();
	if (Shell.ActiveCategory == TEXT("Gameplay") && IsGameplayPageStale())
	{
		ClearSettingsRows();
	}
	// #2511: the frame that shows a page builds no other page ahead.
	Prebuild.bPageShownThisFrame = true;
	if (!SettingsPageCache.Contains(Shell.ActiveCategory) || !SettingsPageRows.FindRef(Shell.ActiveCategory))
	{
		// Not built ahead yet (shown soon after the menu opened, or rebuilt): its widgets now.
		BuildPageWidgets(Shell.ActiveCategory);
	}
	FinishPageBuiltAhead(Shell.ActiveCategory);
	const FSettingsPage* Page = SettingsPageCache.Find(Shell.ActiveCategory);
	UVerticalBox* Rows = SettingsPageRows.FindRef(Shell.ActiveCategory);
	if (Rows == nullptr || Page == nullptr)
	{
		return;
	}
	if (Rows->GetParent() != SettingsPages)
	{
		// Into the tree, which builds what is left of its Slate (all of it for a page built just now, or kept over a
		// close; none of its rows' for one built ahead).
		SettingsPages->AddChild(Rows);
	}
	for (int32 Index = 0; Index < SettingsPages->GetChildrenCount(); ++Index)
	{
		if (UWidget* Other = SettingsPages->GetChildAt(Index))
		{
			Other->SetVisibility(Other == Rows ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		}
	}
	SettingsRows = Rows;
	if (SettingsTitle) { AcSettingsWidgetPrivate::RegisterHeadingText(SettingsTitle, Page->Title); }
	ResetFocusLists();
	for (const TWeakObjectPtr<UButton>& Button : Page->FocusButtons)
	{
		if (UButton* Shown = Button.Get()) { FocusButtons.Add(Shown); }
	}
	for (const TWeakObjectPtr<UWidget>& Control : Page->FocusControls)
	{
		if (UWidget* Shown = Control.Get()) { FocusControls.Add(Shown); }
	}
	// The frame may have changed width since the page last showed (a UI Scale change, a resize); the page's values
	// may have changed in the model.
	ApplyRowWrapWidths();
	RefreshFromModel();
}

void UAcSettingsWidget::ShowSystemRoot()
{
	// #9506: a pad is back on the entry it went in by.
	UAcUiButton* const Entry = !AcShellGamepad::IsLeading() || !(HasKeyboardFocus() || HasFocusedDescendants()) ? nullptr
		: Shell.bShowingCredits ? CreditsButton.Get() : Shell.bShowingSettings ? SettingsButton.Get() : nullptr;
	if (BindingCapture.bActive || BindingCapture.PendingConflictChord.IsValid())
	{
		CancelBindingCapture();
	}
	if (IsBrightnessCalibrationOpen())
	{
		BrightnessCalibration->Answer(false);
	}
	CancelThemePicker();
	RememberPageScroll();
	StopSearch();
	ShowLeaveQuestion(false);
	Shell.bShowingSettings = false;
	Shell.bDirectSettingsEntry = false;
	Shell.bShowingCredits = false;
	if (RootPanel) { RootPanel->SetVisibility(ESlateVisibility::Visible); }
	if (SettingsPanel) { SettingsPanel->SetVisibility(ESlateVisibility::Collapsed); }
	if (CreditsPanel) { CreditsPanel->SetVisibility(ESlateVisibility::Collapsed); }
	const UAcBridgeSubsystem* Bridge = GetWorld() != nullptr
		? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const bool bInWorld = Bridge != nullptr && Bridge->WasLastFrameInWorld();
	if (ReturnButton)
	{
		const FText Label = NSLOCTEXT("MattekarSettings", "ReturnCharacterSelect", "Return to Character Select");
		ReturnButton->SetLabel(Label);
		ReturnButton->SetAccessibleLabelWithoutTooltip(Label);
		ReturnButton->SetVisibility(bInWorld ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (EditHudButton)
	{
		// ADR 0046 P5-1: there is a HUD to edit only in the world.
		EditHudButton->SetVisibility(bInWorld ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (FeedbackButton)
	{
		// #7423: a report is written in the world, and only in a build with a feedback key.
		const UGameInstance* GameInstance = GetGameInstance();
		const UMattekarFeedbackSubsystem* Feedback = GameInstance ? GameInstance->GetSubsystem<UMattekarFeedbackSubsystem>() : nullptr;
		FText WhyNot;
		FeedbackButton->SetVisibility(Feedback && Feedback->CanOpenWindow(GetWorld(), WhyNot)
			? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	ApplyFrameSizeForMode();
	ResetStatusPresentation();
	if (UAcUiButton* const First = Entry ? Entry : ResumeButton.Get()) { First->SetKeyboardFocus(); }
	AnnounceAccessibility(NSLOCTEXT(
		"MattekarSettings", "SystemMenuAnnouncement", "System Menu"));
	if (!Shell.bUsesNativeLayout) { RefreshAuthoredPresentation(); }
}

void UAcSettingsWidget::FocusInitialControl()
{
	if (!Shell.bUsesNativeLayout)
	{
		FocusAuthoredPresentation();
		return;
	}
	if (bAsksBeforeLeaving)
	{
		LeaveApplyButton->SetKeyboardFocus();
		return;
	}
	if (Shell.bShowingSettings)
	{
		const FName SettingId = SettingsSubsystem != nullptr &&
			SettingsSubsystem->GetSettingsModel() != nullptr
				? SettingsSubsystem->GetSettingsModel()->GetSelectedSetting() : NAME_None;
		if (FocusDeepLinkedSetting(SettingId))
		{
			return;
		}
		FocusActiveCategoryButton();
		return;
	}
	if (Shell.bShowingCredits && CreditsBackButton != nullptr)
	{
		CreditsBackButton->SetKeyboardFocus();
		return;
	}
	if (ResumeButton != nullptr) { ResumeButton->SetKeyboardFocus(); }
}

void UAcSettingsWidget::ShowSettings(bool bDirectEntry, FName CategoryId)
{
	if (IsBrightnessCalibrationOpen())
	{
		BrightnessCalibration->Answer(false);
	}
	CancelThemePicker();
	// A deep link while a page shows leaves that page.
	RememberPageScroll();
	StopSearch();
	ShowLeaveQuestion(false);
	Shell.bShowingSettings = true;
	Shell.bShowingCredits = false;
	Shell.bDirectSettingsEntry = bDirectEntry;
	FollowGamepadSwitch();
	Shell.ActiveCategory = CategoryId.IsNone() ? FName(TEXT("Interface")) : CategoryId;
	if (RootPanel) { RootPanel->SetVisibility(ESlateVisibility::Collapsed); }
	if (SettingsPanel) { SettingsPanel->SetVisibility(ESlateVisibility::Visible); }
	if (CreditsPanel) { CreditsPanel->SetVisibility(ESlateVisibility::Collapsed); }
	// #2468: a first open sizes the card from the viewport, not a frame later from its painted room.
	SeedFrameRoom();
	ApplyFrameSizeForMode();
	ResetStatusPresentation();
	ShowSettingsPage();
	// #2591 (replacing #2425's top on every entry): the page shows where it was when it last went, kept over a menu
	// close (the top for a page not shown before, or not shown when the pages were rebuilt, or in a new world), before
	// the first paint.
	RestorePageScroll();
	if (!Shell.bUsesNativeLayout) { RefreshAuthoredPresentation(); }
	AnnounceAccessibility(FText::Format(
		NSLOCTEXT("MattekarSettings", "CategoryAnnouncement", "{0} settings"),
		CategoryDisplayName(Shell.ActiveCategory)));
	const FName SettingId = SettingsSubsystem != nullptr &&
		SettingsSubsystem->GetSettingsModel() != nullptr
			? SettingsSubsystem->GetSettingsModel()->GetSelectedSetting() : NAME_None;
	if (FocusDeepLinkedSetting(SettingId))
	{
		return;
	}
	FocusActiveCategoryButton();
}

UAcUiButton* UAcSettingsWidget::GetActiveCategoryButton() const
{
	return Shell.ActiveCategory == TEXT("Presentation") ? PresentationButton
		: Shell.ActiveCategory == TEXT("Graphics") ? GraphicsButton
		: Shell.ActiveCategory == TEXT("Controls") ? ControlsButton
		: Shell.ActiveCategory == TEXT("Gamepad") ? GamepadButton
		: Shell.ActiveCategory == TEXT("Accessibility") ? AccessibilityButton
		: Shell.ActiveCategory == TEXT("Audio") ? AudioButton
		: Shell.ActiveCategory == TEXT("Gameplay") ? GameplayButton : InterfaceButton;
}

void UAcSettingsWidget::FocusActiveCategoryButton()
{
	if (UAcUiButton* CategoryButton = GetActiveCategoryButton())
	{
		CategoryButton->SetKeyboardFocus();
	}
}

void UAcSettingsWidget::ApplyCategorySelection()
{
	// The open category draws on ACUI's red plate, held down: the grey plate held down is too close to its rest to
	// read as selected. A word button's toggle also draws held down on Classic's bar, so only a skin with window art
	// sets either: Classic and Mattekar keep the rail as it was. A pad's outline leaves the rail for the page, so with
	// one in hand the plate says whose page it is on every theme (#9506).
	const bool bHeldDown = AcUiSkinFrame::IsShown();
	const UAcUiButton* Active = (bHeldDown || bMarksCategory) && !IsSearching() ? GetActiveCategoryButton() : nullptr;
	for (UAcUiButton* Button : {InterfaceButton.Get(), PresentationButton.Get(), GraphicsButton.Get(),
		ControlsButton.Get(), GamepadButton.Get(), AccessibilityButton.Get(), AudioButton.Get(), GameplayButton.Get()})
	{
		if (Button)
		{
			const bool bSelected = Button == Active;
			const EAcUiButtonRole Role = bSelected ? EAcUiButtonRole::Primary : EAcUiButtonRole::Secondary;
			if (Button->GetRole() != Role)
			{
				Button->SetRole(Role);
			}
			Button->SetToggled(bSelected && bHeldDown);
		}
	}
}

bool UAcSettingsWidget::FocusDeepLinkedSetting(FName SettingId)
{
	UWidget* Target = nullptr;
	if (SettingId == TEXT("UiScale")) { Target = UiScaleSlider; }
	else if (SettingId == TEXT("RynthWindowSize") && RynthWindowSizeRow && RynthWindowSizeRow->IsVisible()) { Target = RynthWindowSizeSlider; }
	else if (SettingId == TEXT("ResetHudLayout")) { Target = ResetHudButton; }
	else if (SettingId == TEXT("DetectRecommendedGraphics")) { Target = DetectGraphicsButton; }
	else if (SettingId == TEXT("ResetBindingsModern")) { Target = ResetBindingsModernButton; }
	else if (SettingId == TEXT("ResetBindingsClassic")) { Target = ResetBindingsClassicButton; }
	else if (SettingId == TEXT("ImportKeymap")) { Target = ImportKeymapButton; }
	else if (SettingId == TEXT("CalibrateBrightness")) { Target = CalibrateBrightnessButton; }
	else if (SettingId == TEXT("UiStyle")) { Target = ChooseThemeButton; }
	else if (SettingId == TEXT("ReduceLightningFlashes")) { Target = ReduceFlashesCheckBox; }
	else if (SettingId == TEXT("ReduceEnvironmentalMotion")) { Target = ReduceEnvironmentalMotionCheckBox; }
	else if (SettingId == TEXT("accessibility.reduce_environmental_motion")) { Target = ReduceEnvironmentalMotionCheckBox; }
	else if (SettingId == TEXT("TextScale")) { Target = TextScaleSlider; }
	else if (SettingId == TEXT("HighContrastUi")) { Target = HighContrastCheckBox; }
	else if (SettingId == TEXT("Headphones3D")) { Target = Headphones3DCheckBox; }
	else if (SettingId == TEXT("NormalizeEffects")) { Target = NormalizeEffectsCheckBox; }
	else if (SettingId == TEXT("MonoDownmix")) { Target = MonoDownmixCheckBox; }
	else if (SettingId == TEXT("ReducedDynamics")) { Target = ReducedDynamicsCheckBox; }
	else if (SettingId == TEXT("HighlightUnclimbableSlopes")) { Target = HighlightSlopesCheckBox; }
	else if (SettingId == TEXT("HighlightImpassableWater")) { Target = HighlightWaterCheckBox; }
	else if (SettingId == TEXT("TerrainHighlightDistance")) { Target = TerrainHighlightDistanceSlider; }
	else if (SettingId == TEXT("TerrainHighlightOpacity")) { Target = TerrainHighlightOpacitySlider; }
	else if (SettingId == TEXT("MattekarEffectsVolume")) { Target = EffectsVolumeSlider; }
	else if (SettingId == TEXT("WorldVolume")) { Target = WorldVolumeSlider; }
	else if (SettingId == TEXT("AmbienceVolume")) { Target = AmbienceVolumeSlider; }
	else if (SettingId == TEXT("WeatherVolume")) { Target = WeatherVolumeSlider; }
	else if (SettingId == TEXT("InterfaceVolume")) { Target = InterfaceVolumeSlider; }
	else if (SettingId == TEXT("MusicVolume")) { Target = MusicVolumeSlider; }
	else if (SettingId == TEXT("FloatingCombatTextMisses")) { Target = FloatingCombatTextMissesCheckBox; }
	else if (SettingId == TEXT("FloatingCombatTextHideSelfEvades")) { Target = FloatingCombatTextHideSelfEvadesCheckBox; }
	else if (SettingId == TEXT("FloatingCombatTextHideNoDamageTaken")) { Target = FloatingCombatTextHideNoDamageTakenCheckBox; }
	else if (SettingId == TEXT("FloatingCombatTextHideSelfResists")) { Target = FloatingCombatTextHideSelfResistsCheckBox; }
	else if (SettingId == TEXT("FloatingCombatTextHideTargetEvades")) { Target = FloatingCombatTextHideTargetEvadesCheckBox; }
	else if (SettingId == TEXT("FloatingCombatTextHideNoDamageDealt")) { Target = FloatingCombatTextHideNoDamageDealtCheckBox; }
	else if (SettingId == TEXT("FloatingCombatTextHideTargetResists")) { Target = FloatingCombatTextHideTargetResistsCheckBox; }
	else if (SettingId == TEXT("NameplateHostiles")) { Target = NameplateHostilesCheckBox; }
	else if (SettingId == TEXT("NameplatePlayers")) { Target = NameplatePlayersCheckBox; }
	else if (SettingId == TEXT("NameplateNpcs")) { Target = NameplateNpcsCheckBox; }
	else if (SettingId == TEXT("NameplateDistance")) { Target = NameplateDistanceSlider; }
	else if (SettingId == TEXT("NameplateEffectIconSize")) { Target = NameplateEffectIconSizeSlider; }
	else if (SettingId == TEXT("LowHealthWarning")) { Target = LowHealthWarningCheckBox; }
	else if (SettingId == TEXT("ItemTooltipComparison")) { Target = ItemTooltipComparisonCheckBox; }
	else if (SettingId == TEXT("ExaminePreview")) { Target = ExaminePreviewCheckBox; }
	else if (SettingId == TEXT("ColorItemsByCantrip")) { Target = ColorItemsByCantripCheckBox; }
	else if (SettingId == TEXT("RecklessnessOnMissile")) { Target = RecklessnessOnMissileCheckBox; }
	else if (SettingId == TEXT("DungeonMapRevealAll")) { Target = DungeonMapRevealAllCheckBox; }
	else if (SettingId == TEXT("RotateCompassWithCharacter")) { Target = RotateCompassCheckBox; }
	else if (SettingId == TEXT("EnableFindTarget")) { Target = EnableFindTargetCheckBox; }
	// #8689: the ACUI-only rows take a link only while they show; else the page's fallback runs.
	else if (SettingId == TEXT("CompassImpassableTerrain"))
	{
		Target = CompassImpassableRow && CompassImpassableRow->IsVisible() ? CompassImpassableCheckBox.Get() : nullptr;
	}
	else if (SettingId == TEXT("CompassContourLines"))
	{
		Target = CompassContourRow && CompassContourRow->IsVisible() ? CompassContourCheckBox.Get() : nullptr;
	}
	else if (SettingId == TEXT("LetScreenTurnOff")) { Target = LetScreenTurnOffCheckBox; }
	else if (SettingId == TEXT("WindowDocking")) { Target = WindowDockingCheckBox; }
	else if (SettingId == TEXT("OpenInventoryWhenLooting")) { Target = OpenInventoryWhenLootingCheckBox; }
	else if (SettingId == TEXT("AllowModsProtectedItems")) { Target = AllowModsProtectedItemsCheckBox; }
	else if (SettingId == TEXT("LowHealthWarningThreshold")) { Target = LowHealthWarningThresholdSlider; }
	else if (SettingId == TEXT("AudioFidelity") || SettingId == TEXT("WorldTooltipAnchor") ||
		SettingId == TEXT("ExamineSpellDescriptions") || SettingId == TEXT("FloatingCombatText") ||
		SettingId == TEXT("NameplateVisibility") || SettingId == TEXT("NameplateEstimatedEffects") ||
		SettingId == TEXT("OriginalViewChatFontSize") || SettingId == TEXT("AcuiGround") ||
		SettingId == TEXT("SlopeHighlightColor") || SettingId == TEXT("WaterHighlightColor"))
	{
		// #8689: Background Color only while its row shows (ACUI is the theme); else the page's fallback runs.
		const bool bHiddenRow = SettingId == TEXT("AcuiGround") && (!AcuiGroundRow || !AcuiGroundRow->IsVisible());
		if (TObjectPtr<UAcUiStepper>* Choice = ChoiceSteppers.Find(SettingId);
			!bHiddenRow && Choice != nullptr && *Choice != nullptr)
		{
			Target = (*Choice)->GetIncreaseButton();
		}
	}
	else if (SettingId == TEXT("VSync")) { Target = VSyncCheckBox; }
	else if (SettingId == TEXT("SurfaceDetail")) { Target = SurfaceDetailCheckBox; }
	else if (SettingId == TEXT("Season"))
	{
		// The selected mode segment (ADR 0062 section 11), only while the rows are offered.
		Target = AcSeason::IsAvailable() && SeasonModeStrip ? SeasonModeStrip->GetTabButton(
			SeasonModeStrip->GetSelectedIndex()) : nullptr;
	}
	else if (SettingId == TEXT("AutoExposure")) { Target = AutoExposureCheckBox; }
	else if (SettingId == TEXT("DepthOfField")) { Target = DepthOfFieldCheckBox; }
	else if (SettingId == TEXT("Brightness")) { Target = BrightnessSlider; }
	else if (SettingId == TEXT("FrameRateLimit")) { Target = FrameRateSlider; }
	else if (SettingId == TEXT("BackgroundFrameRateLimit")) { Target = BackgroundFrameRateSlider; }
	else if (SettingId == TEXT("ResolutionScale")) { Target = ResolutionScaleSlider; }
	else if (SettingId == TEXT("LookHorizontal")) { Target = LookHorizontalSlider; }
	else if (SettingId == TEXT("LookVertical")) { Target = LookVerticalSlider; }
	else if (SettingId == TEXT("InvertVerticalLook")) { Target = InvertVerticalCheckBox; }
	else if (SettingId == TEXT("DefaultCameraDistance")) { Target = DefaultCameraDistanceSlider; }
	else if (SettingId == TEXT("GamepadLook")) { Target = GamepadLookSlider; }
	else if (SettingId == TEXT("GamepadInvertVertical")) { Target = GamepadInvertVerticalCheckBox; }
	else if (SettingId == TEXT("GamepadDeadZone")) { Target = GamepadDeadZoneSlider; }
	else if (SettingId == TEXT("GamepadVibration")) { Target = GamepadVibrationSlider; }
	else if (SettingId == TEXT("GamepadLockOn")) { Target = GamepadLockOnCheckBox; }
	else if (SettingId == TEXT("GamepadLightPushWalks")) { Target = GamepadLightPushWalksCheckBox; }
	else if (SettingId == TEXT("GamepadShowUse")) { Target = GamepadShowUseCheckBox; }
	else if (SettingId == TEXT("ResetGamepad")) { Target = ResetGamepadButton; }
	else if (TObjectPtr<UAcUiCheckBox>* Gameplay = GameplayCheckBoxes.Find(SettingId))
	{
		Target = Gameplay->Get();
	}
	else if (TObjectPtr<UAcUiCheckBox>* Modern = ModernBehaviourCheckBoxes.Find(SettingId))
	{
		Target = Modern->Get();
	}
	else if (TObjectPtr<UAcUiStepper>* Choice = ChoiceSteppers.Find(SettingId); Choice != nullptr && *Choice != nullptr)
	{
		Target = (*Choice)->GetDecreaseButton();
	}
	if (Target == nullptr)
	{
		const EAcInputBindingDevice Device = Shell.ActiveCategory == TEXT("Gamepad")
			? EAcInputBindingDevice::Gamepad : EAcInputBindingDevice::KeyboardMouse;
		for (UAcSettingsBindingButton* Button : BindingButtons)
		{
			if (Button != nullptr && Button->GetActionId() == SettingId &&
				Button->GetDevice() == Device &&
				Button->GetBindingSlot() == EAcInputBindingSlot::Primary)
			{
				Target = Button;
				break;
			}
		}
	}
	if (Target == nullptr)
	{
		return false;
	}
	Target->SetKeyboardFocus();
	if (SettingsScroll != nullptr)
	{
		SettingsScroll->ScrollWidgetIntoView(
			Target, false, EDescendantScrollDestination::Center);
	}
#if WITH_ACCESSIBILITY
	const FText FocusedAccessibleText = Target->TakeWidget()->GetAccessibleText();
	if (!FocusedAccessibleText.IsEmpty())
	{
		AnnounceAccessibility(FocusedAccessibleText);
	}
#endif
	return true;
}

bool UAcSettingsWidget::HandleShellEscape(bool bByPad)
{
	return StepBack(true, bByPad);
}

bool UAcSettingsWidget::StepBack(bool bFromSearch, bool bByPad)
{
	if (bAsksBeforeLeaving)
	{
		// Answered with neither, by B or by Escape (ADR 0046 section 7: a question goes before its window does):
		// Settings stays, the changes too.
		ShowLeaveQuestion(false);
		FocusActiveCategoryButton();
		return true;
	}
	if (BindingCapture.bActive || BindingCapture.PendingConflictChord.IsValid())
	{
		CancelBindingCapture(NSLOCTEXT(
			"MattekarSettings", "BindingChangeCancelled", "Binding change cancelled."));
		return true;
	}
	if (Shell.bShowingSettings && DismissBindingProfileName())
	{
		SaveBindingProfileAsButton->SetKeyboardFocus();
		return true;
	}
	// #2440: Escape on the brightness calibration is Cancel: back to the page, the draft as it was.
	if (IsBrightnessCalibrationOpen())
	{
		BrightnessCalibration->Answer(false);
		return true;
	}
	// #7636: Escape on the theme picker is Cancel: back to the page, the draft's theme as it was.
	if (CancelThemePicker())
	{
		return true;
	}
	// ADR 0046 section 7: a pending question (a layout profile action's) is answered no before the page goes.
	if (DismissLayoutPrompts())
	{
		return true;
	}
	// #9542: a search goes before Settings does, back to the page it began on. A pending display change hides the field,
	// and Escape is that question's.
	const bool bDisplayPending = SettingsSubsystem && SettingsSubsystem->IsDisplayConfirmationPending();
	if (bFromSearch && Shell.bShowingSettings && !bDisplayPending && SearchField && SearchField->ClearSearch())
	{
		FocusSearchField();
		return true;
	}
	// A page of the system menu, like Settings entered from it: Escape goes back to the menu.
	if (Shell.bShowingCredits)
	{
		ShowSystemRoot();
		return true;
	}
	if (Shell.bShowingSettings)
	{
		if (!bByPad || !AskBeforeLeaving())
		{
			LeaveSettings();
		}
		return true;
	}
	if (SettingsSubsystem)
	{
		SettingsSubsystem->CloseSystemMenu();
		return true;
	}
	return false;
}

void UAcSettingsWidget::LeaveSettings()
{
	if (SettingsSubsystem) { SettingsSubsystem->CancelDraft(); }
	// Only the subsystem can close the menu; without one (the preview world, #2327)
	// Escape steps back to the menu root instead.
	if (Shell.bDirectSettingsEntry && SettingsSubsystem)
	{
		SettingsSubsystem->CloseSystemMenu();
	}
	else
	{
		ShowSystemRoot();
	}
}
