#include "AcSettingsWidget.h"

#include "AcBridgeSubsystem.h"
#include "AcGamepad.h"
#include "AcGamepadControls.h"
#include "AcGamepadVibrationDomain.h"
#include "AcSettingsModel.h"
#include "AcSettingsPadPane.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcUiThemeOverlays.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiSlider.h"
#include "MattekarSettingsSubsystem.h"

// #9506: Settings > Gamepad, there only while ac.Gamepad is on: the sticks and vibration (machine scope, previewed
// as they change), then every action with its pad buttons. The rows themselves are Controls' own (AcSettingsWidgetBindings.cpp).

using AcSettingsWidgetPrivate::AddSectionHeading;
using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

static constexpr float GamepadLookStep = 0.05f;
static constexpr float GamepadDeadZoneStep = 0.01f;
static constexpr float GamepadVibrationStep = 0.1f;

static FText AcGamepadPercentText(float Fraction)
{
	return FText::AsPercent(Fraction);
}

void UAcSettingsWidget::FollowGamepadSwitch()
{
	// #10577: the Mods rows go and come back with ac.UiMods.
	if (GamepadButton && AcUiThemeOverlays::AreModsEnabled() != bListsModKeys)
	{
		bListsModKeys = !bListsModKeys;
		if (BindingCapture.bActive || BindingCapture.PendingConflictChord.IsValid())
		{
			CancelBindingCapture();
		}
		RebuildSettingsRows();
	}
	if (AcGamepad::IsEnabled() == bHasGamepadPage || !GamepadButton)
	{
		return;
	}
	bHasGamepadPage = !bHasGamepadPage;
	GamepadButton->GetParent()->SetVisibility(
		bHasGamepadPage ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	SystemGamepadButton->SetVisibility(bHasGamepadPage ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (BindingCapture.bActive || BindingCapture.PendingConflictChord.IsValid())
	{
		CancelBindingCapture();
	}
	if (!bHasGamepadPage && Shell.ActiveCategory == TEXT("Gamepad"))
	{
		Shell.ActiveCategory = TEXT("Controls");
		if (UAcSettingsModel* Model = GetSettingsModel())
		{
			Model->SetDeepLink(Shell.ActiveCategory, NAME_None);
		}
	}
	// Controls has the pad's columns only without the page.
	RebuildSettingsRows();
}

bool UAcSettingsWidget::IsGamepadCapture() const
{
	return bHasGamepadPage && BindingCapture.Device == EAcInputBindingDevice::Gamepad;
}

const UAcSettingsBindingButton* UAcSettingsWidget::FindFocusedGamepadBinding() const
{
	const UWidget* const InPane = PadPane && PadPane->IsEntered() ? PadPane->GetControl() : nullptr;
	const TObjectPtr<UAcSettingsBindingButton>* const Focused = !bHasGamepadPage ? nullptr
		: BindingButtons.FindByPredicate([InPane](const UAcSettingsBindingButton* Button)
		{
			return Button && Button->GetDevice() == EAcInputBindingDevice::Gamepad &&
				(Button->HasAnyUserFocus() || Button == InPane);
		});
	return Focused ? Focused->Get() : nullptr;
}

FText UAcSettingsWidget::DescribeGamepadChange(FName ActionId, const FAcInputChord& Chord) const
{
	const UAcSettingsModel* const Model = GetSettingsModel();
	if (!Model)
	{
		return FText::GetEmpty();
	}
	const FAcInputBindingSet& Bindings = Model->GetDraftBindings();
	if (!Chord.IsValid())
	{
		const FKey Default = AcGamepad::FindDefaultButton(Bindings, ActionId);
		return !Default.IsValid() ? FText::GetEmpty() : FText::Format(NSLOCTEXT("MattekarSettings", "GamepadDefaultBack",
			"{0} is back on {1}. Apply to commit."), AcSettingsWidgetPrivate::BindingActionText(ActionId),
			AcSettingsWidgetPrivate::ChordText(FAcInputChord{Default}, true));
	}
	TArray<FText> Left;
	for (const AcGamepad::FDefaultButton& Button : AcGamepad::DefaultButtons())
	{
		const bool bHasButton = AcGamepad::FindDefaultButton(Bindings, Button.ActionId).IsValid() ||
			Bindings.Entries.ContainsByPredicate([&Button](const FAcInputBindingEntry& Entry)
			{
				return Entry.ActionId == Button.ActionId && Entry.Device == EAcInputBindingDevice::Gamepad && Entry.Chord.IsValid();
			});
		if (Button.Key == AcGamepad::PhysicalControl(Chord.Key) && !bHasButton)
		{
			Left.Add(AcSettingsWidgetPrivate::BindingActionText(Button.ActionId));
		}
	}
	return Left.IsEmpty() ? FText::GetEmpty() : FText::Format(NSLOCTEXT("MattekarSettings", "GamepadButtonTaken",
		"{0} is now {1}. Without a button: {2}. Apply to commit."), AcSettingsWidgetPrivate::ChordText(Chord, true),
		AcSettingsWidgetPrivate::BindingActionText(ActionId),
		FText::Join(NSLOCTEXT("MattekarSettings", "GamepadButtonTakenSeparator", ", "), Left));
}

void UAcSettingsWidget::RebuildGamepadRows()
{
	SettingsTitle->SetText(NSLOCTEXT("MattekarSettings", "GamepadTitle", "Gamepad"));
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("GamepadSticksHeading"),
		NSLOCTEXT("MattekarSettings", "GamepadSticksHeading", "Sticks"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("GamepadLook"),
		NSLOCTEXT("MattekarSettings", "GamepadLook", "Look Sensitivity"),
		NSLOCTEXT("MattekarSettings", "GamepadLookDescription",
			"How fast the right stick turns the camera. While the Previous Target button is held, the stick zooms instead."),
		GamepadLookSlider, GamepadLookValue, FAcGamepadSettings::MinLookSensitivity,
		FAcGamepadSettings::MaxLookSensitivity, GamepadLookStep), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "GamepadLookSearchWords", "controller joystick camera speed turn"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("GamepadInvertVertical"),
		NSLOCTEXT("MattekarSettings", "GamepadInvertVertical", "Invert Vertical Look"),
		NSLOCTEXT("MattekarSettings", "GamepadInvertVerticalDescription",
			"Pushing the right stick up looks down."),
		GamepadInvertVerticalCheckBox), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "GamepadInvertSearchWords", "controller joystick camera inverted Y axis reverse"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("GamepadDeadZone"),
		NSLOCTEXT("MattekarSettings", "GamepadDeadZone", "Stick Dead Zone"),
		NSLOCTEXT("MattekarSettings", "GamepadDeadZoneDescription",
			"How far a stick must move before it counts. Raise it if you or the camera drift with the sticks at rest."),
		GamepadDeadZoneSlider, GamepadDeadZoneValue, FAcGamepadSettings::MinStickDeadZone,
		FAcGamepadSettings::MaxStickDeadZone, GamepadDeadZoneStep), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "GamepadDeadZoneSearchWords", "controller joystick deadzone drift"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("GamepadLightPushWalks"),
		NSLOCTEXT("MattekarSettings", "GamepadLightPushWalks", "Light Push Walks"),
		NSLOCTEXT("MattekarSettings", "GamepadLightPushWalksDescription",
			"A light push of the left stick walks. Off, the stick always runs, and only the Gait Modifier walks."),
		GamepadLightPushWalksCheckBox), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "GamepadLightPushWalksSearchWords", "controller joystick walk run speed slow"));
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("GamepadUseHeading"),
		NSLOCTEXT("MattekarSettings", "GamepadUseHeading", "Use Button"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("GamepadShowUse"),
		NSLOCTEXT("MattekarSettings", "GamepadShowUse", "Show What It Will Use"),
		NSLOCTEXT("MattekarSettings", "GamepadShowUseDescription",
			"A faint marker and a line of text show what the use button will use before you press it."),
		GamepadShowUseCheckBox), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "GamepadShowUseSearchWords", "controller interact talk open pick up hint marker prompt ghost"));
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("GamepadLockOnHeading"),
		NSLOCTEXT("MattekarSettings", "GamepadLockOnHeading", "Lock-On"));
	AddVertical(SettingsRows, MakeToggleRow(TEXT("GamepadLockOn"),
		NSLOCTEXT("MattekarSettings", "GamepadLockOn", "Lock On in Combat"),
		NSLOCTEXT("MattekarSettings", "GamepadLockOnDescription",
			"Locks on to your target by itself while you fight: the camera and your character stay turned to it. The lock-on button works either way."),
		GamepadLockOnCheckBox), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "GamepadLockOnSearchWords", "controller strafe circle target lock camera follow"));
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("GamepadVibrationHeading"),
		NSLOCTEXT("MattekarSettings", "GamepadVibrationHeading", "Vibration"));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("GamepadVibration"),
		NSLOCTEXT("MattekarSettings", "GamepadVibration", "Vibration Strength"),
		NSLOCTEXT("MattekarSettings", "GamepadVibrationDescription",
			"How hard the gamepad shakes for hits, hard landings, death and new levels. All the way down is off."),
		GamepadVibrationSlider, GamepadVibrationValue, 0.0f, 1.0f, GamepadVibrationStep), FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "GamepadVibrationSearchWords", "controller rumble shake haptics force feedback"));
	if (GamepadLookSlider)
	{
		GamepadLookSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadLookChanged);
	}
	if (GamepadInvertVerticalCheckBox)
	{
		GamepadInvertVerticalCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleGamepadInvertVerticalChanged);
	}
	if (GamepadDeadZoneSlider)
	{
		GamepadDeadZoneSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadDeadZoneChanged);
	}
	if (GamepadLightPushWalksCheckBox)
	{
		GamepadLightPushWalksCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleGamepadLightPushWalksChanged);
	}
	if (GamepadShowUseCheckBox)
	{
		GamepadShowUseCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadShowUseChanged);
	}
	if (GamepadLockOnCheckBox)
	{
		GamepadLockOnCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadLockOnChanged);
	}
	if (GamepadVibrationSlider)
	{
		GamepadVibrationSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleGamepadVibrationChanged);
	}

	AddSectionHeading(WidgetTree, SettingsRows, TEXT("GamepadButtonsHeading"),
		NSLOCTEXT("MattekarSettings", "GamepadButtonsHeading", "Buttons"));
	const FText ResetDescription = NSLOCTEXT("MattekarSettings", "ResetGamepadDescription",
		"Puts the sticks and every button on this page back to their defaults. Your keys stay as they are.");
	const int32 FirstRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("GamepadButtonsNote"), NSLOCTEXT("MattekarSettings", "GamepadButtonsNote",
		"Pick a button to change it. A button does one thing: giving it a new action takes it from the old one. Start always opens this menu. With the attack button held, D-pad up and down change the attack's height, left and right its power or accuracy."),
		true));
	ResetGamepadButton = MakeActionButton(TEXT("ResetGamepad"),
		NSLOCTEXT("MattekarSettings", "ResetGamepad", "Reset Gamepad to Defaults"));
	ResetGamepadButton->SetTooltip(ResetDescription, false);
	ResetGamepadButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleResetGamepad);
	ShowGamepadControlsButton = MakeActionButton(TEXT("ShowGamepadControls"),
		NSLOCTEXT("MattekarSettings", "ShowGamepadControls", "Show Controls"));
	ShowGamepadControlsButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleShowGamepadControls);
	UHorizontalBox* const Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("GamepadActionsRow"));
	Actions->AddChildToHorizontalBox(ShowGamepadControlsButton)->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	Actions->AddChildToHorizontalBox(ResetGamepadButton)->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	AddVertical(SettingsRows, Actions, FMargin(0.0f, 6.0f));
	JoinSearchRows(FirstRow, NSLOCTEXT("MattekarSettings", "GamepadButtonsSearchName", "Gamepad Buttons"),
		NSLOCTEXT("MattekarSettings", "GamepadButtonsSearchWords", "controller joypad Xbox PlayStation reset default restore show controls"));
	AddVertical(SettingsRows, MakeBindingHeader(true), FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	Prebuild.BindingRows.Add(TEXT("Gamepad"));
	if (!Prebuild.bBuildingAhead)
	{
		AddBindingRows(TEXT("Gamepad"), MAX_int32);
	}
}

