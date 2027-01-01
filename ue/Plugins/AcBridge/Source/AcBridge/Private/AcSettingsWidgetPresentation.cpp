#include "AcSettingsWidget.h"
#include "AcTooltipWidget.h"

#include "AcSettingsPageBox.h"
#include "AcSettingsSearch.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcGraphicsQualityCopy.h"
#include "AcLegacyViewDomain.h"
#include "AcPlayerOptionCatalog.h"
#include "AcServerFeatures.h"
#include "AcUiTheme.h"
#include "AcUiThemePickerLayer.h"
#include "AcSettingsModel.h"
#include "AcTextStyle.h"
#include "AcUpscalerPolicy.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelWidget.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Framework/Application/SlateApplication.h"
#include "MattekarGameUserSettings.h"
#include "MattekarModernBehaviours.h"
#include "MattekarPlayerSettings.h"

using AcTextStyle::EAcTextRole;
#include "MattekarSettingsSubsystem.h"

using AcSettingsWidgetPrivate::AddHeadingRow;
using AcSettingsWidgetPrivate::AddSectionHeading;
using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;
using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
using AcSettingsWidgetPrivate::OnOffText;
using AcSettingsWidgetPrivate::ValueWithChanged;
using AcSettingsWidgetPrivate::PercentText;
using AcSettingsWidgetPrivate::QualityText;
using AcSettingsWidgetPrivate::BindingDeviceText;
using AcSettingsWidgetPrivate::BindingSlotText;

/** Brightness as the stops it adds, signed ("+0.25"); 0.00 is neutral. */
static FText BrightnessText(float Value)
{
	FNumberFormattingOptions Format;
	Format.MinimumFractionalDigits = 2;
	Format.MaximumFractionalDigits = 2;
	Format.SetAlwaysSign(!FMath::IsNearlyZero(Value));
	return FText::AsNumber(FMath::IsNearlyZero(Value) ? 0.0f : Value, &Format);
}

/**
 * #2333: NewObject given a name a live widget of the same class holds rebuilds that widget in place, behind
 * the Slate widget it already shows. So every outgoing row widget, nested ones too, takes a unique name before
 * the rows go: the rebuilt rows keep their stable names (ac_ui and the tests find them by name) and never land
 * on a widget Slate may still show or hold.
 */
