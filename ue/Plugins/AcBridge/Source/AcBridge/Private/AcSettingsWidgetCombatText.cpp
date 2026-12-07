#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarSettingsSubsystem.h"

// #2409 (review 25, the user's words: "we also need a way to filter out self evades, self 0 damage taken, and self
// fully resisted a spell"): Settings > Interface's three filters for floating combat text on you, under Show Misses;
// #7374: the same three over your target (its evades, your hits on it for nothing, its resists), after them.
// Machine scope, applied with Apply, off by default (every number shows, as before; the player opts in).

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

namespace
{
	/** One filter row's copy and the members it binds. */
	struct FAcCombatTextFilterRow
	{
		FText Accessible;
		TObjectPtr<UAcUiCheckBox> UAcSettingsWidget::* CheckBox;
		TObjectPtr<UTextBlock> UAcSettingsWidget::* Value;
		bool FMattekarLocalSettingsValues::* Setting;
	};
}

void UAcSettingsWidget::AddFloatingCombatTextFilterRows()
{
	const auto AddRow = [this](const TCHAR* Name, const FText& Label, const FText& Description,
		TObjectPtr<UAcUiCheckBox>& OutCheckBox, TObjectPtr<UTextBlock>& OutValue)
	{
		AddVertical(SettingsRows, MakeToggleRow(Name, Label, Description, OutCheckBox), FMargin(0.0f, 8.0f));
		OutValue = MakeBody(WidgetTree, FName(FString(Name) + TEXT("Value")), FText::GetEmpty());
		AddVertical(SettingsRows, OutValue);
	};
	AddRow(TEXT("FloatingCombatTextHideSelfEvades"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideSelfEvades", "Hide Your Evades"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideSelfEvadesDescription",
			"Leaves Evaded off you when you evade an attack."),
		FloatingCombatTextHideSelfEvadesCheckBox, FloatingCombatTextHideSelfEvadesValue);
	AddRow(TEXT("FloatingCombatTextHideNoDamageTaken"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideNoDamageTaken", "Hide Zero Damage Taken"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideNoDamageTakenDescription",
			"Leaves 0 off you when a hit on you does no damage."),
		FloatingCombatTextHideNoDamageTakenCheckBox, FloatingCombatTextHideNoDamageTakenValue);
	AddRow(TEXT("FloatingCombatTextHideSelfResists"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideSelfResists", "Hide Your Resists"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideSelfResistsDescription",
			"Leaves Resisted off you when you fully resist a spell."),
		FloatingCombatTextHideSelfResistsCheckBox, FloatingCombatTextHideSelfResistsValue);
	AddRow(TEXT("FloatingCombatTextHideTargetEvades"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideTargetEvades", "Hide Target's Evades"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideTargetEvadesDescription",
			"Leaves Evaded off your target when it evades your attack."),
		FloatingCombatTextHideTargetEvadesCheckBox, FloatingCombatTextHideTargetEvadesValue);
	AddRow(TEXT("FloatingCombatTextHideNoDamageDealt"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideNoDamageDealt", "Hide Zero Damage Dealt"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideNoDamageDealtDescription",
			"Leaves 0 off your target when your hit does no damage."),
		FloatingCombatTextHideNoDamageDealtCheckBox, FloatingCombatTextHideNoDamageDealtValue);
	AddRow(TEXT("FloatingCombatTextHideTargetResists"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideTargetResists", "Hide Target's Resists"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideTargetResistsDescription",
			"Leaves Resisted off your target when it resists your spell."),
		FloatingCombatTextHideTargetResistsCheckBox, FloatingCombatTextHideTargetResistsValue);
	if (FloatingCombatTextHideSelfEvadesCheckBox)
	{
		FloatingCombatTextHideSelfEvadesCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleFloatingCombatTextHideSelfEvadesChanged);
	}
	if (FloatingCombatTextHideNoDamageTakenCheckBox)
	{
		FloatingCombatTextHideNoDamageTakenCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleFloatingCombatTextHideNoDamageTakenChanged);
	}
	if (FloatingCombatTextHideSelfResistsCheckBox)
	{
		FloatingCombatTextHideSelfResistsCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleFloatingCombatTextHideSelfResistsChanged);
	}
	if (FloatingCombatTextHideTargetEvadesCheckBox)
	{
		FloatingCombatTextHideTargetEvadesCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleFloatingCombatTextHideTargetEvadesChanged);
	}
	if (FloatingCombatTextHideNoDamageDealtCheckBox)
	{
		FloatingCombatTextHideNoDamageDealtCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleFloatingCombatTextHideNoDamageDealtChanged);
	}
	if (FloatingCombatTextHideTargetResistsCheckBox)
	{
		FloatingCombatTextHideTargetResistsCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleFloatingCombatTextHideTargetResistsChanged);
	}
}

