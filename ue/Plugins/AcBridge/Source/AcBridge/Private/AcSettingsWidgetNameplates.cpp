#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Blueprint/WidgetTree.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

// #2340: Settings > Interface's nameplate rows -- who gets a plate (three toggles, the user's 3), when it
// shows (the user's 2: line of sight and hurt by default) and how far (the user's 9: a slider; the client
// keeps creatures loaded to about 96 m, so it tops out at 100 m). Machine scope, applied with Apply, as the
// floating combat text rows are.

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

/** The distance slider and its -/+ steps move in whole 5 m steps. */
static constexpr float GAcNameplateDistanceStep = 5.0f;

static FText AcNameplateVisibilityText(EAcNameplateVisibility Value)
{
	switch (Value)
	{
	case EAcNameplateVisibility::LineOfSight: return NSLOCTEXT("MattekarSettings", "NameplateVisibilitySight", "Line of Sight");
	case EAcNameplateVisibility::WhenHurt: return NSLOCTEXT("MattekarSettings", "NameplateVisibilityHurt", "When Hurt");
	case EAcNameplateVisibility::Always: return NSLOCTEXT("MattekarSettings", "NameplateVisibilityAlways", "Always");
	case EAcNameplateVisibility::LineOfSightAndHurt:
	default: return NSLOCTEXT("MattekarSettings", "NameplateVisibilitySightAndHurt", "Line of Sight and Hurt");
	}
}

static FText AcNameplateDistanceText(float Meters)
{
	return FText::Format(NSLOCTEXT("MattekarSettings", "NameplateDistanceValue", "{0} m"),
		FText::AsNumber(FMath::RoundToInt(Meters)));
}

void UAcSettingsWidget::AddNameplateRows()
{
	struct FToggle
	{
		const TCHAR* Name;
		FText Label;
		FText Description;
		TObjectPtr<UAcUiCheckBox>* CheckBox;
		TObjectPtr<UTextBlock>* Value;
	};
	const FToggle Toggles[] = {
		{TEXT("NameplateHostiles"), NSLOCTEXT("MattekarSettings", "NameplateHostiles", "Hostile Nameplates"),
			NSLOCTEXT("MattekarSettings", "NameplateHostilesDescription",
				"Names and health over creatures you can attack."),
			&NameplateHostilesCheckBox, &NameplateHostilesValue},
		{TEXT("NameplatePlayers"), NSLOCTEXT("MattekarSettings", "NameplatePlayers", "Player Nameplates"),
			NSLOCTEXT("MattekarSettings", "NameplatePlayersDescription",
				"Names over other players you can't attack, your fellows included (with their health)."),
			&NameplatePlayersCheckBox, &NameplatePlayersValue},
		{TEXT("NameplateNpcs"), NSLOCTEXT("MattekarSettings", "NameplateNpcs", "NPC Nameplates"),
			NSLOCTEXT("MattekarSettings", "NameplateNpcsDescription",
				"Names over vendors, town folk and other creatures you can't attack."),
			&NameplateNpcsCheckBox, &NameplateNpcsValue},
	};
	for (const FToggle& Toggle : Toggles)
	{
		AddVertical(SettingsRows, MakeToggleRow(Toggle.Name, Toggle.Label, Toggle.Description, *Toggle.CheckBox),
			FMargin(0.0f, 8.0f));
		*Toggle.Value = MakeBody(WidgetTree, *FString::Printf(TEXT("%sValue"), Toggle.Name), FText::GetEmpty());
		AddVertical(SettingsRows, *Toggle.Value);
	}
	if (NameplateHostilesCheckBox) { NameplateHostilesCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNameplateHostilesChanged); }
	if (NameplatePlayersCheckBox) { NameplatePlayersCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNameplatePlayersChanged); }
	if (NameplateNpcsCheckBox) { NameplateNpcsCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNameplateNpcsChanged); }

	AddVertical(SettingsRows, MakeChoiceRow(TEXT("NameplateVisibility"), TEXT("NameplateVisibility"),
		NSLOCTEXT("MattekarSettings", "NameplateVisibility", "Nameplate Visibility"),
		NSLOCTEXT("MattekarSettings", "NameplateVisibilityDescription",
			"When a plate shows: in your line of sight, once its health is known to be below full, both, or always (through walls). Your selected target always has one.")),
		FMargin(0.0f, 8.0f));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("NameplateDistance"),
		NSLOCTEXT("MattekarSettings", "NameplateDistance", "Nameplate Distance"),
		NSLOCTEXT("MattekarSettings", "NameplateDistanceDescription",
			"How far away plates show. Past about 96 m only some creatures are loaded, so a plate there may be missing."),
		NameplateDistanceSlider, NameplateDistanceValue, FMattekarLocalSettingsValues::MinNameplateDistance,
		FMattekarLocalSettingsValues::MaxNameplateDistance, GAcNameplateDistanceStep), FMargin(0.0f, 8.0f));
	if (NameplateDistanceSlider) { NameplateDistanceSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNameplateDistanceChanged); }
}