static void RetireWidget(UWidgetTree& Tree, UWidget& Widget)
{
	const FName Retired = MakeUniqueObjectName(&Tree, Widget.GetClass(), FName(TEXT("RetiredSettingsRow")));
	Widget.Rename(*Retired.ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
}

static void RetireRowWidgets(UWidgetTree& Tree, const UPanelWidget& Rows)
{
	TArray<UWidget*> Outgoing;
	for (int32 Index = 0; Index < Rows.GetChildrenCount(); ++Index)
	{
		if (UWidget* Row = Rows.GetChildAt(Index))
		{
			Outgoing.Add(Row);
			UWidgetTree::GetChildWidgets(Row, Outgoing);
		}
	}
	for (UWidget* Widget : Outgoing)
	{
		RetireWidget(Tree, *Widget);
	}
}

void UAcSettingsWidget::ResetFocusLists()
{
	FocusControls.Reset();
	FocusButtons = {ResumeButton, SettingsButton, SystemGamepadButton, EditHudButton, FeedbackButton, ReturnButton, QuitButton,
		RetryQuitButton, ResumeAfterQuitButton, ExitAnywayButton,
		InterfaceButton, PresentationButton, GraphicsButton, ControlsButton, GamepadButton,
		AccessibilityButton, AudioButton, GameplayButton,
		DefaultsButton, CancelButton, ApplyButton, KeepDisplayButton, RevertDisplayButton,
		ReplaceBindingButton, ClearBindingButton, CancelBindingConflictButton};
}

void UAcSettingsWidget::ClearSettingsRows()
{
	if (SettingsPages == nullptr)
	{
		return;
	}
	// #2509: every kept page, shown, collapsed or kept over a close (out of the tree), and its box: a rebuilt page's
	// box takes the same name.
	if (WidgetTree)
	{
		for (const TPair<FName, TObjectPtr<UVerticalBox>>& Kept : SettingsPageRows)
		{
			if (UVerticalBox* Page = Kept.Value.Get())
			{
				RetireRowWidgets(*WidgetTree, *Page);
				RetireWidget(*WidgetTree, *Page);
			}
		}
	}
	SettingsPages->ClearChildren();
	SettingsRows = nullptr;
	SearchIndex->Notes.Reset();
	SearchIndex->Pages.Reset();
	SearchIndex->Found = FAcSettingsFound();
	SettingsPages->SetMarks({}, FLinearColor::Transparent);
	SearchCategoryHeadings.Reset();
	SearchIndex->bStale = true;
	SettingsPageRows.Reset();
	SettingsPageCache.Reset();
	Prebuild.BindingRows.Reset();
	CopyColumns.Reset();
	ResetFocusLists();
	ChoiceSteppers.Reset();
	GameplayCheckBoxes.Reset();
	ToggleChangedMarks.Reset();
	ReduceFlashesCheckBox = nullptr;
	FloatingCombatTextMissesCheckBox = nullptr;
	ClearNameplateRowWidgets();
	ClearFloatingCombatTextFilterRowWidgets();
	ClearLowHealthWarningRowWidgets();
	ClearTerrainHighlightLookRowWidgets();
	ClearDefaultCameraDistanceRowWidgets();
	ClearGamepadRowWidgets();
	ClearItemTooltipComparisonRowWidgets();
	ClearModernBehaviourRowWidgets();
	ClearDungeonMapRevealAllRowWidgets();
	LetScreenTurnOffCheckBox = nullptr;
	ClearWindowDockingRowWidgets();
	ClearOpenInventoryWhenLootingRowWidgets();
	ClearAllowModsProtectedItemsRowWidgets();
	VideoMemoryValue = nullptr;
	ReduceEnvironmentalMotionCheckBox = nullptr;
	HighContrastCheckBox = nullptr;
	Headphones3DCheckBox = nullptr;
	NormalizeEffectsCheckBox = nullptr;
	MonoDownmixCheckBox = nullptr;
	ReducedDynamicsCheckBox = nullptr;
	HighlightSlopesCheckBox = nullptr;
	HighlightWaterCheckBox = nullptr;
	TerrainHighlightDistanceSlider = nullptr;
	TerrainHighlightDistanceValue = nullptr;
	VSyncCheckBox = nullptr;
	SurfaceDetailCheckBox = nullptr;
	ClearSeasonRowWidgets();
	AutoExposureCheckBox = nullptr;
	DepthOfFieldCheckBox = nullptr;
	BrightnessSlider = nullptr;
	UiScaleSlider = nullptr;
	ClearRynthWindowSizeRowWidgets();
	TextScaleSlider = nullptr;
	EffectsVolumeSlider = nullptr;
	WorldVolumeSlider = nullptr;
	AmbienceVolumeSlider = nullptr;
	WeatherVolumeSlider = nullptr;
	InterfaceVolumeSlider = nullptr;
	MusicVolumeSlider = nullptr;
	FrameRateSlider = nullptr;
	bFrameRateMouseCaptured = false;
	BackgroundFrameRateSlider = nullptr;
	ResolutionScaleSlider = nullptr;
	LookHorizontalSlider = nullptr;
	LookVerticalSlider = nullptr;
	InvertVerticalCheckBox = nullptr;
	OriginalViewCapabilityValue = nullptr;
	BindingButtons.Reset();
	Presentation.RefreshedBindingsModel = nullptr;
	BindingLayerNotes.Reset();
	ResetHudButton = nullptr;
	DetectGraphicsButton = nullptr;
	ClearBindingPresetControls();
	CalibrateBrightnessButton = nullptr;
	ChooseThemeButton = nullptr;
	ThemeValue = nullptr;
	AcuiGroundRow = nullptr;
	EditHudRowButton = nullptr;
	RevertLayoutButton = nullptr;
	SaveDefaultLayoutButton = nullptr;
	CopyLayoutButton = nullptr;
	CopyLayoutSource = nullptr;
	ResetHudPrompt = nullptr;
	RevertLayoutPrompt = nullptr;
	SaveDefaultLayoutPrompt = nullptr;
	CopyLayoutPrompt = nullptr;
	SpellBarModePrompt = nullptr;
	LayoutProfileNote = nullptr;
	LayoutProfile.bRefreshed = false;
}

void UAcSettingsWidget::RebuildSettingsRows()
{
	if (SettingsPages == nullptr)
	{
		return;
	}
	if (IsSearching())
	{
		RebuildSearchedRows();
		return;
	}
	// #2591: the kept pages' offsets go with them, but the shown page keeps its place in the shared scroll box (a key
	// rebound deep in Controls, a text scale change), and that place is what it keeps when it next goes.
	ClearSettingsRows();
	// #2425: a page builds when it shows, never behind the menu's root.
	if (Shell.bShowingSettings)
	{
		ShowSettingsPage();
	}
}

void UAcSettingsWidget::RebuildPresentationRows()
{
	SettingsTitle->SetText(NSLOCTEXT(
		"MattekarSettings", "PresentationTitle", "Presentation"));
	AddVertical(SettingsRows, MakeChoiceRow(
		TEXT("PresentationProfile"), TEXT("presentation.profile"),
		NSLOCTEXT("MattekarSettings", "PresentationProfile", "Presentation Profile"),
		NSLOCTEXT("MattekarSettings", "PresentationProfileDescription",
			"Sets every rendition family together. Individual overrides report Custom.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "PresentationProfileSearchWords", "remastered original retail restored graphics look"));
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("PresentationFallbackNotice"),
		NSLOCTEXT("MattekarSettings", "PresentationFallbackNotice",
			"Your requested choices are retained. Unavailable content may use a safe fallback."),
		true), FMargin(0.0f, 2.0f, 0.0f, 12.0f));
	AddSeasonRows();
	AddHeadingRow(WidgetTree, SettingsRows, AcTextStyle::MakeText(
		WidgetTree, TEXT("PresentationAdvancedTitle"),
		NSLOCTEXT("MattekarSettings", "PresentationAdvancedTitle",
			"Advanced Family Overrides"),
		EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Settings),
		FMargin(0.0f, 8.0f, 0.0f, 4.0f));
	struct FRenditionRow
	{
		const TCHAR* Name;
		const TCHAR* Id;
		FText Label;
		FText Description;
	};
	const FRenditionRow Rows[] = {
		{TEXT("PresentationWorldArt"), TEXT("presentation.world_art"),
			NSLOCTEXT("MattekarSettings", "WorldArtRendition", "World Art"),
			NSLOCTEXT("MattekarSettings", "WorldArtRenditionDescription", "Terrain, structures, and world props.")},
		{TEXT("PresentationCharacters"), TEXT("presentation.characters"),
			NSLOCTEXT("MattekarSettings", "CharacterRendition", "Characters"),
			NSLOCTEXT("MattekarSettings", "CharacterRenditionDescription", "Player, creature, and NPC appearance.")},
		{TEXT("PresentationAnimation"), TEXT("presentation.animation"),
			NSLOCTEXT("MattekarSettings", "AnimationRendition", "Animation"),
			NSLOCTEXT("MattekarSettings", "AnimationRenditionDescription", "Character and world motion sets.")},
		{TEXT("PresentationEffects"), TEXT("presentation.effects"),
			NSLOCTEXT("MattekarSettings", "EffectsRendition", "Effects"),
			NSLOCTEXT("MattekarSettings", "EffectsRenditionDescription", "Spells, combat, particles, and decals.")},
		{TEXT("PresentationInterfaceArt"), TEXT("presentation.interface_art"),
			NSLOCTEXT("MattekarSettings", "InterfaceArtRendition", "Interface Art"),
			NSLOCTEXT("MattekarSettings", "InterfaceArtRenditionDescription", "Icons, panels, and authored interface art.")},
		{TEXT("PresentationAudioSources"), TEXT("presentation.audio_sources"),
			NSLOCTEXT("MattekarSettings", "AudioSourcesRendition", "Audio Sources"),
			NSLOCTEXT("MattekarSettings", "AudioSourcesRenditionDescription", "Requested source content, independent of audio mix.")},
		{TEXT("PresentationEnvironment"), TEXT("presentation.environment"),
			NSLOCTEXT("MattekarSettings", "EnvironmentRendition", "Environment"),
			NSLOCTEXT("MattekarSettings", "EnvironmentRenditionDescription", "Lighting, sky, weather, and ambient presentation.")},
		{TEXT("PresentationWater"), TEXT("presentation.water"),
			NSLOCTEXT("MattekarSettings", "WaterRendition", "Water"),
			NSLOCTEXT("MattekarSettings", "WaterRenditionDescription", "Water materials and surface presentation.")}};
	for (const FRenditionRow& Row : Rows)
	{
		AddVertical(SettingsRows, MakeChoiceRow(
			FName(Row.Name), FName(Row.Id), Row.Label, Row.Description),
			FMargin(0.0f, 5.0f));
	}
}

void UAcSettingsWidget::RebuildGraphicsRows()
{
	SettingsTitle->SetText(NSLOCTEXT("MattekarSettings", "GraphicsTitle", "Graphics"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("DisplayMode"), TEXT("DisplayMode"),
		NSLOCTEXT("MattekarSettings", "DisplayMode", "Display Mode"),
		NSLOCTEXT("MattekarSettings", "DisplayModeDescription", "Windowed, borderless, or fullscreen. Apply requires confirmation.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "DisplayModeSearchWords", "full screen window mode second monitor"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("Resolution"), TEXT("Resolution"),
		NSLOCTEXT("MattekarSettings", "Resolution", "Resolution"),
		AcSettingsWidgetPrivate::ResolutionDescription(false)),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "ResolutionSearchWords", "screen size monitor 4K 1440p 1080p"));
	const int32 FirstVSyncRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeToggleRow(TEXT("VSync"),
		NSLOCTEXT("MattekarSettings", "VSync", "VSync"),
		NSLOCTEXT("MattekarSettings", "VSyncDescription", "Synchronizes presentation to the display refresh."),
		VSyncCheckBox), FMargin(0.0f, 6.0f));
	// Only while Frame Generation holds the box off: why (SetToggleDisabledReason).
	VSyncValue = MakeBody(WidgetTree, TEXT("VSyncValue"), FText::GetEmpty());
	VSyncValue->SetVisibility(ESlateVisibility::Collapsed);
	AddVertical(SettingsRows, VSyncValue);
	JoinSearchRows(FirstVSyncRow, NSLOCTEXT("MattekarSettings", "VSync", "VSync"),
		NSLOCTEXT("MattekarSettings", "VSyncSearchWords", "vertical sync tearing"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("FrameRateLimit"),
		NSLOCTEXT("MattekarSettings", "FrameRateLimit", "Frame Rate Limit"),
		NSLOCTEXT("MattekarSettings", "FrameRateLimitDescription", "Match your display's refresh rate (far left), 10 to 240 frames per second, or Unlimited (far right)."),
		FrameRateSlider, FrameRateValue, 0.0f, FrameRateSliderUnlimited, 1.0f, SettingsFrameRateValueColumnWidth), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "FrameRateLimitSearchWords", "fps framerate cap max refresh hz performance stutter tearing"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("BackgroundFrameRateLimit"),
		NSLOCTEXT("MattekarSettings", "BackgroundFrameRateLimit", "Background Frame Rate Limit"),
		NSLOCTEXT("MattekarSettings", "BackgroundFrameRateLimitDescription", "While another window is active: off, or 10 to 240 frames per second."),
		BackgroundFrameRateSlider, BackgroundFrameRateValue, 0.0f, MattekarFrameRate::Max, 1.0f), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "BackgroundFrameRateLimitSearchWords", "fps framerate cap alt tab minimized"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("UnfocusedMode"), TEXT("UnfocusedMode"),
		NSLOCTEXT("MattekarSettings", "UnfocusedMode", "When Unfocused"),
		NSLOCTEXT("MattekarSettings", "UnfocusedModeDescription",
			"Full keeps normal rendering. Reduced caps frame rate to 15 FPS. Status Only pauses 3D rendering to free VRAM while keeping gameplay and Decal running.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "UnfocusedModeSearchWords", "background alt tab minimized multibox second monitor"));
	AddLetScreenTurnOffRow();
	AddVertical(SettingsRows, MakeSliderRow(TEXT("ResolutionScale"),
		NSLOCTEXT("MattekarSettings", "ResolutionScale", "Resolution Scale"),
		NSLOCTEXT("MattekarSettings", "ResolutionScaleDescription", "Internal renderer resolution from 25 to 100 percent."),
		ResolutionScaleSlider, ResolutionScaleValue, 25.0f, 100.0f, 1.0f),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "ResolutionScaleSearchWords", "render scale screen percentage fps performance blurry"));
	AddUpscalerRows();
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("OverallQuality"), TEXT("OverallQuality"),
		NSLOCTEXT("MattekarSettings", "OverallQuality", "Overall Quality"),
		NSLOCTEXT("MattekarSettings", "OverallQualityDescription", "Sets every owned quality group; individual changes report Custom.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "OverallQualitySearchWords", "graphics preset performance fps stutter lag slow low medium high ultra"));
	DetectGraphicsButton = MakeActionButton(TEXT("DetectRecommendedGraphics"),
		NSLOCTEXT("MattekarSettings", "DetectRecommendedGraphics", "Detect Recommended Settings"),
		false, false);
	const FText DetectDescription = NSLOCTEXT("MattekarSettings",
		"DetectRecommendedGraphicsDescription",
		"Measures this PC for a few seconds and sets Overall Quality to the tier it can run.");
	SetSettingsAccessibleText(DetectGraphicsButton, FText::Format(NSLOCTEXT(
		"MattekarSettings", "DetectRecommendedGraphicsAccessible", "Detect Recommended Settings. {0}"),
		DetectDescription));
	const int32 FirstDetectRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("DetectRecommendedGraphicsDescription"),
		DetectDescription, true));
	DetectGraphicsButton->OnClicked.AddUniqueDynamic(
		this, &UAcSettingsWidget::HandleDetectRecommendedGraphics);
	AddVertical(SettingsRows, DetectGraphicsButton, FMargin(0.0f, 6.0f));
	JoinSearchRows(FirstDetectRow, DetectGraphicsButton->GetLabel(),
		NSLOCTEXT("MattekarSettings", "DetectGraphicsSearchWords", "automatic auto benchmark best optimize performance fps stutter lag slow"));
	// After Detect, so its description stays with its button and the meter reads as the result of the rows above.
	AddVideoMemoryRow();
	AddEnvironmentQualityRows();
	AddVertical(SettingsRows, MakeToggleRow(TEXT("AutoExposure"),
		NSLOCTEXT("MattekarSettings", "AutoExposure", "Auto Exposure"),
		NSLOCTEXT("MattekarSettings", "AutoExposureDescription",
			"Gradually adjusts brightness as you move between light and dark areas."),
		AutoExposureCheckBox), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "AutoExposureSearchWords", "eye adaptation"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("DepthOfField"),
		NSLOCTEXT("MattekarSettings", "DepthOfField", "Depth of Field"),
		NSLOCTEXT("MattekarSettings", "DepthOfFieldDescription",
			"Softens the far distance behind your character, and the background in cinematic views."),
		DepthOfFieldCheckBox), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "DepthOfFieldSearchWords", "dof blur blurry bokeh"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("Brightness"),
		NSLOCTEXT("MattekarSettings", "Brightness", "Brightness"),
		NSLOCTEXT("MattekarSettings", "BrightnessDescription",
			"Brightens or darkens the whole world for your display, outdoors, in buildings and in dungeons alike. 0.00 is the default."),
		BrightnessSlider, BrightnessValue, FMattekarLocalSettingsValues::MinBrightnessEV,
		FMattekarLocalSettingsValues::MaxBrightnessEV, 0.05f), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "BrightnessSearchWords", "gamma dark light exposure"));
	// #2440: the first-run calibration again, on demand, over this frame (at character select and in the world).
	const FText CalibrateLabel = NSLOCTEXT("MattekarSettings", "CalibrateBrightness", "Calibrate Brightness");
	const FText CalibrateDescription = NSLOCTEXT("MattekarSettings", "CalibrateBrightnessDescription",
		"Set Brightness by eye against the calibration symbols, as on your first visit. Apply to keep it.");
	CalibrateBrightnessButton = MakeActionButton(TEXT("CalibrateBrightness"), CalibrateLabel, false, false);
	SetSettingsAccessibleText(CalibrateBrightnessButton, FText::Format(NSLOCTEXT(
		"MattekarSettings", "CalibrateBrightnessAccessible", "{0}. {1}"), CalibrateLabel, CalibrateDescription));
	const int32 FirstCalibrateRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("CalibrateBrightnessDescription"), CalibrateDescription, true));
	CalibrateBrightnessButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCalibrateBrightness);
	AddVertical(SettingsRows, CalibrateBrightnessButton, FMargin(0.0f, 6.0f));
	JoinSearchRows(FirstCalibrateRow, CalibrateLabel,
		NSLOCTEXT("MattekarSettings", "CalibrateBrightnessSearchWords", "gamma dark light"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("NightMode"), TEXT("NightMode"),
		NSLOCTEXT("MattekarSettings", "NightMode", "Night"),
		NSLOCTEXT("MattekarSettings", "NightModeDescription",
			"Moody keeps nights dark and moonlit. Bright keeps the world easy to see at night.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "NightModeSearchWords", "dark brightness"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("DungeonMode"), TEXT("DungeonMode"),
		NSLOCTEXT("MattekarSettings", "DungeonMode", "Dungeons"),
		NSLOCTEXT("MattekarSettings", "DungeonModeDescription",
			"Moody keeps dungeons dark and atmospheric. Bright makes dungeons easier to see without changing the outdoors.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "DungeonModeSearchWords", "dark brightness"));
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("AdvancedQualityTitle"),
		NSLOCTEXT("MattekarSettings", "AdvancedQualityTitle", "Advanced Quality"));
	for (const AcGraphicsQualityCopy::FRow& Quality : AcGraphicsQualityCopy::Rows())
	{
		AddVertical(SettingsRows, MakeChoiceRow(
			Quality.Id, Quality.Id, Quality.Label, Quality.Description, Quality.Tooltip), FMargin(0.0f, 5.0f));
		AddSearchWords(Quality.SearchWords);
	}
}

void UAcSettingsWidget::RebuildControlsRows()
{
	SettingsTitle->SetText(NSLOCTEXT("MattekarSettings", "ControlsTitle", "Controls"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("LookHorizontal"),
		NSLOCTEXT("MattekarSettings", "HorizontalLook", "Horizontal Look Sensitivity"),
		NSLOCTEXT("MattekarSettings", "HorizontalLookDescription", "Machine-local horizontal camera multiplier."),
		LookHorizontalSlider, LookHorizontalValue, 0.10f, 3.00f, 0.01f),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "LookHorizontalSearchWords", "mouse camera speed turn"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("LookVertical"),
		NSLOCTEXT("MattekarSettings", "VerticalLook", "Vertical Look Sensitivity"),
		NSLOCTEXT("MattekarSettings", "VerticalLookDescription", "Machine-local vertical camera multiplier."),
		LookVerticalSlider, LookVerticalValue, 0.10f, 3.00f, 0.01f),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "LookVerticalSearchWords", "mouse camera speed"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("InvertVerticalLook"),
		NSLOCTEXT("MattekarSettings", "InvertVertical", "Invert Vertical Look"),
		NSLOCTEXT("MattekarSettings", "InvertVerticalDescription", "Reverses vertical camera motion on this machine."),
		InvertVerticalCheckBox), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "InvertVerticalSearchWords", "mouse inverted reverse Y axis"));
	AddDefaultCameraDistanceRows();
	AddHeadingRow(WidgetTree, SettingsRows, AcTextStyle::MakeText(WidgetTree,
		TEXT("BindingsHeading"),
		NSLOCTEXT("MattekarSettings", "BindingsTitle", "Action Bindings"),
		EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Settings),
		FMargin(0.0f, 14.0f, 0.0f, 3.0f));
	// Where bindings are stored, and whether the bridge has produced a client frame
	// yet, are engineering facts. They are observable on the mirror status
	// (settingsBindingScope, legacyViewCapability) and in the log; the player only
	// needs to know when a control will not respond, which the disabled buttons and
	// the one line below already say. Without a settings subsystem there is no binding
	// store at all, which reads the same as a non-writable scope (#2327).
	bAccountBindingsWritable = SettingsSubsystem &&
		SettingsSubsystem->GetAccountBindingScope().bWritable;
	if (!bAccountBindingsWritable)
	{
		AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("BindingScope"),
			NSLOCTEXT("MattekarSettings", "BindingsReadOnly",
				"Bindings cannot be changed on this machine."), true),
			FMargin(0.0f, 0.0f, 0.0f, 4.0f));
		AddSearchSectionNote(*SettingsRows->GetChildAt(SettingsRows->GetChildrenCount() - 1));
	}
	// #3699 / #3700: the binding presets and the retail keymap import (AcSettingsWidgetKeymapImport.cpp).
	AddBindingPresetRows();
	// Kept, but only while it carries a verdict. The pending/measuring states are
	// bridge warm-up progress, which belongs in the log and on the mirror status.
	OriginalViewCapabilityValue = MakeBody(WidgetTree,
		TEXT("OriginalViewCapability"), FText::GetEmpty(), true);
	AddVertical(SettingsRows, OriginalViewCapabilityValue,
		FMargin(0.0f, 4.0f, 0.0f, 4.0f));
	AddVertical(SettingsRows, MakeBindingHeader(false), FMargin(0.0f, 0.0f, 0.0f, 4.0f));

	// #2511: the binding rows last, which a page built ahead of its show adds a few at a time (AddBindingRows).
	Prebuild.BindingRows.Add(TEXT("Controls"));
	if (!Prebuild.bBuildingAhead)
	{
		AddBindingRows(TEXT("Controls"), MAX_int32);
	}
}

