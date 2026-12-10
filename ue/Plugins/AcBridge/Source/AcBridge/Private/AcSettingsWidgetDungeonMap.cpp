#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarSettingsSubsystem.h"

// Settings > Interface's dungeon map reveal row (ADR 0058, the user's call of 2026-11-25): dungeon maps reveal as the
// character explores by default; on, they show every room. Machine scope, applied with Apply.

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

void UAcSettingsWidget::AddDungeonMapRevealAllRow()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("DungeonMapRevealAll"),
		NSLOCTEXT("MattekarSettings", "DungeonMapRevealAll", "Reveal Whole Dungeon Maps"),
		NSLOCTEXT("MattekarSettings", "DungeonMapRevealAllDescription",
			"Dungeon maps show every room. Off, they show only where you have been."),
		DungeonMapRevealAllCheckBox), FMargin(0.0f, 8.0f));
	DungeonMapRevealAllValue = MakeBody(WidgetTree, TEXT("DungeonMapRevealAllValue"), FText::GetEmpty());
	AddVertical(SettingsRows, DungeonMapRevealAllValue);
	if (DungeonMapRevealAllCheckBox)
	{
		DungeonMapRevealAllCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleDungeonMapRevealAllChanged);
	}
}

void UAcSettingsWidget::ClearDungeonMapRevealAllRowWidgets()
{
	DungeonMapRevealAllCheckBox = nullptr;
	DungeonMapRevealAllValue = nullptr;
}

void UAcSettingsWidget::RefreshDungeonMapRevealAllRow(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const bool bChanged = Draft.bDungeonMapRevealAll != Committed.bDungeonMapRevealAll;
	if (DungeonMapRevealAllCheckBox)
	{
		DungeonMapRevealAllCheckBox->SetIsChecked(Draft.bDungeonMapRevealAll);
		SetSettingsAccessibleText(DungeonMapRevealAllCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "DungeonMapRevealAllAccessible",
				"Reveal Whole Dungeon Maps, current {0}{1}, default off. Dungeon maps show every room. Off, they show only where you have been. Apply to commit."),
			OnOffText(Draft.bDungeonMapRevealAll),
			AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed)));
	}
	SetRowValue(DungeonMapRevealAllValue, OnOffText(Draft.bDungeonMapRevealAll), bChanged);
}

void UAcSettingsWidget::HandleDungeonMapRevealAllChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftDungeonMapRevealAll(bChecked);
	}
}