void UAcSettingsWidget::ClearNameplateRowWidgets()
{
	NameplateHostilesCheckBox = nullptr;
	NameplatePlayersCheckBox = nullptr;
	NameplateNpcsCheckBox = nullptr;
	NameplateHostilesValue = nullptr;
	NameplatePlayersValue = nullptr;
	NameplateNpcsValue = nullptr;
	NameplateDistanceSlider = nullptr;
	NameplateDistanceValue = nullptr;
	NameplateEffectIconSizeSlider = nullptr;
	NameplateEffectIconSizeValue = nullptr;
}

void UAcSettingsWidget::RefreshNameplateRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const auto Changed = [this](bool bChanged)
	{
		return AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed);
	};
	if (NameplateHostilesCheckBox) { NameplateHostilesCheckBox->SetIsChecked(Draft.bNameplateHostiles); }
	if (NameplatePlayersCheckBox) { NameplatePlayersCheckBox->SetIsChecked(Draft.bNameplatePlayers); }
	if (NameplateNpcsCheckBox) { NameplateNpcsCheckBox->SetIsChecked(Draft.bNameplateNpcs); }
	if (NameplateDistanceSlider) { NameplateDistanceSlider->SetValue(Draft.NameplateDistance); }
	SetRowValue(NameplateHostilesValue, OnOffText(Draft.bNameplateHostiles),
		Draft.bNameplateHostiles != Committed.bNameplateHostiles);
	SetRowValue(NameplatePlayersValue, OnOffText(Draft.bNameplatePlayers),
		Draft.bNameplatePlayers != Committed.bNameplatePlayers);
	SetRowValue(NameplateNpcsValue, OnOffText(Draft.bNameplateNpcs),
		Draft.bNameplateNpcs != Committed.bNameplateNpcs);
	const bool bDistanceChanged = !FMath::IsNearlyEqual(Draft.NameplateDistance, Committed.NameplateDistance);
	SetRowValue(NameplateDistanceValue, AcNameplateDistanceText(Draft.NameplateDistance), bDistanceChanged);

	if (NameplateHostilesCheckBox)
	{
		SetSettingsAccessibleText(NameplateHostilesCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "NameplateHostilesAccessible",
				"Hostile Nameplates, current {0}{1}, default on. Names and health over creatures you can attack. Apply to commit."),
			OnOffText(Draft.bNameplateHostiles), Changed(Draft.bNameplateHostiles != Committed.bNameplateHostiles)));
	}
	if (NameplatePlayersCheckBox)
	{
		SetSettingsAccessibleText(NameplatePlayersCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "NameplatePlayersAccessible",
				"Player Nameplates, current {0}{1}, default off. Names over other players, your fellows included. Apply to commit."),
			OnOffText(Draft.bNameplatePlayers), Changed(Draft.bNameplatePlayers != Committed.bNameplatePlayers)));
	}
	if (NameplateNpcsCheckBox)
	{
		SetSettingsAccessibleText(NameplateNpcsCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "NameplateNpcsAccessible",
				"NPC Nameplates, current {0}{1}, default off. Names over creatures you can't attack. Apply to commit."),
			OnOffText(Draft.bNameplateNpcs), Changed(Draft.bNameplateNpcs != Committed.bNameplateNpcs)));
	}
	if (NameplateDistanceSlider)
	{
		SetSettingsAccessibleText(NameplateDistanceSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "NameplateDistanceAccessible",
				"Nameplate Distance, current {0}{1}, default 40 m. How far away plates show. Apply to commit."),
			AcNameplateDistanceText(Draft.NameplateDistance), Changed(bDistanceChanged)));
	}
	SetChoiceRow(TEXT("NameplateVisibility"),
		NSLOCTEXT("MattekarSettings", "NameplateVisibilityLabel", "Nameplate Visibility"),
		AcNameplateVisibilityText(Draft.NameplateVisibility),
		AcNameplateVisibilityText(EAcNameplateVisibility::LineOfSightAndHurt),
		NSLOCTEXT("MattekarSettings", "NameplateVisibilityAccessibleDescription",
			"Line of Sight and Hurt, Line of Sight, When Hurt, or Always. Your selected target always has a plate. Apply to commit."),
		Draft.NameplateVisibility != Committed.NameplateVisibility);
}