void UAcSettingsWidget::RebuildInterfaceRows()
{
	SettingsTitle->SetText(NSLOCTEXT("MattekarSettings", "InterfaceTitle", "Interface"));
	// #2534 (review 28): the rows in sections under plain headings, as Graphics' ADVANCED QUALITY.
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("InterfaceGeneralHeading"),
		NSLOCTEXT("MattekarSettings", "InterfaceGeneralHeading", "General"));
	// #7636: the interface theme, chosen in the theme picker (AcSettingsWidgetThemePicker.cpp).
	AddThemeRows();
	AddVertical(SettingsRows, MakeSliderRow(TEXT("UiScale"),
		NSLOCTEXT("MattekarSettings", "UiScale", "UI Scale"),
		NSLOCTEXT("MattekarSettings", "UiScaleDescription", "Scales every Mattekar interface surface."), UiScaleSlider,
		UiScaleValue, FMattekarLocalSettingsValues::MinUiScale, FMattekarLocalSettingsValues::MaxUiScale, 0.05f),
		FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "UiScaleSearchWords", "size big bigger large larger small smaller tiny interface HUD zoom"));
	AddRynthWindowSizeRow();
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("OriginalViewChatFontSize"), TEXT("OriginalViewChatFontSize"),
		NSLOCTEXT("MattekarSettings", "OriginalViewChatFontSize", "Original View Chat Font Size"),
		NSLOCTEXT("MattekarSettings", "OriginalViewChatFontSizeDescription", "Sets the text size in Original View chat logs.")),
		FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "ChatFontSizeSearchWords", "big bigger large larger small smaller"));
	// ADR 0046 P5-1 (#2304, the user's Q3(a)): no "Lock HUD Layout" row. The HUD is locked except in Edit HUD
	// mode (the menu bar, the System Menu, Ctrl+H); its old interface.hud_layout_locked value is kept but ignored.
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("WorldTooltipAnchor"), TEXT("WorldTooltipAnchor"),
		NSLOCTEXT("MattekarSettings", "WorldTooltipAnchor", "World Tooltip"),
		NSLOCTEXT("MattekarSettings", "WorldTooltipAnchorDescription",
			"Names what is under the pointer. Bottom Right shows it above the menu bar; At Cursor shows it beside the pointer.")),
		FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "WorldTooltipSearchWords", "hover mouseover"));
	// Off by default (too much for a new player): the item tooltip's "Compared with" section.
	AddItemTooltipComparisonRow();
	AddExamineSpellDescriptionsRow();
	// ADR 0058: dungeon maps reveal as you explore unless this is on.
	AddDungeonMapRevealAllRow();
	AddRotateCompassRow();
	AddCompassTerrainRows();
	AddEnableFindTargetRow();
	// Off by default: contextual windows move freely; on, they dock to the Inventory (ADR 0046 P3).
	AddWindowDockingRow();
	// #8672: on by default, opening a corpse or chest opens the Inventory beside the loot window.
	AddOpenInventoryWhenLootingRow();
	// #10610: off by default, UI mods cannot drop or give items the player marked Protected.
	AddAllowModsProtectedItemsRow();
	// #2400: the screen-edge warning under a chosen share of health.
	AddLowHealthWarningRows();
	// #2340: who gets a nameplate, when it shows and how far.
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("NameplatesHeading"),
		NSLOCTEXT("MattekarSettings", "NameplatesHeading", "Nameplates"));
	AddNameplateRows();
	// #2341 S2: which floating combat numbers show, and whether misses do.
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("CombatTextHeading"),
		NSLOCTEXT("MattekarSettings", "CombatTextHeading", "Combat Text"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("FloatingCombatText"), TEXT("FloatingCombatText"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatText", "Floating Combat Text"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextDescription",
			"Damage numbers over your target (outgoing) and over you (incoming, never in first person). Heals follow the same choice.")),
		FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "FloatingCombatTextSearchWords", "fct sct scrolling damage numbers"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("FloatingCombatTextMisses"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextMisses", "Show Misses"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextMissesDescription",
			"Shows Evaded and Resisted over you and your target when an attack misses."),
		FloatingCombatTextMissesCheckBox), FMargin(0.0f, 8.0f));
	// #2409: hide your evades, the hits on you for nothing and your resists; #7374: the same over your target.
	AddFloatingCombatTextFilterRows();
	// ADR 0046 P5-4: Edit HUD, Reset HUD Layout and the other layout profile actions (AcSettingsWidgetLayoutProfile.cpp).
	AddLayoutProfileRows();
	// #2345: features still being tried, last and off by default.
	AddExperimentalRows();
}