void UAcSettingsWidget::ClearFloatingCombatTextFilterRowWidgets()
{
	FloatingCombatTextHideSelfEvadesCheckBox = nullptr;
	FloatingCombatTextHideSelfEvadesValue = nullptr;
	FloatingCombatTextHideNoDamageTakenCheckBox = nullptr;
	FloatingCombatTextHideNoDamageTakenValue = nullptr;
	FloatingCombatTextHideSelfResistsCheckBox = nullptr;
	FloatingCombatTextHideSelfResistsValue = nullptr;
	FloatingCombatTextHideTargetEvadesCheckBox = nullptr;
	FloatingCombatTextHideTargetEvadesValue = nullptr;
	FloatingCombatTextHideNoDamageDealtCheckBox = nullptr;
	FloatingCombatTextHideNoDamageDealtValue = nullptr;
	FloatingCombatTextHideTargetResistsCheckBox = nullptr;
	FloatingCombatTextHideTargetResistsValue = nullptr;
}

void UAcSettingsWidget::RefreshFloatingCombatTextFilterRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const FAcCombatTextFilterRow Rows[] = {
		{NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideSelfEvadesAccessible",
				"Hide Your Evades, current {0}{1}, default off. Leaves Evaded off you when you evade. Apply to commit."),
			&UAcSettingsWidget::FloatingCombatTextHideSelfEvadesCheckBox,
			&UAcSettingsWidget::FloatingCombatTextHideSelfEvadesValue,
			&FMattekarLocalSettingsValues::bFloatingCombatTextHideSelfEvades},
		{NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideNoDamageTakenAccessible",
				"Hide Zero Damage Taken, current {0}{1}, default off. Leaves 0 off you when a hit does no damage. Apply to commit."),
			&UAcSettingsWidget::FloatingCombatTextHideNoDamageTakenCheckBox,
			&UAcSettingsWidget::FloatingCombatTextHideNoDamageTakenValue,
			&FMattekarLocalSettingsValues::bFloatingCombatTextHideNoDamageTaken},
		{NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideSelfResistsAccessible",
				"Hide Your Resists, current {0}{1}, default off. Leaves Resisted off you when you resist a spell. Apply to commit."),
			&UAcSettingsWidget::FloatingCombatTextHideSelfResistsCheckBox,
			&UAcSettingsWidget::FloatingCombatTextHideSelfResistsValue,
			&FMattekarLocalSettingsValues::bFloatingCombatTextHideSelfResists},
		{NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideTargetEvadesAccessible",
				"Hide Target's Evades, current {0}{1}, default off. Leaves Evaded off your target when it evades. Apply to commit."),
			&UAcSettingsWidget::FloatingCombatTextHideTargetEvadesCheckBox,
			&UAcSettingsWidget::FloatingCombatTextHideTargetEvadesValue,
			&FMattekarLocalSettingsValues::bFloatingCombatTextHideTargetEvades},
		{NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideNoDamageDealtAccessible",
				"Hide Zero Damage Dealt, current {0}{1}, default off. Leaves 0 off your target when your hit does no damage. Apply to commit."),
			&UAcSettingsWidget::FloatingCombatTextHideNoDamageDealtCheckBox,
			&UAcSettingsWidget::FloatingCombatTextHideNoDamageDealtValue,
			&FMattekarLocalSettingsValues::bFloatingCombatTextHideNoDamageDealt},
		{NSLOCTEXT("MattekarSettings", "FloatingCombatTextHideTargetResistsAccessible",
				"Hide Target's Resists, current {0}{1}, default off. Leaves Resisted off your target when it resists your spell. Apply to commit."),
			&UAcSettingsWidget::FloatingCombatTextHideTargetResistsCheckBox,
			&UAcSettingsWidget::FloatingCombatTextHideTargetResistsValue,
			&FMattekarLocalSettingsValues::bFloatingCombatTextHideTargetResists},
	};
	for (const FAcCombatTextFilterRow& Row : Rows)
	{
		const bool bValue = Draft.*Row.Setting;
		const bool bChanged = bValue != Committed.*Row.Setting;
		UAcUiCheckBox* CheckBox = this->*Row.CheckBox;
		if (CheckBox)
		{
			CheckBox->SetIsChecked(bValue);
			SetSettingsAccessibleText(CheckBox, FText::Format(Row.Accessible, OnOffText(bValue),
				AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed)));
		}
		SetRowValue(this->*Row.Value, OnOffText(bValue), bChanged);
	}
}

void UAcSettingsWidget::HandleFloatingCombatTextHideSelfEvadesChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftFloatingCombatTextHideSelfEvades(bChecked); }
}

void UAcSettingsWidget::HandleFloatingCombatTextHideNoDamageTakenChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftFloatingCombatTextHideNoDamageTaken(bChecked); }
}

void UAcSettingsWidget::HandleFloatingCombatTextHideSelfResistsChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftFloatingCombatTextHideSelfResists(bChecked); }
}

void UAcSettingsWidget::HandleFloatingCombatTextHideTargetEvadesChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftFloatingCombatTextHideTargetEvades(bChecked); }
}

void UAcSettingsWidget::HandleFloatingCombatTextHideNoDamageDealtChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftFloatingCombatTextHideNoDamageDealt(bChecked); }
}

void UAcSettingsWidget::HandleFloatingCombatTextHideTargetResistsChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftFloatingCombatTextHideTargetResists(bChecked); }
}