void UAcSettingsWidget::ClearGamepadRowWidgets()
{
	GamepadLookSlider = nullptr;
	GamepadLookValue = nullptr;
	GamepadInvertVerticalCheckBox = nullptr;
	GamepadDeadZoneSlider = nullptr;
	GamepadDeadZoneValue = nullptr;
	GamepadVibrationSlider = nullptr;
	GamepadVibrationValue = nullptr;
	GamepadLockOnCheckBox = nullptr;
	GamepadLightPushWalksCheckBox = nullptr;
	GamepadShowUseCheckBox = nullptr;
	ResetGamepadButton = nullptr;
	ShowGamepadControlsButton = nullptr;
}

void UAcSettingsWidget::RefreshGamepadRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	if (!GamepadLookSlider || !GamepadInvertVerticalCheckBox || !GamepadDeadZoneSlider || !GamepadVibrationSlider ||
		!GamepadLockOnCheckBox || !GamepadLightPushWalksCheckBox || !GamepadShowUseCheckBox)
	{
		return;
	}
	const auto Changed = [this](bool bChanged)
	{
		return AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed);
	};
	const bool bLookChanged = !FMath::IsNearlyEqual(Draft.Gamepad.LookSensitivity, Committed.Gamepad.LookSensitivity);
	const bool bInvertChanged = Draft.Gamepad.bInvertVerticalLook != Committed.Gamepad.bInvertVerticalLook;
	const bool bDeadZoneChanged = !FMath::IsNearlyEqual(Draft.Gamepad.StickDeadZone, Committed.Gamepad.StickDeadZone);
	const FText LookText = AcGamepadPercentText(Draft.Gamepad.LookSensitivity);
	const FText DeadZoneText = AcGamepadPercentText(Draft.Gamepad.StickDeadZone);
	GamepadLookSlider->SetValue(Draft.Gamepad.LookSensitivity);
	GamepadInvertVerticalCheckBox->SetIsChecked(Draft.Gamepad.bInvertVerticalLook);
	GamepadDeadZoneSlider->SetValue(Draft.Gamepad.StickDeadZone);
	SetRowValue(GamepadLookValue, LookText, bLookChanged);
	SetToggleChanged(GamepadInvertVerticalCheckBox, bInvertChanged);
	SetRowValue(GamepadDeadZoneValue, DeadZoneText, bDeadZoneChanged);
	AcSettingsWidgetPrivate::SetSettingsAccessibleText(GamepadLookSlider, FText::Format(
		NSLOCTEXT("MattekarSettings", "GamepadLookAccessible",
			"Gamepad Look Sensitivity, current {0}{1}, default 100%."), LookText, Changed(bLookChanged)));
	AcSettingsWidgetPrivate::SetSettingsAccessibleText(GamepadInvertVerticalCheckBox, FText::Format(
		NSLOCTEXT("MattekarSettings", "GamepadInvertVerticalAccessible",
			"Invert Gamepad Vertical Look, current {0}{1}, default off."),
		AcSettingsWidgetPrivate::OnOffText(Draft.Gamepad.bInvertVerticalLook), Changed(bInvertChanged)));
	AcSettingsWidgetPrivate::SetSettingsAccessibleText(GamepadDeadZoneSlider, FText::Format(
		NSLOCTEXT("MattekarSettings", "GamepadDeadZoneAccessible",
			"Gamepad Stick Dead Zone, current {0}{1}, default 24%."), DeadZoneText, Changed(bDeadZoneChanged)));

	const bool bLockOnChanged = Draft.Gamepad.bLockOnInCombat != Committed.Gamepad.bLockOnInCombat;
	GamepadLockOnCheckBox->SetIsChecked(Draft.Gamepad.bLockOnInCombat);
	SetToggleChanged(GamepadLockOnCheckBox, bLockOnChanged);
	AcSettingsWidgetPrivate::SetSettingsAccessibleText(GamepadLockOnCheckBox, FText::Format(
		NSLOCTEXT("MattekarSettings", "GamepadLockOnAccessible",
			"Lock On in Combat, current {0}{1}, default off."),
		AcSettingsWidgetPrivate::OnOffText(Draft.Gamepad.bLockOnInCombat), Changed(bLockOnChanged)));

	const bool bLightPushChanged = Draft.Gamepad.bLightPushWalks != Committed.Gamepad.bLightPushWalks;
	GamepadLightPushWalksCheckBox->SetIsChecked(Draft.Gamepad.bLightPushWalks);
	SetToggleChanged(GamepadLightPushWalksCheckBox, bLightPushChanged);
	AcSettingsWidgetPrivate::SetSettingsAccessibleText(GamepadLightPushWalksCheckBox, FText::Format(
		NSLOCTEXT("MattekarSettings", "GamepadLightPushWalksAccessible", "Light Push Walks, current {0}{1}, default off."),
		AcSettingsWidgetPrivate::OnOffText(Draft.Gamepad.bLightPushWalks), Changed(bLightPushChanged)));

	const bool bShowUseChanged = Draft.Gamepad.bShowUse != Committed.Gamepad.bShowUse;
	GamepadShowUseCheckBox->SetIsChecked(Draft.Gamepad.bShowUse);
	SetToggleChanged(GamepadShowUseCheckBox, bShowUseChanged);
	AcSettingsWidgetPrivate::SetSettingsAccessibleText(GamepadShowUseCheckBox, FText::Format(
		NSLOCTEXT("MattekarSettings", "GamepadShowUseAccessible",
			"Show What the Use Button Will Use, current {0}{1}, default on."),
		AcSettingsWidgetPrivate::OnOffText(Draft.Gamepad.bShowUse), Changed(bShowUseChanged)));

	const bool bVibrationChanged = !FMath::IsNearlyEqual(Draft.Gamepad.VibrationStrength, Committed.Gamepad.VibrationStrength);
	const FText VibrationText = Draft.Gamepad.VibrationStrength > 0.0f ? AcGamepadPercentText(Draft.Gamepad.VibrationStrength)
		: AcSettingsWidgetPrivate::OnOffText(false);
	GamepadVibrationSlider->SetValue(Draft.Gamepad.VibrationStrength);
	SetRowValue(GamepadVibrationValue, VibrationText, bVibrationChanged);
	AcSettingsWidgetPrivate::SetSettingsAccessibleText(GamepadVibrationSlider, FText::Format(
		NSLOCTEXT("MattekarSettings", "GamepadVibrationAccessible",
			"Gamepad Vibration Strength, current {0}{1}, default 60%."), VibrationText, Changed(bVibrationChanged)));
}