void UAcSettingsWidget::RebuildAccessibilityRows()
{
	SettingsTitle->SetText(NSLOCTEXT("MattekarSettings", "AccessibilityTitle", "Accessibility"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("ReduceLightningFlashes"),
		NSLOCTEXT("MattekarSettings", "ReduceLightning", "Reduce Lightning Flashes"),
		NSLOCTEXT("MattekarSettings", "ReduceLightningDescription", "Shortens and dims Mattekar lightning flashes."),
		ReduceFlashesCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "ReduceFlashesSearchWords", "photosensitive epilepsy storm"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("ReduceEnvironmentalMotion"),
		NSLOCTEXT("MattekarSettings", "ReduceEnvironmentalMotion",
			"Reduce Environmental Motion"),
		NSLOCTEXT("MattekarSettings", "ReduceEnvironmentalMotionDescription",
			"Reduces looping environmental movement without changing rendition choices."),
		ReduceEnvironmentalMotionCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "ReduceMotionSearchWords", "motion sickness wind sway"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("TextScale"),
		NSLOCTEXT("MattekarSettings", "TextScale", "Text Scale"),
		NSLOCTEXT("MattekarSettings", "TextScaleDescription", "Scales Mattekar text while preserving responsive layout."),
		TextScaleSlider, TextScaleValue, 0.75f, 1.50f, 0.05f), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "TextScaleSearchWords", "font size big bigger large larger small smaller tiny read"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("CursorSize"), TEXT("CursorSize"),
		NSLOCTEXT("MattekarSettings", "CursorSize", "Cursor Size"),
		NSLOCTEXT("MattekarSettings", "CursorSizeDescription",
			"Scales Mattekar cursors to 100, 125, 150, or 200 percent. Original View keeps the client's native size.")),
		FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "CursorSizeSearchWords", "mouse pointer big bigger large larger"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("HighContrastUi"),
		NSLOCTEXT("MattekarSettings", "HighContrast", "High-Contrast UI"),
		NSLOCTEXT("MattekarSettings", "HighContrastDescription", "Uses brighter text, focus, and framing contrast."),
		HighContrastCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "HighContrastSearchWords", "colorblind color blind low vision readable"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("MonoDownmix"),
		NSLOCTEXT("MattekarSettings", "MonoDownmix", "Mono Audio"),
		NSLOCTEXT("MattekarSettings", "MonoDownmixDescription",
			"Folds every Mattekar audio bus to mono while preserving output on all speakers."),
		MonoDownmixCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "MonoAudioSearchWords", "sound hearing stereo"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("ReducedDynamics"),
		NSLOCTEXT("MattekarSettings", "ReducedDynamics", "Reduced Audio Dynamics"),
		NSLOCTEXT("MattekarSettings", "ReducedDynamicsDescription",
			"Narrows the level difference between quiet cues and loud peaks on every bus."),
		ReducedDynamicsCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "ReducedDynamicsSearchWords", "sound compression night mode loudness"));
	// #8413: terrain highlights (UAcTerrainHighlightDomain); the Toggle Terrain Highlights key hides and shows them.
	AddVertical(SettingsRows, MakeToggleRow(TEXT("HighlightUnclimbableSlopes"),
		NSLOCTEXT("MattekarSettings", "HighlightSlopes", "Highlight Unclimbable Slopes"),
		NSLOCTEXT("MattekarSettings", "HighlightSlopesDescription",
			"Tints ground too steep to climb, in both views."),
		HighlightSlopesCheckBox), FMargin(0.0f, 8.0f));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("HighlightImpassableWater"),
		NSLOCTEXT("MattekarSettings", "HighlightWater", "Highlight Impassable Water"),
		NSLOCTEXT("MattekarSettings", "HighlightWaterDescription",
			"Tints open water too deep to cross, in both views."),
		HighlightWaterCheckBox), FMargin(0.0f, 8.0f));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("TerrainHighlightDistance"),
		NSLOCTEXT("MattekarSettings", "TerrainHighlightDistance", "Terrain Highlight Distance"),
		NSLOCTEXT("MattekarSettings", "TerrainHighlightDistanceDescription",
			"Sets how far from your character slope and water highlights reach."),
		TerrainHighlightDistanceSlider, TerrainHighlightDistanceValue,
		UMattekarPlayerSettings::MinTerrainHighlightDistance, UMattekarPlayerSettings::MaxTerrainHighlightDistance,
		UMattekarPlayerSettings::TerrainHighlightDistanceStep), FMargin(0.0f, 8.0f));
	AddTerrainHighlightLookRows();
}

void UAcSettingsWidget::RebuildAudioRows()
{
	SettingsTitle->SetText(NSLOCTEXT("MattekarSettings", "AudioTitle", "Audio"));
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("OriginalViewAudioNotice"),
		NSLOCTEXT("MattekarSettings", "OriginalViewAudioNotice",
			"Original View plays the original game's sounds. Only Master Volume applies there."),
		true), FMargin(0.0f, 4.0f, 0.0f, 12.0f));
	// #2534: the volumes, then how the mix is played. #2811: Master scales every bus below it.
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("AudioVolumeHeading"),
		NSLOCTEXT("MattekarSettings", "AudioVolumeHeading", "Volume"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("EffectsVolume"),
		NSLOCTEXT("MattekarSettings", "MasterVolume", "Master Volume"),
		NSLOCTEXT("MattekarSettings", "MasterVolumeDescription", "All game sound, music included."),
		EffectsVolumeSlider, EffectsVolumeValue, 0.0f, 1.0f, 0.01f), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "MasterVolumeSearchWords", "sound mute silence loud quiet"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("WorldVolume"),
		NSLOCTEXT("MattekarSettings", "WorldVolume", "World Volume"),
		NSLOCTEXT("MattekarSettings", "WorldVolumeDescription", "Creatures, combat, and objects."),
		WorldVolumeSlider, WorldVolumeValue, 0.0f, 1.0f, 0.01f), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "WorldVolumeSearchWords", "sound effects sfx monsters"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("AmbienceVolume"),
		NSLOCTEXT("MattekarSettings", "AmbienceVolume", "Ambience Volume"),
		NSLOCTEXT("MattekarSettings", "AmbienceVolumeDescription", "Background sounds of the world."),
		AmbienceVolumeSlider, AmbienceVolumeValue, 0.0f, 1.0f, 0.01f), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "AmbienceVolumeSearchWords", "sound ambient"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("WeatherVolume"),
		NSLOCTEXT("MattekarSettings", "WeatherVolume", "Weather Volume"),
		NSLOCTEXT("MattekarSettings", "WeatherVolumeDescription", "Rain, wind, and thunder."),
		WeatherVolumeSlider, WeatherVolumeValue, 0.0f, 1.0f, 0.01f), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "WeatherVolumeSearchWords", "sound storm"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("InterfaceVolume"),
		NSLOCTEXT("MattekarSettings", "InterfaceVolume", "Interface Volume"),
		NSLOCTEXT("MattekarSettings", "InterfaceVolumeDescription", "Menu and window sounds."),
		InterfaceVolumeSlider, InterfaceVolumeValue, 0.0f, 1.0f, 0.01f), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "InterfaceVolumeSearchWords", "sound UI click"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("MusicVolume"),
		NSLOCTEXT("MattekarSettings", "MusicVolume", "Music Volume"),
		NSLOCTEXT("MattekarSettings", "MusicVolumeDescription", "The adaptive score."),
		MusicVolumeSlider, MusicVolumeValue, 0.0f, 1.0f, 0.01f), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "MusicVolumeSearchWords", "sound soundtrack song mute"));
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("AudioPlaybackHeading"),
		NSLOCTEXT("MattekarSettings", "AudioPlaybackHeading", "Playback"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("AudioFidelity"), TEXT("AudioFidelity"),
		NSLOCTEXT("MattekarSettings", "AudioFidelity", "Audio Fidelity"),
		NSLOCTEXT("MattekarSettings", "AudioFidelityDescription",
			"Modern places sounds in the 3D world. Faithful recreates the original game's mix.")),
		FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "AudioFidelitySearchWords", "sound quality spatial surround"));
	const int32 FirstHeadphonesRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeToggleRow(TEXT("Headphones3D"),
		NSLOCTEXT("MattekarSettings", "Headphones3D", "Headphones (3D Audio)"),
		NSLOCTEXT("MattekarSettings", "Headphones3DDescription",
			"3D sound for headphones, including behind and above you. Modern only; leave off for speakers."),
		Headphones3DCheckBox), FMargin(0.0f, 8.0f));
	// Only while Faithful holds the box off: why (SetToggleDisabledReason).
	Headphones3DValue = MakeBody(WidgetTree, TEXT("Headphones3DValue"), FText::GetEmpty());
	Headphones3DValue->SetVisibility(ESlateVisibility::Collapsed);
	AddVertical(SettingsRows, Headphones3DValue);
	JoinSearchRows(FirstHeadphonesRow, NSLOCTEXT("MattekarSettings", "Headphones3D", "Headphones (3D Audio)"),
		NSLOCTEXT("MattekarSettings", "Headphones3DSearchWords", "sound headset hrtf binaural spatial surround earphones"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("NormalizeEffects"),
		NSLOCTEXT("MattekarSettings", "NormalizeEffects", "Even Out Loud Sounds"),
		NSLOCTEXT("MattekarSettings", "NormalizeEffectsDescription",
			"Turns down the original game's loudest sound effects so they sit with the rest. Original View keeps them as they were."),
		NormalizeEffectsCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "NormalizeEffectsSearchWords", "normalize volume loudness"));
}

