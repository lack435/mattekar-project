#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBrightnessCalibrationLayer.h"
#include "AcSettingsBindingButton.h"
#include "AcSettingsPageBox.h"
#include "AcSettingsSearch.h"
#include "AcSettingsWidget.h"
#include "AcUiWindowManager.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/Slider.h"
#include "Components/ScrollBox.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiTextField.h"
#include "Components/VerticalBox.h"
#include "Input/Events.h"
#include "Layout/Geometry.h"
#include "Math/Box2D.h"

/** The System Menu's internals as its tests reach them (the shell, its pages, its pointer blocker). */
struct FAcSettingsWidgetTestAccess
{
	/** An input source's runtime values, as an apply gives them, or a preview (the preview world has no input). */
	static void ApplyInputValues(UMattekarSettingsSubsystem& Settings, UAcBridgeInput* Input, bool bPreview)
	{
		TGuardValue<bool> ApplyingPreview(Settings.bApplyingPreview, bPreview);
		Settings.ApplyInputRuntimeValues(Input);
	}

	/** The committed values a bridge's domains take, as an apply in that world gives them. */
	static void ApplyBridgeValues(UAcBridgeSubsystem& Bridge)
	{
		UMattekarSettingsSubsystem::ApplyBridgeRuntimeValues(Bridge, UMattekarPlayerSettings::Get()->GetSeasonSetting());
	}

	/** #10102: a startup hardware check that recommends Tier for Model's settings. */
	static void FinishStartupCheck(UMattekarSettingsSubsystem& Settings, UAcSettingsModel& Model, int32 Tier)
	{
		Settings.SettingsModel = &Model;
		Settings.ApplyStartupBenchmark(Tier);
	}

	/** UUserWidget initializes a native widget only for a player; the preview world has none. */
	static void Initialize(UAcSettingsWidget& Shell) { Shell.NativeOnInitialized(); }

	/** #2259: the button the pointer blocker leaves open, instead of the bridge's menu bar. */
	static void SetPointerPassThrough(UAcSettingsWidget& Shell, const UWidget* Button)
	{
		Shell.PointerPassThroughOverride = Button;
	}

	/** ADR 0046 P5-4: the layout rows act on this window manager (the preview world has no bridge). */
	static void SetLayoutWindowManager(UAcSettingsWidget& Shell, UAcUiWindowManager* WindowManager)
	{
		Shell.LayoutWindowManagerOverride = WindowManager;
	}

	/** #8052: the account names Copy Layout From shows, by account token, instead of the lobby's saved accounts. */
	static void SetLayoutAccountNames(UAcSettingsWidget& Shell, const TMap<FString, FString>& Names)
	{
		Shell.LayoutAccountNamesOverride = Names;
		Shell.RefreshLayoutProfileRows(true);
	}

	/** #2440: a key as the shell's preview sees it first (the calibration's keys, Escape). */
	static bool PreviewKey(UAcSettingsWidget& Shell, const FKey& Key,
		const FModifierKeysState& Modifiers = FModifierKeysState())
	{
		const FKeyEvent Event(Key, Modifiers, 0, false, 0, 0);
		return Shell.NativeOnPreviewKeyDown(FGeometry(), Event).IsEventHandled();
	}

	/** #2440: the calibration Calibrate Brightness opens over the frame. */
	static UAcBrightnessCalibrationLayer* BrightnessCalibration(const UAcSettingsWidget& Shell)
	{
		return Shell.BrightnessCalibration;
	}

	/** The layout rows' refresh, as a tick runs it. */
	static void RefreshLayoutRows(UAcSettingsWidget& Shell) { Shell.RefreshLayoutProfileRows(false); }

	/** What the last layout action (or refusal) said. */
	static FText LastLayoutResult(const UAcSettingsWidget& Shell) { return Shell.LayoutProfile.LastResult; }

