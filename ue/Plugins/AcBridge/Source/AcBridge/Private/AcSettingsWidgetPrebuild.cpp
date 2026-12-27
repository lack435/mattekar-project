#include "AcSettingsWidget.h"

#include "AcAudioDomain.h"
#include "AcSettingsPageBox.h"
#include "AcSettingsSearch.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiSlider.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "HAL/PlatformTime.h"

// #2511: a Settings page's widgets and Slate are built ahead of its first show while the System Menu is open, a
// little each frame, so entering Settings or showing a page for the first time builds almost nothing. A page shown
// before its turn is finished in the frame it shows, as every page was before.

/**
 * The order pages are built ahead: Interface first (Settings opens on it), then the costliest to build in the frame
 * it shows (Controls, Graphics), so a page shown before its turn costs the least it can.
 */
static const TCHAR* const PagePrebuildOrder[] = {TEXT("Interface"), TEXT("Controls"), TEXT("Graphics"),
	TEXT("Gamepad"), TEXT("Presentation"), TEXT("Audio"), TEXT("Accessibility"), TEXT("Gameplay")};

/**
 * The wall time a frame may spend building pages ahead. A page's widgets are built in one step (one page's at most a
 * frame), which may pass it; its Slate is built a row at a time within it.
 */
static constexpr double PagePrebuildBudgetSeconds = 0.002;

/** Frames the menu shows before pages are built ahead, so its opening frame pays for nothing more. */
static constexpr int32 PagePrebuildWaitTicks = 2;

/** Binding rows added per step while a page is built ahead (each is four kit buttons at most). */
static constexpr int32 BindingRowsPerStep = 3;

/**
 * The interface sounds of every control under First, as the panel's walk binds the shell's (a page built ahead is
 * not in the tree, so that walk would not reach it).
 */
static void BindPageInterfaceAudio(UWidget& First)
{
	UWidgetTree::ForWidgetAndChildren(&First, [](UWidget* Widget)
	{
		if (Widget == nullptr)
		{
			return;
		}
		UAcAudioDomain::BindInterfaceControlInWorld(*Widget);
		AcUiKitChrome::ForEachKitControlDeep(*Widget, [](UWidget& Control)
		{
			UAcAudioDomain::BindInterfaceControlInWorld(Control);
		});
	});
}