void UAcSettingsWidget::RebuildGameplayRows()
{
	SettingsTitle->SetText(NSLOCTEXT("MattekarSettings", "GameplayTitle", "Gameplay"));
	UAcSettingsModel* Model = SettingsSubsystem != nullptr
		? SettingsSubsystem->GetSettingsModel() : nullptr;
	const bool bAvailable = Model != nullptr && Model->IsGameplayAvailable();
	if (!bAvailable)
	{
		UTextBlock* Unavailable = MakeBody(WidgetTree, TEXT("GameplayUnavailable"),
			NSLOCTEXT("MattekarSettings", "GameplayUnavailable", "Your character's own options show here once you are in the world."));
		AddVertical(SettingsRows, Unavailable, FMargin(0.0f, 16.0f));
	}
	// #2534: section by section, a heading over each the page shows a row of. The catalog keeps its own order,
	// which is Apply's submission order, so the grouping is the page's alone.
	const EAcPlayerOptionSection Sections[] = {EAcPlayerOptionSection::Appearance, EAcPlayerOptionSection::Social,
		EAcPlayerOptionSection::Fellowship, EAcPlayerOptionSection::RadarAndTargeting,
		EAcPlayerOptionSection::Crafting, EAcPlayerOptionSection::Chat, EAcPlayerOptionSection::Movement};
	for (const EAcPlayerOptionSection Section : Sections)
	{
		bool bHeadingAdded = false;
		for (const FAcPlayerOptionDefinition& Definition : AcPlayerOptionCatalog::Entries())
		{
			bool bValue = false;
			if (Definition.Section != Section || (bAvailable && !Model->GetGameplayDraftValue(Definition.Id, bValue)))
			{
				continue;
			}
			if (!bHeadingAdded)
			{
				bHeadingAdded = true;
				AddSectionHeading(WidgetTree, SettingsRows,
					*FString::Printf(TEXT("GameplaySection%dHeading"), static_cast<int32>(Section)),
					AcPlayerOptionCatalog::SectionTitle(Section));
				if (!bAvailable)
				{
					UWidget* const Heading = SettingsRows->GetChildAt(SettingsRows->GetChildrenCount() - 1);
					SearchIndex->Notes.FindOrAdd(Heading).bStandIn = true;
					Heading->SetVisibility(ESlateVisibility::Collapsed);
				}
			}
			if (bAvailable)
			{
				AddGameplayOptionRow(Definition);
			}
			else
			{
				// #9542: a search finds the character's options before the world too, and says where they are.
				AddUnavailableRow(*(Definition.Id.ToString().Replace(TEXT("."), TEXT("_")) + TEXT("Unavailable")),
					Definition.DisplayName, Definition.Description,
					NSLOCTEXT("MattekarSettings", "AvailableInWorld", "Available in the world"));
			}
			AddSearchWords(Definition.SearchWords);
		}
	}
	AddModernBehaviourRows();
}

void UAcSettingsWidget::AddGameplayOptionRow(const FAcPlayerOptionDefinition& Definition)
{
	TObjectPtr<UAcUiCheckBox> CheckBox;
	const FString SafeId = Definition.Id.ToString().Replace(TEXT("."), TEXT("_"));
	// The one option a server without luminance still uses, for the experience.
	const bool bExperienceOnly = Definition.NativeOptionId == AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP &&
		!AcServerFeatures::IsSupportedIn(*this, AcCore::EServerFeature::LaterAdvancement);
	AddVertical(SettingsRows, MakeToggleRow(
		FName(*SafeId), bExperienceOnly
			? NSLOCTEXT("MattekarSettings", "FellowshipShareXpOnly", "Share Fellowship Experience") : Definition.DisplayName,
		bExperienceOnly
			? NSLOCTEXT("MattekarSettings", "FellowshipShareXpOnlyDescription",
				"Seeds experience sharing when this character creates a fellowship.")
			: Definition.Description, CheckBox), FMargin(0.0f, 8.0f));
	GameplayCheckBoxes.Add(Definition.Id, CheckBox);
	CheckBox->OnCheckStateChanged.AddUniqueDynamic(
		this, &UAcSettingsWidget::HandleGameplayOptionChanged);
}