	/** #2333: the page's rows, a category switch as its rail button makes it, and the UI Scale slider. */
	static UVerticalBox* Rows(const UAcSettingsWidget& Shell) { return Shell.SettingsRows; }
	static void SetCategory(UAcSettingsWidget& Shell, FName CategoryId) { Shell.SetCategory(CategoryId); }
	/** #2509: every kept page's rows box under the scroll box, and the rebuild a text scale change makes. */
	static UVerticalBox* Pages(const UAcSettingsWidget& Shell) { return Shell.SettingsPages; }
	static void RebuildRows(UAcSettingsWidget& Shell) { Shell.RebuildSettingsRows(); }
	static void RefreshFromModel(UAcSettingsWidget& Shell) { Shell.RefreshFromModel(); }
	/** What NativeTick does about ac.Seasons.Available: the open page follows a change. */
	static void FollowSeasonAvailability(UAcSettingsWidget& Shell) { Shell.FollowSeasonAvailability(); }
	/** What NativeTick does about Rynth availability: the open page follows a change. */
	static void FollowRynthAvailability(UAcSettingsWidget& Shell) { Shell.FollowRynthAvailability(); }
	/** #9506: the pad on the page, and what NativeTick does for it. */
	static FAcSettingsPadPane& PadPane(const UAcSettingsWidget& Shell) { return *Shell.PadPane; }
	static IAcGamepadShell& PadShell(const UAcSettingsWidget& Shell) { return *Shell.PadShell; }
	static void TickPad(UAcSettingsWidget& Shell) { Shell.TickPad(); }
	static const TArray<TWeakObjectPtr<UWidget>>& StepButtons(const UAcSettingsWidget& Shell) { return Shell.StepButtons; }
	/** #9506: what NativeTick does about ac.Gamepad. */
	static void FollowGamepadSwitch(UAcSettingsWidget& Shell) { Shell.FollowGamepadSwitch(); }
	/** #2511: how many pages' widgets are built, and a built page's rows box (null when it is not built). */
	static int32 PagesBuilt(const UAcSettingsWidget& Shell) { return Shell.SettingsPageCache.Num(); }
	static UVerticalBox* PageRows(const UAcSettingsWidget& Shell, FName Category)
	{
		return Shell.SettingsPageRows.FindRef(Category);
	}
	/** #9542: the search field takes Text as typed. */
	static void Search(UAcSettingsWidget& Shell, const FString& Text)
	{
		Shell.SearchField->SetText(FText::FromString(Text));
		Shell.SearchField->OnTextChanged.Broadcast(Shell.SearchField->GetText());
	}
	static bool IsSearching(const UAcSettingsWidget& Shell) { return Shell.IsSearching(); }
	static UAcUiTextField& SearchField(const UAcSettingsWidget& Shell) { return *Shell.SearchField; }
	static UAcUiStateBlock* SearchState(const UAcSettingsWidget& Shell) { return Shell.SearchState; }
	static FAcSettingsSearchIndex& SearchIndex(const UAcSettingsWidget& Shell) { return *Shell.SearchIndex; }
	static const TArray<FAcSettingsTextMarks>& Marks(const UAcSettingsWidget& Shell) { return Shell.SettingsPages->GetMarks(); }
	/** A display change waits for its answer, with no change made to this machine's display. */
	static void SetDisplayConfirmationPending(UMattekarSettingsSubsystem& Settings, bool bPending)
	{
		Settings.bDisplayConfirmationPending = bPending;
	}
	static bool IsShowingSettings(const UAcSettingsWidget& Shell) { return Shell.Shell.bShowingSettings; }
	static UScrollBox& Scroll(const UAcSettingsWidget& Shell) { return *Shell.SettingsScroll; }
	/** Every row on screen or scrolled off it, by name in order, during a search or on a page. */
	static TArray<FString> ShownRows(const UAcSettingsWidget& Shell)
	{
		TArray<FString> Names;
		for (UWidget* Page : Shell.SettingsPages->GetShownChildren())
		{
			const UAcSettingsPageBox* Rows = Page->GetVisibility() == ESlateVisibility::Collapsed ? nullptr : Cast<UAcSettingsPageBox>(Page);
			for (const UWidget* Row : Rows ? Rows->GetShownChildren() : TArray<UWidget*>())
			{
				if (Row->GetVisibility() != ESlateVisibility::Collapsed)
				{
					Names.Add(Row->GetName());
				}
			}
		}
		return Names;
	}
	static USlider* UiScaleSlider(const UAcSettingsWidget& Shell) { return Shell.UiScaleSlider; }
	static UWidget* RynthWindowSizeRow(const UAcSettingsWidget& Shell) { return Shell.RynthWindowSizeRow; }
	static USlider* RynthWindowSizeSlider(const UAcSettingsWidget& Shell) { return Shell.RynthWindowSizeSlider; }