void UAcSettingsWidget::HandleNameplateHostilesChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftNameplateHostiles(bChecked); }
}

void UAcSettingsWidget::HandleNameplatePlayersChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftNameplatePlayers(bChecked); }
}

void UAcSettingsWidget::HandleNameplateNpcsChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftNameplateNpcs(bChecked); }
}

void UAcSettingsWidget::HandleNameplateDistanceChanged(float Value)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftNameplateDistance(Value); }
}

void UAcSettingsWidget::HandleNameplateEffectIconSizeChanged(float Value)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftNameplateEffectIconSize(Value); }
}

void UAcSettingsWidget::HandleNameplateEffectIconSizeDown()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftNameplateEffectIconSize(SettingsSubsystem->GetSettingsModel()->GetDraft().NameplateEffectIconSize -
			FMattekarLocalSettingsValues::NameplateEffectIconSizeStep);
	}
}

void UAcSettingsWidget::HandleNameplateEffectIconSizeUp()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftNameplateEffectIconSize(SettingsSubsystem->GetSettingsModel()->GetDraft().NameplateEffectIconSize +
			FMattekarLocalSettingsValues::NameplateEffectIconSizeStep);
	}
}

void UAcSettingsWidget::HandleNameplateDistanceDown()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftNameplateDistance(
			SettingsSubsystem->GetSettingsModel()->GetDraft().NameplateDistance - GAcNameplateDistanceStep);
	}
}

void UAcSettingsWidget::HandleNameplateDistanceUp()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftNameplateDistance(
			SettingsSubsystem->GetSettingsModel()->GetDraft().NameplateDistance + GAcNameplateDistanceStep);
	}
}

// #2345: Interface's EXPERIMENTAL section, last on the page (after HUD LAYOUT, #2562's heading style): Estimated Effects
// on Nameplates, Off / My Casts / All Observed, and (#7818) Effect Icon Size, a 75-200% slider. Machine scope, applied with Apply, Off by default.
// All Observed (#2345 S2) adds guesses from the spell effects seen on creatures, whoever cast them.

static FText AcEstimatedEffectsText(EAcNameplateEstimatedEffects Value)
{
	switch (Value)
	{
	case EAcNameplateEstimatedEffects::MyCasts: return NSLOCTEXT("MattekarSettings", "EstimatedEffectsMyCasts", "My Casts");
	case EAcNameplateEstimatedEffects::AllObserved:
		return NSLOCTEXT("MattekarSettings", "EstimatedEffectsAllObserved", "All Observed");
	case EAcNameplateEstimatedEffects::Off:
	default: return NSLOCTEXT("MattekarSettings", "EstimatedEffectsOff", "Off");
	}
}

static FText AcEstimatedEffectsLabel()
{
	return NSLOCTEXT("MattekarSettings", "EstimatedEffects", "Estimated Effects on Nameplates");
}