void UAcSettingsWidget::AddEnvironmentQualityRows()
{
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("WeatherQuality"), TEXT("WeatherQuality"),
		NSLOCTEXT("MattekarSettings", "WeatherEffects", "Weather Effects"),
		NSLOCTEXT("MattekarSettings", "WeatherEffectsDescription", "Controls Mattekar-authored atmospheric weather cost and density.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "WeatherEffectsSearchWords", "rain snow fog storm"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("SurfaceDetail"),
		NSLOCTEXT("MattekarSettings", "SurfaceDetail", "Surface Detail"),
		NSLOCTEXT("MattekarSettings", "SurfaceDetailDescription",
			"Enables weather response on surfaces. Off keeps atmospheric weather and releases surface resources."),
		SurfaceDetailCheckBox), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "SurfaceDetailSearchWords", "wet snow rain puddles"));
	AddVertical(SettingsRows, MakeChoiceRow(
		TEXT("BiomeDressingQuality"), TEXT("BiomeDressingQuality"),
		NSLOCTEXT("MattekarSettings", "BiomeDressingQuality", "Biome Dressing"),
		NSLOCTEXT("MattekarSettings", "BiomeDressingQualityDescription",
			"Controls deterministic foliage and scenery density. Off releases added dressing.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "BiomeDressingSearchWords", "grass trees plants vegetation flowers"));
	// #4534: an Overall Quality child like Biome Dressing; UAcCharacterLodDomain takes it on Apply.
	AddVertical(SettingsRows, MakeChoiceRow(
		TEXT("CharacterDetail"), TEXT("CharacterDetail"),
		NSLOCTEXT("MattekarSettings", "CharacterDetail", "Character Detail"),
		NSLOCTEXT("MattekarSettings", "CharacterDetailDescription",
			"How detailed creatures, players and NPCs stay in crowds: fewer triangles and earlier simplification at lower settings.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "CharacterDetailSearchWords", "lod monsters models polygons"));
}

void UAcSettingsWidget::SetChoiceRow(FName Id, const FText& Label, const FText& Value,
	const FText& DefaultValue, const FText& Description, bool bChanged)
{
	const TObjectPtr<UAcUiStepper>* Found = ChoiceSteppers.Find(Id);
	UAcUiStepper* Stepper = Found != nullptr ? Found->Get() : nullptr;
	if (Stepper == nullptr)
	{
		return;
	}
	Stepper->SetChoiceText(AcSettingsWidgetPrivate::ValueWithChanged(
		Value, bChanged, Presentation.bChangedMarkersSuppressed));
	if (UTextBlock* Shown = Stepper->GetChoiceBlock())
	{
		// A row that was off (SetChoiceRowEnabled) shows its value in body text again.
		Shown->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
	}
	SearchIndex->Choices.Add(Id, Description);
	const FText State = FText::Format(
		NSLOCTEXT("MattekarSettings", "ChoiceAccessibleState",
			"{0}, current {1}{2}, default {3}. {4}"),
		Label, Value, AcSettingsWidgetPrivate::ChangedText(
			bChanged, Presentation.bChangedMarkersSuppressed), DefaultValue, Description);
	SetSettingsAccessibleText(Stepper->GetDecreaseButton(), FText::Format(
		NSLOCTEXT("MattekarSettings", "PreviousChoiceState", "Previous {0}. {1}"),
		Label, State));
	SetSettingsAccessibleText(Stepper->GetIncreaseButton(), FText::Format(
		NSLOCTEXT("MattekarSettings", "NextChoiceState", "Next {0}. {1}"),
		Label, State));
}

/**
 * Present a row's current value. The on-screen marker is a compact accent asterisk; the
 * spoken form keeps the whole word. Signalling by glyph *and* colour avoids leaning on
 * colour alone, which anyone with a colour-vision deficiency would miss entirely.
 */
void UAcSettingsWidget::SetRowValue(
	UTextBlock* Label, const FText& Value, bool bChanged)
{
	if (Label == nullptr)
	{
		return;
	}
	Label->SetText(ValueWithChanged(
		Value, bChanged, Presentation.bChangedMarkersSuppressed));
	Label->SetColorAndOpacity(FSlateColor(
		bChanged ? AcTextStyle::Accent() : AcTextStyle::Text()));
	SetSettingsAccessibleText(Label, bChanged
		? FText::Format(NSLOCTEXT("MattekarSettings", "ValueChangedSpoken",
			"{0}, changed"), Value)
		: Value);
}

/**
 * A toggle row's marker: the same accent " *" a changed value carries, beside the box instead of under it. The box's
 * own accessible text says the state and the change in words, so the marker is screen-only.
 */
void UAcSettingsWidget::SetToggleChanged(UAcUiCheckBox* CheckBox, bool bChanged)
{
	if (!CheckBox)
	{
		return;
	}
	const TObjectPtr<UTextBlock>* Found = ToggleChangedMarks.Find(CheckBox);
	UTextBlock* Mark = Found ? Found->Get() : nullptr;
	if (!Mark)
	{
		return;
	}
	const FText Marker = AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed);
	Mark->SetText(Marker);
	Mark->SetColorAndOpacity(FSlateColor(AcTextStyle::Accent()));
	Mark->SetVisibility(Marker.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void UAcSettingsWidget::SetToggleDisabledReason(UTextBlock* Reason, bool bDisabled, const FText& Text)
{
	if (!Reason)
	{
		return;
	}
	Reason->SetVisibility(bDisabled ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (bDisabled)
	{
		Reason->SetText(Text);
		Reason->SetColorAndOpacity(FSlateColor(AcTextStyle::TextMuted()));
		SetSettingsAccessibleText(Reason, Text);
	}
}

void UAcSettingsWidget::RefreshPageRows(const UAcSettingsModel& Model)
{
	const auto ChangedText = [this](bool bChanged)
	{
		return AcSettingsWidgetPrivate::ChangedText(
			bChanged, Presentation.bChangedMarkersSuppressed);
	};
	const FMattekarLocalSettingsValues& Draft = Model.GetDraft();
	const FMattekarLocalSettingsValues& Committed = Model.GetCommitted();
	const FMattekarEngineSettingsValues& DraftEngine = Model.GetDraftEngine();
	const FMattekarEngineSettingsValues& CommittedEngine = Model.GetCommittedEngine();
	if (UiScaleSlider) { UiScaleSlider->SetValue(Draft.UiScale); }
	if (TextScaleSlider) { TextScaleSlider->SetValue(Draft.TextScale); }
	if (EffectsVolumeSlider) { EffectsVolumeSlider->SetValue(Draft.MattekarEffectsVolume); }
	if (WorldVolumeSlider) { WorldVolumeSlider->SetValue(Draft.WorldVolume); }
	if (AmbienceVolumeSlider) { AmbienceVolumeSlider->SetValue(Draft.AmbienceVolume); }
	if (WeatherVolumeSlider) { WeatherVolumeSlider->SetValue(Draft.WeatherVolume); }
	if (InterfaceVolumeSlider) { InterfaceVolumeSlider->SetValue(Draft.InterfaceVolume); }
	if (MusicVolumeSlider) { MusicVolumeSlider->SetValue(Draft.MusicVolume); }
	if (ReduceFlashesCheckBox) { ReduceFlashesCheckBox->SetIsChecked(Draft.bReduceLightningFlashes); }
	if (FloatingCombatTextMissesCheckBox) { FloatingCombatTextMissesCheckBox->SetIsChecked(Draft.bFloatingCombatTextMisses); }
	if (ReduceEnvironmentalMotionCheckBox) { ReduceEnvironmentalMotionCheckBox->SetIsChecked(Draft.bReduceEnvironmentalMotion); }
	if (HighContrastCheckBox) { HighContrastCheckBox->SetIsChecked(Draft.bHighContrastUi); }
	if (Headphones3DCheckBox) { Headphones3DCheckBox->SetIsChecked(Draft.bHeadphones3D); }
	if (NormalizeEffectsCheckBox) { NormalizeEffectsCheckBox->SetIsChecked(Draft.bNormalizeEffects); }
	if (MonoDownmixCheckBox) { MonoDownmixCheckBox->SetIsChecked(Draft.bMonoDownmix); }
	if (ReducedDynamicsCheckBox) { ReducedDynamicsCheckBox->SetIsChecked(Draft.bReducedDynamics); }
	if (HighlightSlopesCheckBox) { HighlightSlopesCheckBox->SetIsChecked(Draft.bHighlightUnclimbableSlopes); }
	if (HighlightWaterCheckBox) { HighlightWaterCheckBox->SetIsChecked(Draft.bHighlightImpassableWater); }
	if (TerrainHighlightDistanceSlider)
	{
		TerrainHighlightDistanceSlider->SetValue(Draft.TerrainHighlightDistance);
	}
	if (VSyncCheckBox) { VSyncCheckBox->SetIsChecked(DraftEngine.bVSync); }
	if (SurfaceDetailCheckBox) { SurfaceDetailCheckBox->SetIsChecked(Draft.bSurfaceDetailEnabled); }
	RefreshSeasonRows(Draft, Committed);
	if (AutoExposureCheckBox) { AutoExposureCheckBox->SetIsChecked(Draft.bAutoExposureEnabled); }
	if (DepthOfFieldCheckBox) { DepthOfFieldCheckBox->SetIsChecked(Draft.bDepthOfFieldEnabled); }
	SetToggleChanged(SurfaceDetailCheckBox, Draft.bSurfaceDetailEnabled != Committed.bSurfaceDetailEnabled);
	SetToggleChanged(AutoExposureCheckBox, Draft.bAutoExposureEnabled != Committed.bAutoExposureEnabled);
	SetToggleChanged(DepthOfFieldCheckBox, Draft.bDepthOfFieldEnabled != Committed.bDepthOfFieldEnabled);
	if (BrightnessSlider) { BrightnessSlider->SetValue(Draft.BrightnessEV); }
	if (FrameRateSlider) { FrameRateSlider->SetValue(FrameRateLimitToSlider(DraftEngine.FrameRateLimit)); }
	if (BackgroundFrameRateSlider) { BackgroundFrameRateSlider->SetValue(DraftEngine.BackgroundFrameRateLimit); }
	if (ResolutionScaleSlider) { ResolutionScaleSlider->SetValue(DraftEngine.ResolutionScale); }
	if (LookHorizontalSlider) { LookHorizontalSlider->SetValue(Draft.LookHorizontalSensitivity); }
	if (LookVerticalSlider) { LookVerticalSlider->SetValue(Draft.LookVerticalSensitivity); }
	if (InvertVerticalCheckBox) { InvertVerticalCheckBox->SetIsChecked(Draft.bInvertVerticalLook); }
	if (OriginalViewCapabilityValue)
	{
		const UAcBridgeSubsystem* Bridge = GetWorld()
			? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		const UAcLegacyViewDomain* Legacy = Bridge
			? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
		const bool bSettled = Legacy != nullptr && Legacy->HasSettledPlayerCapability();
		OriginalViewCapabilityValue->SetVisibility(bSettled
			? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		if (bSettled)
		{
			const FText Capability = Legacy->GetPlayerCapabilitySummary();
			OriginalViewCapabilityValue->SetText(Capability);
			SetSettingsAccessibleText(OriginalViewCapabilityValue, Capability);
		}
	}
	for (const FAcPlayerOptionDefinition& Definition :
		AcPlayerOptionCatalog::Entries())
	{
		bool bDraftValue = false;
		bool bCommittedValue = false;
		bool bDefaultValue = false;
		if (!Model.GetGameplayDraftValue(Definition.Id, bDraftValue) ||
			!Model.GetGameplayCommittedValue(Definition.Id, bCommittedValue) ||
			!Model.GetGameplayDefaultValue(Definition.Id, bDefaultValue))
		{
			continue;
		}
		if (TObjectPtr<UAcUiCheckBox>* CheckBox =
			GameplayCheckBoxes.Find(Definition.Id))
		{
			(*CheckBox)->SetIsChecked(bDraftValue);
			(*CheckBox)->SetIsEnabled(!Model.IsGameplayApplyPending());
			SetSettingsAccessibleText(*CheckBox, FText::Format(
				NSLOCTEXT("MattekarSettings", "GameplayAccessibleState",
					"{0}, current {1}{2}, default {3}. {4}"),
				Definition.DisplayName, OnOffText(bDraftValue),
				ChangedText(bDraftValue != bCommittedValue),
				OnOffText(bDefaultValue), Definition.Description));
			SetToggleChanged(*CheckBox, bDraftValue != bCommittedValue);
		}
	}
	FNumberFormattingOptions WholeNumberFormat;
	WholeNumberFormat.MinimumFractionalDigits = 0;
	WholeNumberFormat.MaximumFractionalDigits = 0;
	FNumberFormattingOptions DecimalFormat;
	DecimalFormat.MinimumFractionalDigits = 2;
	DecimalFormat.MaximumFractionalDigits = 2;
	SetRowValue(UiScaleValue, PercentText(Draft.UiScale * 100.0f),
		!FMath::IsNearlyEqual(Draft.UiScale, Committed.UiScale));
	SetRowValue(TextScaleValue, PercentText(Draft.TextScale * 100.0f),
		!FMath::IsNearlyEqual(Draft.TextScale, Committed.TextScale));
	SetRowValue(EffectsVolumeValue,
		PercentText(Draft.MattekarEffectsVolume * 100.0f), !FMath::IsNearlyEqual(
			Draft.MattekarEffectsVolume, Committed.MattekarEffectsVolume));
	SetRowValue(WorldVolumeValue, PercentText(Draft.WorldVolume * 100.0f),
		!FMath::IsNearlyEqual(Draft.WorldVolume, Committed.WorldVolume));
	SetRowValue(AmbienceVolumeValue, PercentText(Draft.AmbienceVolume * 100.0f),
		!FMath::IsNearlyEqual(Draft.AmbienceVolume, Committed.AmbienceVolume));
	SetRowValue(WeatherVolumeValue, PercentText(Draft.WeatherVolume * 100.0f),
		!FMath::IsNearlyEqual(Draft.WeatherVolume, Committed.WeatherVolume));
	SetRowValue(InterfaceVolumeValue, PercentText(Draft.InterfaceVolume * 100.0f),
		!FMath::IsNearlyEqual(Draft.InterfaceVolume, Committed.InterfaceVolume));
	SetRowValue(MusicVolumeValue, PercentText(Draft.MusicVolume * 100.0f),
		!FMath::IsNearlyEqual(Draft.MusicVolume, Committed.MusicVolume));
	SetToggleChanged(ReduceFlashesCheckBox, Draft.bReduceLightningFlashes != Committed.bReduceLightningFlashes);
	SetToggleChanged(FloatingCombatTextMissesCheckBox,
		Draft.bFloatingCombatTextMisses != Committed.bFloatingCombatTextMisses);
	SetToggleChanged(ReduceEnvironmentalMotionCheckBox,
		Draft.bReduceEnvironmentalMotion != Committed.bReduceEnvironmentalMotion);
	SetToggleChanged(HighContrastCheckBox, Draft.bHighContrastUi != Committed.bHighContrastUi);
	RefreshThemeRows(Draft, Committed);
	RefreshRynthWindowSizeRow(Draft, Committed);
	// Headphones (3D audio) is a Modern-only option: Faithful keeps the retail dry pan, so the toggle is
	// held disabled there (the stored choice is untouched and returns with Modern), like VSync under FG.
	const bool bHeadphonesUnavailable = Draft.AudioFidelity != EAcAudioFidelity::Modern;
	if (Headphones3DCheckBox) { Headphones3DCheckBox->SetIsEnabled(!bHeadphonesUnavailable); }
	SetToggleDisabledReason(Headphones3DValue, bHeadphonesUnavailable,
		NSLOCTEXT("MattekarSettings", "Headphones3DFaithful", "Off (Modern fidelity only)"));
	SetToggleChanged(Headphones3DCheckBox, Draft.bHeadphones3D != Committed.bHeadphones3D);
	SetToggleChanged(NormalizeEffectsCheckBox, Draft.bNormalizeEffects != Committed.bNormalizeEffects);
	SetToggleChanged(MonoDownmixCheckBox, Draft.bMonoDownmix != Committed.bMonoDownmix);
	SetToggleChanged(ReducedDynamicsCheckBox, Draft.bReducedDynamics != Committed.bReducedDynamics);
	SetToggleChanged(HighlightSlopesCheckBox,
		Draft.bHighlightUnclimbableSlopes != Committed.bHighlightUnclimbableSlopes);
	SetToggleChanged(HighlightWaterCheckBox, Draft.bHighlightImpassableWater != Committed.bHighlightImpassableWater);
	SetRowValue(TerrainHighlightDistanceValue, FText::Format(
		NSLOCTEXT("MattekarSettings", "TerrainHighlightDistanceValue", "{0} m"),
		FText::AsNumber(Draft.TerrainHighlightDistance, &WholeNumberFormat)),
		!FMath::IsNearlyEqual(Draft.TerrainHighlightDistance, Committed.TerrainHighlightDistance));
	if (FrameRateValue)
	{
		SetRowValue(FrameRateValue, GetDraftFrameRateLimitText(), !FMath::IsNearlyEqual(
			DraftEngine.FrameRateLimit, CommittedEngine.FrameRateLimit));
	}
	if (BackgroundFrameRateValue)
	{
		const FText BackgroundFrameRate = DraftEngine.BackgroundFrameRateLimit <= 0.0f
			? NSLOCTEXT("MattekarSettings", "BackgroundFrameRateOff", "Off")
			: FText::Format(NSLOCTEXT("MattekarSettings", "FrameRateValue", "{0} FPS"),
				FText::AsNumber(DraftEngine.BackgroundFrameRateLimit, &WholeNumberFormat));
		SetRowValue(BackgroundFrameRateValue, BackgroundFrameRate, !FMath::IsNearlyEqual(
			DraftEngine.BackgroundFrameRateLimit, CommittedEngine.BackgroundFrameRateLimit));
	}
	SetRowValue(ResolutionScaleValue, PercentText(DraftEngine.ResolutionScale),
		!FMath::IsNearlyEqual(
			DraftEngine.ResolutionScale, CommittedEngine.ResolutionScale));
	SetRowValue(BrightnessValue, BrightnessText(Draft.BrightnessEV),
		!FMath::IsNearlyEqual(Draft.BrightnessEV, Committed.BrightnessEV));
	SetRowValue(LookHorizontalValue,
		FText::AsNumber(Draft.LookHorizontalSensitivity, &DecimalFormat),
		!FMath::IsNearlyEqual(Draft.LookHorizontalSensitivity,
			Committed.LookHorizontalSensitivity));
	SetRowValue(LookVerticalValue,
		FText::AsNumber(Draft.LookVerticalSensitivity, &DecimalFormat),
		!FMath::IsNearlyEqual(Draft.LookVerticalSensitivity,
			Committed.LookVerticalSensitivity));
	SetToggleChanged(InvertVerticalCheckBox, Draft.bInvertVerticalLook != Committed.bInvertVerticalLook);
	// #2509: Controls' rows are kept while another page shows; they are refreshed when Controls shows again.
	// Walking them took 65 ms in the editor. Once per mouse move, a drag of the look sensitivities on this page lagged
	// badly, and no setting but a binding changes what they show.
	if ((Shell.ActiveCategory == TEXT("Controls") || Shell.ActiveCategory == TEXT("Gamepad") || IsSearching()) && (Presentation.RefreshedBindingsModel != &Model ||
		Presentation.RefreshedBindingsRevision != Model.GetBindingsRevision()))
	{
		Presentation.RefreshedBindingsModel = &Model;
		Presentation.RefreshedBindingsRevision = Model.GetBindingsRevision();
		for (UAcSettingsBindingButton* Button : BindingButtons)
		{
			if (Button != nullptr)
			{
				RefreshBindingButton(*Button, Model);
			}
		}
		for (const TPair<FName, TObjectPtr<UTextBlock>>& Note : BindingLayerNotes)
		{
			if (Note.Value != nullptr)
			{
				RefreshBindingLayerNote(Note.Key, *Note.Value, Model);
			}
		}
	}

	RefreshNameplateRows(Draft, Committed);
	RefreshExperimentalRows(Draft, Committed);
	RefreshFloatingCombatTextFilterRows(Draft, Committed);
	RefreshLowHealthWarningRows(Draft, Committed);
	RefreshTerrainHighlightLookRows(Draft, Committed);
	RefreshDefaultCameraDistanceRows(Draft, Committed);
	RefreshGamepadRows(Draft, Committed);
	RefreshItemTooltipComparisonRow(Draft, Committed);
	RefreshDungeonMapRevealAllRow(Draft, Committed);
	RefreshLetScreenTurnOffRow(Draft, Committed);
	RefreshWindowDockingRow(Draft, Committed);
	RefreshOpenInventoryWhenLootingRow(Draft, Committed);
	RefreshAllowModsProtectedItemsRow(Draft, Committed);
	RefreshModernBehaviourRows(Draft, Committed);
	RefreshVideoMemoryRow(Model);
	RefreshChoiceRows();
	RefreshAccessibleText();
}

void UAcSettingsWidget::RefreshFromModel()
{
	if (SettingsSubsystem == nullptr || SettingsSubsystem->GetSettingsModel() == nullptr)
	{
		return;
	}
	Shell.bRefreshing = true;
	UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel();
	// #2509: the page's rows only while a page shows; showing one refreshes it (ShowSettingsPage).
	if (Shell.bShowingSettings)
	{
		RefreshPageRows(*Model);
		LayOutSearchResults();
	}
	const bool bDisplayPending = SettingsSubsystem->IsDisplayConfirmationPending();
	const bool bGameplayPending = Model->IsGameplayApplyPending();
	if (ApplyButton) { ApplyButton->SetIsEnabled(Model->IsDirty() &&
		!bDisplayPending && !bGameplayPending); }
	if (CancelButton) { CancelButton->SetIsEnabled(
		!bDisplayPending && !bGameplayPending); }
	RefreshDefaultsButton(!bDisplayPending && !bGameplayPending);
	if (DetectGraphicsButton) { DetectGraphicsButton->SetIsEnabled(!bDisplayPending &&
		!bGameplayPending && !SettingsSubsystem->IsGraphicsDetectionPending()); }
	RefreshBindingPresetControls(!bDisplayPending && !bGameplayPending);
	if (DisplayConfirmationPanel)
	{
		const bool bWasVisible = DisplayConfirmationPanel->GetVisibility() == ESlateVisibility::Visible;
		DisplayConfirmationPanel->SetVisibility(
			bDisplayPending ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		if (bDisplayPending && !bWasVisible && KeepDisplayButton != nullptr)
		{
			KeepDisplayButton->SetKeyboardFocus();
		}
	}
	// A question stands in the page's place.
	const bool bAsks = bDisplayPending || bAsksBeforeLeaving;
	if (SettingsBody) { SettingsBody->SetVisibility(bAsks ? ESlateVisibility::Collapsed : ESlateVisibility::Visible); }
	if (SearchField) { SearchField->SetVisibility(bAsks ? ESlateVisibility::Collapsed : ESlateVisibility::Visible); }
	if (SettingsActions) { SettingsActions->SetVisibility(bAsks ? ESlateVisibility::Collapsed : ESlateVisibility::Visible); }
	if (StatusText)
	{
		StatusText->SetVisibility(bAsks ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
		// Two sources feed this line. A model status may be transient; the dirty-draft
		// prompt is derived here and is state, so it must never self-dismiss even if a
		// transient flag is still set from an earlier save.
		const FText ModelStatus = Model->GetStatusText();
		const bool bFromModel = !ModelStatus.IsEmpty();
		FText Status = ModelStatus;
		if (!bFromModel && Model->IsDirty())
		{
			Status = IsSearching()
				? NSLOCTEXT("MattekarSettings", "UnsavedChangesSearching", "Unsaved changes. Apply and Cancel cover every page.")
				: NSLOCTEXT("MattekarSettings", "UnsavedChanges", "Unsaved changes. Apply or Cancel.");
		}
		StatusText->SetText(Status);
		const FString StatusString = Status.ToString();
		const int32 StatusSerial = Model->GetStatusSerial();
		if (StatusString.IsEmpty())
		{
			Presentation.LastAnnouncedStatus.Reset();
			Presentation.LastStatusSerial = StatusSerial;
			Presentation.StatusDismissSeconds = 0.0f;
			StatusText->SetRenderOpacity(1.0f);
		}
		else
		{
			if (StatusSerial != Presentation.LastStatusSerial || StatusString != Presentation.LastAnnouncedStatus)
			{
				Presentation.LastStatusSerial = StatusSerial;
				Presentation.LastAnnouncedStatus = StatusString;
				AnnounceAccessibility(Status);
				if (bFromModel && Model->IsStatusTransient())
				{
					if (UWorld* World = GetWorld())
					{
						if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
						{
							if (UAcAudioDomain* Audio = Bridge->GetDomain<UAcAudioDomain>())
							{
								Audio->PlayInterfaceSound(EAcInterfaceSoundCue::TransientMessage);
							}
						}
					}
				}
				// A new status never inherits the previous one's remaining lifetime.
				// "Settings saved." is transient and immediately replaced by the
				// non-transient "Applying..." on the gameplay path; letting the old
				// timer run on would have expired and wiped the new message.
				Presentation.StatusDismissSeconds = 0.0f;
				StatusText->SetRenderOpacity(1.0f);
			}
			// Armed from presentation state, not from the identity change. A gameplay
			// apply can finish asynchronously while this page is closed, and that
			// confirmation still deserves its full showing the first time the player
			// actually sees it -- so the timer starts when the line becomes visible,
			// however long ago the status was set.
			const bool bDismissable = bFromModel && Model->IsStatusTransient() &&
				Shell.bShowingSettings && !bDisplayPending;
			if (bDismissable && Presentation.StatusDismissSeconds <= 0.0f)
			{
				Presentation.StatusDismissSeconds = StatusHoldSeconds + StatusFadeSeconds;
			}
		}
	}
	// The page's modern behaviors are this machine's and can be set before the world (#9542).
	if (GameplayButton) { GameplayButton->SetIsEnabled(Model->IsGameplayAvailable() ||
		!MattekarModernBehaviours::Registered().IsEmpty()); }
	ApplyCategoryRailWidth();
	if (Backdrop) { Backdrop->SetBrushColor(AcTextStyle::Scrim()); }
	if (SystemStatusText)
	{
		// Collapsed rather than blank: an empty status still reserves a line, which on a
		// card sized to its content shows up as dead space under the last button.
		const FText QuitStatus = SettingsSubsystem->GetQuitStatusText();
		SystemStatusText->SetText(QuitStatus);
		SystemStatusText->SetVisibility(QuitStatus.IsEmpty()
			? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	}
	if (QuitRecoveryPanel)
	{
		QuitRecoveryPanel->SetVisibility(SettingsSubsystem->IsQuitRecoveryPending()
			? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	Shell.bRefreshing = false;
	if (!Shell.bUsesNativeLayout)
	{
		RefreshAuthoredPresentation();
	}
	// A model status has had its chance to reach the screen this refresh -- through the
	// native status line above, or an authored presentation's own rendering. Acknowledge
	// it here, independent of whether this surface built a native StatusText, so a later
	// RestoreDraft may clear it (#435). A status set while the page was closed never
	// reaches a visible refresh, so it stays unacknowledged and survives to be shown; an
	// authored surface with no status line would otherwise preserve every status forever.
	if (Model != nullptr && Shell.bShowingSettings && !bDisplayPending &&
		!Model->GetStatusText().IsEmpty())
	{
		Model->MarkStatusPresented();
	}
}

/**
 * "Settings saved." is feedback, not state. Hold it briefly, fade it, then clear the
 * model status so the line does not sit there implying something is still happening.
 * Only statuses the model marked transient are dismissed -- a failure has to persist.
 */
/**
 * Drop any in-flight fade when the surface is shown or re-shown. A widget that stopped
 * ticking mid-fade -- one reused rather than discarded on close -- would otherwise come
 * back with the status still at partial opacity, because the identity test would see the
 * same serial and text and never restore it.
 *
 * The remembered identity (Presentation.LastStatusSerial/Presentation.LastAnnouncedStatus) deliberately survives
 * this reset: showing or re-showing a page -- the system menu root then settings, or a
 * surface reused rather than rebuilt -- is not a status change, so clearing the identity
 * here would re-announce an unchanged status to a screen reader on every open. Only a
 * genuine new status, detected by a serial or text change in RefreshFromModel, speaks.
 *
 * Zeroing the timer is safe because arming is driven by presentation state rather than
 * by an identity change -- see RefreshFromModel. The next refresh with the page visible
 * re-arms whatever is still there, so a status cannot strand at partial opacity.
 *
 * An unseen status also survives to be shown: RefreshFromModel calls MarkStatusPresented
 * only once the line is genuinely visible, and RestoreDraft preserves any status that has
 * not been marked. So an asynchronous completion that lands while the menu is closed is
 * still there on the next open, gets its full showing, and only then becomes clearable
 * (issue 435).
 */
void UAcSettingsWidget::ResetStatusPresentation()
{
	Presentation.StatusDismissSeconds = 0.0f;
	if (StatusText != nullptr)
	{
		StatusText->SetRenderOpacity(1.0f);
	}
}

void UAcSettingsWidget::TickStatusDismissal(float DeltaSeconds)
{
	if (StatusText == nullptr || Presentation.StatusDismissSeconds <= 0.0f)
	{
		return;
	}
	Presentation.StatusDismissSeconds = FMath::Max(0.0f, Presentation.StatusDismissSeconds - DeltaSeconds);
	StatusText->SetRenderOpacity(
		FMath::Clamp(Presentation.StatusDismissSeconds / StatusFadeSeconds, 0.0f, 1.0f));
	if (Presentation.StatusDismissSeconds <= 0.0f)
	{
		StatusText->SetRenderOpacity(1.0f);
		UAcSettingsModel* Model = GetSettingsModel();
		// Only ever retire the transient status this timer was actually counting down.
		// Anything else on screen by now belongs to a later event and is not ours to
		// clear -- a failure in particular has to stay put.
		if (Model != nullptr && Model->IsStatusTransient())
		{
			Model->SetStatus(FText::GetEmpty());
		}
	}
}

FName UAcSettingsWidget::FocusedControlName() const
{
	if (!FSlateApplication::IsInitialized())
	{
		return NAME_None;
	}
	const TSharedPtr<SWidget> Focused =
		FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!Focused.IsValid())
	{
		return NAME_None;
	}
	for (const TObjectPtr<UButton>& Candidate : FocusButtons)
	{
		if (Candidate != nullptr && Candidate->GetCachedWidget() == Focused)
		{
			// A choice row's arrow is its stepper's own control, and a segment its strip's, named as tooling names
			// them (WorldTooltipAnchorChoice/Increase, SeasonMode/Tab1).
			const UObject* Outer = Candidate->GetOuter();
			if (Cast<UAcUiStepper>(Outer) || Cast<UAcUiTabStrip>(Outer))
			{
				return FName(*FString::Printf(TEXT("%s/%s"), *Outer->GetName(), *Candidate->GetName()));
			}
			return Candidate->GetFName();
		}
	}
	for (const TObjectPtr<UWidget>& Candidate : FocusControls)
	{
		if (Candidate != nullptr && Candidate->GetCachedWidget() == Focused)
		{
			return Candidate->GetFName();
		}
	}
	return NAME_None;
}

void UAcSettingsWidget::RestoreFocusByName(FName ControlName)
{
	if (ControlName.IsNone())
	{
		return;
	}
	// Rows are rebuilt with the same widget names, so the name survives the rebuild
	// even though the widget objects do not.
	FString StepperName;
	FString ArrowName;
	if (ControlName.ToString().Split(TEXT("/"), &StepperName, &ArrowName))
	{
		for (const TPair<FName, TObjectPtr<UAcUiStepper>>& Entry : ChoiceSteppers)
		{
			if (Entry.Value != nullptr && Entry.Value->GetName() == StepperName)
			{
				UAcUiButton* Arrow = ArrowName == TEXT("Decrease") ? Entry.Value->GetDecreaseButton()
					: Entry.Value->GetIncreaseButton();
				if (Arrow != nullptr)
				{
					Arrow->SetKeyboardFocus();
				}
				return;
			}
		}
		// A strip's segment (SeasonMode/Tab1).
		for (const TObjectPtr<UButton>& Candidate : FocusButtons)
		{
			const UObject* Outer = Candidate != nullptr ? Candidate->GetOuter() : nullptr;
			if (Cast<UAcUiTabStrip>(Outer) && Outer->GetName() == StepperName && Candidate->GetName() == ArrowName)
			{
				Candidate->SetKeyboardFocus();
				return;
			}
		}
		return;
	}
	for (const TObjectPtr<UButton>& Candidate : FocusButtons)
	{
		if (Candidate != nullptr && Candidate->GetFName() == ControlName)
		{
			Candidate->SetKeyboardFocus();
			return;
		}
	}
	for (const TObjectPtr<UWidget>& Candidate : FocusControls)
	{
		if (Candidate != nullptr && Candidate->GetFName() == ControlName)
		{
			Candidate->SetKeyboardFocus();
			return;
		}
	}
}

void UAcSettingsWidget::ApplyCategoryRailWidth()
{
	const float Width = ScaledUnits(CategoryRailWidth);
	for (const TObjectPtr<USizeBox>& Box : CategoryWidthBoxes)
	{
		if (Box != nullptr) { Box->SetWidthOverride(Width); }
	}
	if (SearchWidth) { SearchWidth->SetWidthOverride(ScaledUnits(SearchFieldWidth)); }
	const float Indent = Width + ScaledUnits(CategoryRailGutter);
	if (StatusText != nullptr)
	{
		if (UVerticalBoxSlot* StatusSlot = Cast<UVerticalBoxSlot>(StatusText->Slot))
		{
			StatusSlot->SetPadding(FMargin(Indent, 4.0f, 0.0f, 2.0f));
		}
	}
	if (SettingsActions != nullptr)
	{
		if (UVerticalBoxSlot* ActionSlot = Cast<UVerticalBoxSlot>(SettingsActions->Slot))
		{
			const float BottomExtra = AcUiTheme::Get().Refs.Size.ButtonGap > 0.0f ? 6.0f : 0.0f;
			ActionSlot->SetPadding(FMargin(Indent, 0.0f, 0.0f, BottomExtra));
		}
	}
	// #2637: the binding capture's prompt lines up with the status line under it.
	if (BindingConflictPanel != nullptr)
	{
		if (UVerticalBoxSlot* PromptSlot = Cast<UVerticalBoxSlot>(BindingConflictPanel->Slot))
		{
			PromptSlot->SetPadding(FMargin(Indent, 4.0f, 0.0f, 0.0f));
		}
	}
}

void UAcSettingsWidget::ApplyFrameSizeForMode()
{
	if (FrameSize == nullptr)
	{
		return;
	}
	if (Shell.bShowingSettings || Shell.bShowingCredits)
	{
		// #2397: as large as asked, held to the room the viewport leaves (so a small screen gets a card that fills
		// it rather than one shrunk to fit), never under the minimum the rows need (the scale box shrinks it then).
		const FVector2D Room = Presentation.FrameRoom;
		const auto Fit = [](float Wanted, float Minimum, double RoomSide)
		{
			return RoomSide > 1.0 ? FMath::Max(Minimum, FMath::Min(Wanted, static_cast<float>(RoomSide))) : Wanted;
		};
		const float Width = Shell.bShowingCredits ? ScaledUnits(CreditsFrameWidth)
			: Fit(ScaledUnits(SettingsFrameWidth), ScaledUnits(SettingsFrameMinWidth), Room.X);
		FrameSize->ClearMinDesiredWidth();
		FrameSize->SetWidthOverride(Width);
		FrameSize->SetHeightOverride(Fit(ScaledUnits(SettingsFrameHeight), ScaledUnits(SettingsFrameMinHeight), Room.Y));
		// #2468: a new frame width is a new rows width; the wrap widths follow it in the same frame.
		ApplyRowWrapWidths();
		if (Shell.bShowingCredits)
		{
			ApplyCreditsWrapWidth();
		}
	}
	else
	{
		// A floor, not a cap. A hard width override made "SYSTEM MENU" spill outside
		// the card once Text Scale grew the title past 400 units -- the box held its
		// size and the text simply overflowed it. As a minimum, the card grows to fit
		// whatever the title needs at any scale, and still never shrinks below the
		// width its buttons want.
		FrameSize->ClearWidthOverride();
		FrameSize->SetMinDesiredWidth(ScaledUnits(SystemMenuFrameWidth));
		FrameSize->ClearHeightOverride();
	}
}

void UAcSettingsWidget::SeedFrameRoom()
{
	if (Presentation.FrameRoom.X > 1.0 && Presentation.FrameRoom.Y > 1.0)
	{
		return;
	}
	// The scale box's room is the viewport in layout units less the scrim's padding (the safe zone's inset, if any,
	// is UpdateFrameRoom's to correct a frame later). Without a game viewport (a test's window) there is no seed.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	const FVector2D Viewport = UWidgetLayoutLibrary::GetViewportSize(this);
	if (Scale <= 0.0f || Viewport.X <= 1.0 || Viewport.Y <= 1.0 || !Backdrop)
	{
		return;
	}
	const FMargin ScrimPadding = Backdrop->GetPadding();
	const FVector2D Room(Viewport / Scale - FVector2D(ScrimPadding.Left + ScrimPadding.Right, ScrimPadding.Top + ScrimPadding.Bottom));
	if (Room.X > 1.0 && Room.Y > 1.0)
	{
		Presentation.FrameRoom = Room;
	}
}

void UAcSettingsWidget::UpdateFrameRoom()
{
	if (SettingsScaleBox == nullptr)
	{
		return;
	}
	// The scale box is given the whole safe area whatever the card's size, so sizing the card from it never feeds
	// back into it.
	const FVector2D Room(SettingsScaleBox->GetCachedGeometry().GetLocalSize());
	if (Room.X <= 1.0 || Room.Y <= 1.0 || Room.Equals(Presentation.FrameRoom, 0.5))
	{
		return;
	}
	Presentation.FrameRoom = Room;
	ApplyFrameSizeForMode();
}