	/** The model a settings subsystem drafts into (null: its draft and preview calls do nothing). */
	static void SetSubsystemModel(UMattekarSettingsSubsystem& Subsystem, UAcSettingsModel* Model)
	{
		Subsystem.SettingsModel = Model;
	}

	/** #3381: the menu the subsystem holds open and the world it was opened in (null: none open). */
	static void SetOpenShell(UMattekarSettingsSubsystem& Subsystem, UAcSettingsWidget* Shell, UWorld* World)
	{
		Subsystem.SettingsWidget = Shell;
		Subsystem.ShellWorld = World;
	}
	/** #3381: a world's shell flags as any writer leaves them, then the per-tick reconcile. */
	static void SetShellInputBlocked(UMattekarSettingsSubsystem& Subsystem, UWorld* World, bool bBlocked)
	{
		Subsystem.SetShellInputBlockedForWorld(World, bBlocked);
	}
	static void ReconcileShellInput(UMattekarSettingsSubsystem& Subsystem, UWorld* World)
	{
		Subsystem.ReconcileShellInputOwnership(World);
	}

	/** #2974: the page OpenSettings would show for a deep link (None: a general open), or None when it refuses it. */
	static FName ResolveOpenCategory(const UMattekarSettingsSubsystem& Subsystem, FName CategoryId, FName SettingId)
	{
		return Subsystem.ValidateDeepLink(CategoryId, SettingId) ? CategoryId : NAME_None;
	}

	/** #2637: the settings subsystem's binding store takes edits (a writable account scope; nothing is saved). */
	static void SetBindingsWritable(UMattekarSettingsSubsystem& Subsystem)
	{
		Subsystem.InputBindingStore.Scope.Token = TEXT("v1-0000000000002637");
		Subsystem.InputBindingStore.Scope.bWritable = true;
	}

	/** #2637: a binding capture is waiting for its control. */
	static bool IsCapturingBinding(const UAcSettingsWidget& Shell) { return Shell.BindingCapture.bActive; }
	/** What every binding button of Controls shows, in row order. */
	static TArray<FString> BindingLabels(const UAcSettingsWidget& Shell)
	{
		TArray<FString> Labels;
		for (const UAcSettingsBindingButton* Button : Shell.BindingButtons)
		{
			Labels.Add(Button != nullptr ? Button->GetLabel().ToString() : FString());
		}
		return Labels;
	}

	/** #2637: a mouse press as the shell's preview sees it first, at a screen position. */
	static bool PreviewPress(UAcSettingsWidget& Shell, const FKey& Button, const FVector2D& ScreenPosition)
	{
		const FPointerEvent Event(0u, ScreenPosition, ScreenPosition, TSet<FKey>{Button}, Button, 0.0f,
			FModifierKeysState());
		return Shell.NativeOnPreviewMouseButtonDown(FGeometry(), Event).IsEventHandled();
	}

	/** Cut (or close) the blocker's hole from the last painted geometry, as a tick does. */
	static void UpdatePointerPassThrough(UAcSettingsWidget& Shell) { Shell.UpdatePointerPassThrough(); }

	/** The screen rects of the blocker's pieces that take presses now. */
	static TArray<FBox2D> BlockerRects(const UAcSettingsWidget& Shell)
	{
		TArray<FBox2D> Rects;
		for (const TObjectPtr<UBorder>& Piece : Shell.PointerBlockerPieces)
		{
			if (Piece && Piece->GetVisibility() == ESlateVisibility::Visible)
			{
				const FGeometry& Geometry = Piece->GetCachedGeometry();
				const FVector2D Position(Geometry.GetAbsolutePosition());
				Rects.Add(FBox2D(Position, Position + FVector2D(Geometry.GetAbsoluteSize())));
			}
		}
		return Rects;
	}

	/** The model a settings subsystem drafts in, without the game instance's startup load. */
	static void SetSettingsModel(UMattekarSettingsSubsystem& Settings, UAcSettingsModel* Model)
	{
		Settings.SettingsModel = Model;
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