void UAcSettingsWidget::EditGamepadDraft(TFunctionRef<void(FAcGamepadSettings&)> Edit)
{
	if (!Shell.bRefreshing && SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		FAcGamepadSettings Gamepad = SettingsSubsystem->GetSettingsModel()->GetDraft().Gamepad;
		Edit(Gamepad);
		// Whole steps, so a drag and the -/+ buttons land on the same values.
		Gamepad.LookSensitivity = FMath::GridSnap(Gamepad.LookSensitivity, GamepadLookStep);
		Gamepad.StickDeadZone = FMath::GridSnap(Gamepad.StickDeadZone, GamepadDeadZoneStep);
		Gamepad.VibrationStrength = FMath::GridSnap(Gamepad.VibrationStrength, GamepadVibrationStep);
		const float VibrationBefore = SettingsSubsystem->GetSettingsModel()->GetDraft().Gamepad.VibrationStrength;
		SettingsSubsystem->SetDraftGamepad(Gamepad);
		const float VibrationNow = SettingsSubsystem->GetSettingsModel()->GetDraft().Gamepad.VibrationStrength;
		const UAcBridgeSubsystem* const Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcGamepadVibrationDomain* const Vibration = Bridge ? Bridge->GetDomain<UAcGamepadVibrationDomain>() : nullptr;
		if (Vibration && !FMath::IsNearlyEqual(VibrationBefore, VibrationNow))
		{
			// Felt at once, so a strength is chosen by feel.
			Vibration->PlaySample(VibrationNow);
		}
	}
}