static FText AcEffectIconSizeText(float Percent)
{
	return FText::Format(NSLOCTEXT("MattekarSettings", "EffectIconSizeValue", "{0}%"),
		FText::AsNumber(FMath::RoundToInt(Percent)));
}

void UAcSettingsWidget::AddExperimentalRows()
{
	AcSettingsWidgetPrivate::AddSectionHeading(WidgetTree, SettingsRows, TEXT("ExperimentalHeading"),
		NSLOCTEXT("MattekarSettings", "ExperimentalHeading", "EXPERIMENTAL"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("NameplateEstimatedEffects"), TEXT("NameplateEstimatedEffects"),
		AcEstimatedEffectsLabel(),
		NSLOCTEXT("MattekarSettings", "EstimatedEffectsDescription",
			"Small icons under a nameplate for the spells on that creature, counting down from the spell's usual duration. My Casts shows the spells you cast. All Observed also guesses, dimmed, from the spell effects you see land (on players, only harmful ones): the spell line and its level may be uncertain. An estimate: the game doesn't say how long another creature's effects last.")),
		FMargin(0.0f, 8.0f));
	AddVertical(SettingsRows, MakeSliderRow(TEXT("NameplateEffectIconSize"),
		NSLOCTEXT("MattekarSettings", "EffectIconSize", "Effect Icon Size"),
		NSLOCTEXT("MattekarSettings", "EffectIconSizeDescription",
			"How big those icons draw under a nameplate. The plate makes room, so larger icons sit lower and spread wider."),
		NameplateEffectIconSizeSlider, NameplateEffectIconSizeValue,
		FMattekarLocalSettingsValues::MinNameplateEffectIconSize, FMattekarLocalSettingsValues::MaxNameplateEffectIconSize,
		FMattekarLocalSettingsValues::NameplateEffectIconSizeStep), FMargin(0.0f, 8.0f));
	if (NameplateEffectIconSizeSlider) { NameplateEffectIconSizeSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleNameplateEffectIconSizeChanged); }
}

void UAcSettingsWidget::RefreshExperimentalRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	const EAcNameplateEstimatedEffects Shown = Draft.NameplateEstimatedEffects;
	if (NameplateEffectIconSizeSlider) { NameplateEffectIconSizeSlider->SetValue(Draft.NameplateEffectIconSize); }
	const bool bIconSizeChanged = !FMath::IsNearlyEqual(Draft.NameplateEffectIconSize, Committed.NameplateEffectIconSize);
	SetRowValue(NameplateEffectIconSizeValue, AcEffectIconSizeText(Draft.NameplateEffectIconSize), bIconSizeChanged);
	if (NameplateEffectIconSizeSlider)
	{
		AcSettingsWidgetPrivate::SetSettingsAccessibleText(NameplateEffectIconSizeSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "EffectIconSizeAccessible",
				"Effect Icon Size, current {0}{1}, default 100%. How big the estimated effects' icons draw under a nameplate. Apply to commit."),
			AcEffectIconSizeText(Draft.NameplateEffectIconSize),
			AcSettingsWidgetPrivate::ChangedText(bIconSizeChanged, Presentation.bChangedMarkersSuppressed)));
	}
	SetChoiceRow(TEXT("NameplateEstimatedEffects"), AcEstimatedEffectsLabel(), AcEstimatedEffectsText(Shown),
		AcEstimatedEffectsText(EAcNameplateEstimatedEffects::Off),
		NSLOCTEXT("MattekarSettings", "EstimatedEffectsAccessibleDescription",
			"Off, My Casts, or All Observed. Apply to commit."),
		Draft.NameplateEstimatedEffects != Committed.NameplateEstimatedEffects);
	const TObjectPtr<UAcUiStepper>* Found = ChoiceSteppers.Find(TEXT("NameplateEstimatedEffects"));
	UAcUiStepper* Stepper = Found != nullptr ? Found->Get() : nullptr;
	if (Stepper == nullptr)
	{
		return;
	}
	// Each arrow off where it has nowhere to go.
	Stepper->SetStepsAvailable(Shown != EAcNameplateEstimatedEffects::Off,
		Shown != EAcNameplateEstimatedEffects::AllObserved);
}