void UAcSettingsWidget::BuildPageWidgets(FName Category)
{
	// The build fills the shown page's rows pointer, focus lists and title as it goes: they are put back after, and
	// ShowSettingsPage sets them from the page's cache when it shows.
	UVerticalBox* const ShownRows = SettingsRows;
	const TArray<TObjectPtr<UButton>> ShownFocusButtons = FocusButtons;
	const TArray<TObjectPtr<UWidget>> ShownFocusControls = FocusControls;
	const FText ShownTitle = SettingsTitle != nullptr ? SettingsTitle->GetText() : FText::GetEmpty();

	// Built out of the tree (each row added to a box in it would build its Slate there), hidden until it shows.
	SettingsRows = WidgetTree->ConstructWidget<UAcSettingsPageBox>(UAcSettingsPageBox::StaticClass(),
		*FString::Printf(TEXT("SettingsRows%s"), *Category.ToString()));
	SettingsRows->SetVisibility(ESlateVisibility::Collapsed);
	SearchIndex->bStale = true;
	ResetFocusLists();
	const int32 ShellFocusButtons = FocusButtons.Num();

	if (Category == TEXT("Presentation"))
	{
		RebuildPresentationRows();
	}
	else if (Category == TEXT("Graphics"))
	{
		RebuildGraphicsRows();
	}
	else if (Category == TEXT("Controls"))
	{
		RebuildControlsRows();
	}
	else if (Category == TEXT("Gamepad"))
	{
		RebuildGamepadRows();
	}
	else if (Category == TEXT("Interface"))
	{
		RebuildInterfaceRows();
	}
	else if (Category == TEXT("Accessibility"))
	{
		RebuildAccessibilityRows();
	}
	else if (Category == TEXT("Audio"))
	{
		RebuildAudioRows();
	}
	else
	{
		RebuildGameplayRows();
	}

	if (ReduceFlashesCheckBox) { ReduceFlashesCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleReduceFlashesChanged); }
	if (FloatingCombatTextMissesCheckBox) { FloatingCombatTextMissesCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleFloatingCombatTextMissesChanged); }
	if (ReduceEnvironmentalMotionCheckBox) { ReduceEnvironmentalMotionCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleReduceEnvironmentalMotionChanged); }
	if (HighContrastCheckBox) { HighContrastCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleHighContrastChanged); }
	if (Headphones3DCheckBox) { Headphones3DCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleHeadphones3DChanged); }
	if (NormalizeEffectsCheckBox) { NormalizeEffectsCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNormalizeEffectsChanged); }
	if (MonoDownmixCheckBox) { MonoDownmixCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleMonoDownmixChanged); }
	if (ReducedDynamicsCheckBox) { ReducedDynamicsCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleReducedDynamicsChanged); }
	if (HighlightSlopesCheckBox) { HighlightSlopesCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleHighlightSlopesChanged); }
	if (HighlightWaterCheckBox) { HighlightWaterCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleHighlightWaterChanged); }
	if (TerrainHighlightDistanceSlider)
	{
		TerrainHighlightDistanceSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleTerrainHighlightDistanceChanged);
	}
	if (VSyncCheckBox) { VSyncCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleVSyncChanged); }
	if (SurfaceDetailCheckBox) { SurfaceDetailCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleSurfaceDetailChanged); }
	if (AutoExposureCheckBox) { AutoExposureCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleAutoExposureChanged); }
	if (DepthOfFieldCheckBox) { DepthOfFieldCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleDepthOfFieldChanged); }
	if (BrightnessSlider) { BrightnessSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleBrightnessChanged); }
	if (UiScaleSlider) { UiScaleSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleUiScaleChanged); }
	if (TextScaleSlider) { TextScaleSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleTextScaleChanged); }
	// Only these two reflow the row they live on, so only these two defer their preview.
	for (USlider* Reflowing : {UiScaleSlider.Get(), TextScaleSlider.Get()})
	{
		if (Reflowing == nullptr) { continue; }
		Reflowing->OnMouseCaptureBegin.AddUniqueDynamic(
			this, &UAcSettingsWidget::HandleScaleDragBegin);
		Reflowing->OnMouseCaptureEnd.AddUniqueDynamic(
			this, &UAcSettingsWidget::HandleScaleDragEnd);
	}
	if (EffectsVolumeSlider) { EffectsVolumeSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleEffectsVolumeChanged); }
	if (WorldVolumeSlider) { WorldVolumeSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleWorldVolumeChanged); }
	if (AmbienceVolumeSlider) { AmbienceVolumeSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleAmbienceVolumeChanged); }
	if (WeatherVolumeSlider) { WeatherVolumeSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleWeatherVolumeChanged); }
	if (InterfaceVolumeSlider) { InterfaceVolumeSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleInterfaceVolumeChanged); }
	if (MusicVolumeSlider) { MusicVolumeSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleMusicVolumeChanged); }
	if (FrameRateSlider)
	{
		FrameRateSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleFrameRateChanged);
		FrameRateSlider->OnMouseCaptureBegin.AddUniqueDynamic(this, &UAcSettingsWidget::HandleFrameRateMouseCaptureBegin);
		FrameRateSlider->OnMouseCaptureEnd.AddUniqueDynamic(this, &UAcSettingsWidget::HandleFrameRateMouseCaptureEnd);
	}
	if (BackgroundFrameRateSlider) { BackgroundFrameRateSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleBackgroundFrameRateChanged); }
	if (ResolutionScaleSlider) { ResolutionScaleSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleResolutionScaleChanged); }
	if (LookHorizontalSlider) { LookHorizontalSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLookHorizontalChanged); }
	if (LookVerticalSlider) { LookVerticalSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleLookVerticalChanged); }
	if (InvertVerticalCheckBox) { InvertVerticalCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleInvertVerticalChanged); }


	SettingsPageRows.Add(Category, SettingsRows);
	FSettingsPage& Page = SettingsPageCache.Add(Category);
	Page.Title = SettingsTitle != nullptr ? SettingsTitle->GetText() : FText::GetEmpty();
	for (int32 Index = ShellFocusButtons; Index < FocusButtons.Num(); ++Index)
	{
		Page.FocusButtons.Add(FocusButtons[Index].Get());
	}
	for (const TObjectPtr<UWidget>& Control : FocusControls)
	{
		Page.FocusControls.Add(Control.Get());
	}
	BindPageInterfaceAudio(*SettingsRows);

	SettingsRows = ShownRows;
	FocusButtons = ShownFocusButtons;
	FocusControls = ShownFocusControls;
	if (SettingsTitle != nullptr && !SettingsTitle->GetText().IdenticalTo(ShownTitle))
	{
		SettingsTitle->SetText(ShownTitle);
	}
}