void UAcSettingsWidget::HandleGamepadLookChanged(float Value)
{
	EditGamepadDraft([Value](FAcGamepadSettings& Gamepad) { Gamepad.LookSensitivity = Value; });
}

void UAcSettingsWidget::HandleGamepadLookDown()
{
	EditGamepadDraft([](FAcGamepadSettings& Gamepad) { Gamepad.LookSensitivity -= GamepadLookStep; });
}

void UAcSettingsWidget::HandleGamepadLookUp()
{
	EditGamepadDraft([](FAcGamepadSettings& Gamepad) { Gamepad.LookSensitivity += GamepadLookStep; });
}

void UAcSettingsWidget::HandleGamepadInvertVerticalChanged(bool bChecked)
{
	EditGamepadDraft([bChecked](FAcGamepadSettings& Gamepad) { Gamepad.bInvertVerticalLook = bChecked; });
}

void UAcSettingsWidget::HandleGamepadDeadZoneChanged(float Value)
{
	EditGamepadDraft([Value](FAcGamepadSettings& Gamepad) { Gamepad.StickDeadZone = Value; });
}

void UAcSettingsWidget::HandleGamepadDeadZoneDown()
{
	EditGamepadDraft([](FAcGamepadSettings& Gamepad) { Gamepad.StickDeadZone -= GamepadDeadZoneStep; });
}

void UAcSettingsWidget::HandleGamepadDeadZoneUp()
{
	EditGamepadDraft([](FAcGamepadSettings& Gamepad) { Gamepad.StickDeadZone += GamepadDeadZoneStep; });
}

void UAcSettingsWidget::HandleGamepadVibrationChanged(float Value)
{
	EditGamepadDraft([Value](FAcGamepadSettings& Gamepad) { Gamepad.VibrationStrength = Value; });
}

void UAcSettingsWidget::HandleGamepadVibrationDown()
{
	EditGamepadDraft([](FAcGamepadSettings& Gamepad) { Gamepad.VibrationStrength -= GamepadVibrationStep; });
}

void UAcSettingsWidget::HandleGamepadVibrationUp()
{
	EditGamepadDraft([](FAcGamepadSettings& Gamepad) { Gamepad.VibrationStrength += GamepadVibrationStep; });
}

void UAcSettingsWidget::HandleGamepadLockOnChanged(bool bChecked)
{
	EditGamepadDraft([bChecked](FAcGamepadSettings& Gamepad) { Gamepad.bLockOnInCombat = bChecked; });
}

void UAcSettingsWidget::HandleGamepadLightPushWalksChanged(bool bChecked)
{
	EditGamepadDraft([bChecked](FAcGamepadSettings& Gamepad) { Gamepad.bLightPushWalks = bChecked; });
}

void UAcSettingsWidget::HandleGamepadShowUseChanged(bool bChecked)
{
	EditGamepadDraft([bChecked](FAcGamepadSettings& Gamepad) { Gamepad.bShowUse = bChecked; });
}

void UAcSettingsWidget::HandleResetGamepad()
{
	if (SettingsSubsystem)
	{
		SettingsSubsystem->ResetDraftGamepad();
		if (UAcSettingsModel* const Model = GetSettingsModel())
		{
			Model->SetStatus(NSLOCTEXT("MattekarSettings", "GamepadReset",
				"The gamepad is back to its defaults. Apply to commit."));
		}
	}
}

void UAcSettingsWidget::HandleShowGamepadControls()
{
	const UAcSettingsModel* const Model = GetSettingsModel();
	const UGameInstance* const Game = GetGameInstance();
	if (Model)
	{
		// The draft's, so a change shows before Apply; from the menu's root there is none.
		AcGamepadControls::Open(Game ? Game->GetGameViewportClient() : nullptr, Model->GetDraftBindings(), true);
	}
}