bool UAcSettingsWidget::AddBindingRowsAhead(FName Category, int32 MaxRows)
{
	UVerticalBox* PageRows = SettingsPageRows.FindRef(Category);
	FSettingsPage* Page = SettingsPageCache.Find(Category);
	if (PageRows == nullptr || Page == nullptr)
	{
		Prebuild.BindingRows.Remove(Category);
		return true;
	}
	UVerticalBox* const ShownRows = SettingsRows;
	const TArray<TObjectPtr<UButton>> ShownFocusButtons = FocusButtons;
	const TArray<TObjectPtr<UWidget>> ShownFocusControls = FocusControls;
	SettingsRows = PageRows;
	FocusButtons.Reset();
	FocusControls.Reset();
	const int32 FirstNewRow = PageRows->GetChildrenCount();
	const bool bDone = AddBindingRows(Category, MaxRows);
	// The rows' controls follow the page's in its focus order, as they would built in one go.
	for (const TObjectPtr<UButton>& Button : FocusButtons)
	{
		Page->FocusButtons.Add(Button.Get());
	}
	for (const TObjectPtr<UWidget>& Control : FocusControls)
	{
		Page->FocusControls.Add(Control.Get());
	}
	for (int32 Index = FirstNewRow; Index < PageRows->GetChildrenCount(); ++Index)
	{
		if (UWidget* Row = PageRows->GetChildAt(Index))
		{
			BindPageInterfaceAudio(*Row);
		}
	}
	SettingsRows = ShownRows;
	FocusButtons = ShownFocusButtons;
	FocusControls = ShownFocusControls;
	return bDone;
}

void UAcSettingsWidget::FinishPageBuiltAhead(FName Category)
{
	if (HasBindingRowsLeft(Category))
	{
		AddBindingRowsAhead(Category, MAX_int32);
	}
}

void UAcSettingsWidget::ResetPagePrebuild()
{
	Prebuild.TicksToWait = PagePrebuildWaitTicks;
	Prebuild.bPageShownThisFrame = false;
}

void UAcSettingsWidget::TickPagePrebuild()
{
	if (!Shell.bUsesNativeLayout || SettingsPages == nullptr || WidgetTree == nullptr)
	{
		return;
	}
	if (Prebuild.TicksToWait > 0)
	{
		--Prebuild.TicksToWait;
		return;
	}
	if (Prebuild.bPageShownThisFrame)
	{
		// A page was shown in this frame already (its click comes before the tick): nothing more in it.
		Prebuild.bPageShownThisFrame = false;
		return;
	}
	const double Start = FPlatformTime::Seconds();
	const auto IsBudgetSpent = [Start]() { return FPlatformTime::Seconds() - Start >= PagePrebuildBudgetSeconds; };
	// A page's widgets are built only as a tick's first work, so a tick costs one such build or its budget.
	bool bWorked = false;
	for (const TCHAR* Name : PagePrebuildOrder)
	{
		const FName Category(Name);
		if (Category == TEXT("Gamepad") && !bHasGamepadPage)
		{
			continue;
		}
		if (!SettingsPageCache.Contains(Category))
		{
			if (bWorked)
			{
				return;
			}
			TGuardValue<bool> BuildingAhead(Prebuild.bBuildingAhead, true);
			BuildPageWidgets(Category);
			bWorked = true;
		}
		while (HasBindingRowsLeft(Category))
		{
			if (IsBudgetSpent())
			{
				return;
			}
			AddBindingRowsAhead(Category, BindingRowsPerStep);
			bWorked = true;
		}
		UVerticalBox* Rows = SettingsPageRows.FindRef(Category);
		FSettingsPage* Page = SettingsPageCache.Find(Category);
		if (Rows == nullptr || Page == nullptr || Rows->GetParent() == SettingsPages)
		{
			// Shown, or built ahead already.
			continue;
		}
		// Its Slate a row at a time: each row's widgets keep what TakeWidget builds, and the page's box takes it
		// when it joins the tree.
		for (; Page->WarmedRows < Rows->GetChildrenCount(); ++Page->WarmedRows)
		{
			if (IsBudgetSpent())
			{
				return;
			}
			if (UWidget* Row = Rows->GetChildAt(Page->WarmedRows))
			{
				Row->TakeWidget();
			}
			bWorked = true;
		}
		// Into the tree, collapsed: what is left to build is the box's own Slate. A page kept over a close may have
		// been the one shown then, still visible: collapsed here, or it would stack under the page shown now.
		Rows->SetVisibility(ESlateVisibility::Collapsed);
		SettingsPages->AddChild(Rows);
		bWorked = true;
	}
}
