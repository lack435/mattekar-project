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
// character explores by default; on, they show every room. Machine scope, applied with Apply. Beside it the Compass's
// rotation row (#8743, compass.md "Rotate Compass with Character"): on (heading-up) by default on every theme; then
// Enable Find Target (#8743, find_target.md), off by default.

using AcSettingsWidgetPrivate::AddVertical;

void UAcSettingsWidget::AddDungeonMapRevealAllRow()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("DungeonMapRevealAll"),
		NSLOCTEXT("MattekarSettings", "DungeonMapRevealAll", "Reveal Whole Dungeon Maps"),
		NSLOCTEXT("MattekarSettings", "DungeonMapRevealAllDescription",
			"Dungeon maps show every room. Off, they show only where you have been."),
		DungeonMapRevealAllCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "DungeonMapRevealAllSearchWords", "minimap automap fog of war explore"));
	if (DungeonMapRevealAllCheckBox)
	{
		DungeonMapRevealAllCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleDungeonMapRevealAllChanged);
	}
}

void UAcSettingsWidget::AddRotateCompassRow()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("RotateCompassWithCharacter"),
		NSLOCTEXT("MattekarSettings", "RotateCompassWithCharacter", "Rotate Compass with Character"),
		NSLOCTEXT("MattekarSettings", "RotateCompassWithCharacterDescription",
			"The radar turns so the way you face is up. Off, north stays up."),
		RotateCompassCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "RotateCompassSearchWords", "minimap radar north heading"));
	if (RotateCompassCheckBox)
	{
		RotateCompassCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleRotateCompassChanged);
	}
}

// #8743 (compass.md "Compass Impassable Terrain", "Compass Contour Lines"): the ACUI Compass's land map layers, on by
// default, per computer. Other themes' radars have no land map, so the rows show only while ACUI is the draft's theme
// (IsAcuiDraftTheme); a hidden row keeps its saved value.
static FText CompassImpassableDescription()
{
	return NSLOCTEXT("MattekarSettings", "CompassImpassableTerrainDescription",
		"The ACUI Compass shows ground too steep to climb, and open sea, in red.");
}

static FText CompassContourDescription()
{
	return NSLOCTEXT("MattekarSettings", "CompassContourLinesDescription",
		"The ACUI Compass draws height lines on its map, closer together as you zoom in.");
}

void UAcSettingsWidget::AddCompassTerrainRows()
{
	CompassImpassableRow = MakeToggleRow(TEXT("CompassImpassableTerrain"),
		NSLOCTEXT("MattekarSettings", "CompassImpassableTerrain", "Compass Impassable Terrain"),
		CompassImpassableDescription(), CompassImpassableCheckBox);
	AddVertical(SettingsRows, CompassImpassableRow, FMargin(0.0f, 8.0f));
	AddUnavailableRow(TEXT("CompassImpassableUnavailable"),
		NSLOCTEXT("MattekarSettings", "CompassImpassableTerrain", "Compass Impassable Terrain"),
		CompassImpassableDescription(), AcSettingsWidgetPrivate::AcuiOnlyText(), CompassImpassableRow);
	if (CompassImpassableCheckBox)
	{
		CompassImpassableCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCompassImpassableChanged);
	}
	CompassContourRow = MakeToggleRow(TEXT("CompassContourLines"),
		NSLOCTEXT("MattekarSettings", "CompassContourLines", "Compass Contour Lines"),
		CompassContourDescription(), CompassContourCheckBox);
	AddVertical(SettingsRows, CompassContourRow, FMargin(0.0f, 8.0f));
	AddUnavailableRow(TEXT("CompassContourUnavailable"),
		NSLOCTEXT("MattekarSettings", "CompassContourLines", "Compass Contour Lines"),
		CompassContourDescription(), AcSettingsWidgetPrivate::AcuiOnlyText(), CompassContourRow);
	if (CompassContourCheckBox)
	{
		CompassContourCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCompassContourChanged);
	}
}

void UAcSettingsWidget::HandleCompassImpassableChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftCompassImpassableTerrain(bChecked);
	}
}

void UAcSettingsWidget::HandleCompassContourChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftCompassContourLines(bChecked);
	}
}

void UAcSettingsWidget::AddEnableFindTargetRow()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("EnableFindTarget"),
		NSLOCTEXT("MattekarSettings", "EnableFindTarget", "Enable Find Target"),
		NSLOCTEXT("MattekarSettings", "EnableFindTargetDescription",
			"Watch for the names on your Find Target list and mark them on the radar. Bind its key in Controls."),
		EnableFindTargetCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "EnableFindTargetSearchWords", "track search radar"));
	if (EnableFindTargetCheckBox)
	{
		EnableFindTargetCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleEnableFindTargetChanged);
	}
}

void UAcSettingsWidget::HandleEnableFindTargetChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftEnableFindTarget(bChecked);
	}
}

void UAcSettingsWidget::HandleRotateCompassChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftRotateCompassWithCharacter(bChecked);
	}
}

void UAcSettingsWidget::ClearDungeonMapRevealAllRowWidgets()
{
	DungeonMapRevealAllCheckBox = nullptr;
	RotateCompassCheckBox = nullptr;
	CompassImpassableCheckBox = nullptr;
	CompassContourCheckBox = nullptr;
	CompassImpassableRow = nullptr;
	CompassContourRow = nullptr;
	EnableFindTargetCheckBox = nullptr;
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
	SetToggleChanged(DungeonMapRevealAllCheckBox, bChanged);
	const bool bRotateChanged = Draft.bRotateCompassWithCharacter != Committed.bRotateCompassWithCharacter;
	if (RotateCompassCheckBox)
	{
		RotateCompassCheckBox->SetIsChecked(Draft.bRotateCompassWithCharacter);
		SetSettingsAccessibleText(RotateCompassCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "RotateCompassWithCharacterAccessible",
				"Rotate Compass with Character, current {0}{1}, default on. The radar turns so the way you face is up. Off, north stays up. Apply to commit."),
			OnOffText(Draft.bRotateCompassWithCharacter),
			AcSettingsWidgetPrivate::ChangedText(bRotateChanged, Presentation.bChangedMarkersSuppressed)));
	}
	const bool bFindTargetChanged = Draft.bEnableFindTarget != Committed.bEnableFindTarget;
	if (EnableFindTargetCheckBox)
	{
		EnableFindTargetCheckBox->SetIsChecked(Draft.bEnableFindTarget);
		SetSettingsAccessibleText(EnableFindTargetCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "EnableFindTargetAccessible",
				"Enable Find Target, current {0}{1}, default off. Watch for the names on your Find Target list and mark them on the radar. Apply to commit."),
			OnOffText(Draft.bEnableFindTarget),
			AcSettingsWidgetPrivate::ChangedText(bFindTargetChanged, Presentation.bChangedMarkersSuppressed)));
	}
	const bool bImpassableChanged = Draft.bCompassImpassableTerrain != Committed.bCompassImpassableTerrain;
	if (CompassImpassableCheckBox)
	{
		CompassImpassableCheckBox->SetIsChecked(Draft.bCompassImpassableTerrain);
		SetSettingsAccessibleText(CompassImpassableCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "CompassImpassableTerrainAccessible",
				"Compass Impassable Terrain, current {0}{1}, default on. {2} Apply to commit."),
			OnOffText(Draft.bCompassImpassableTerrain),
			AcSettingsWidgetPrivate::ChangedText(bImpassableChanged, Presentation.bChangedMarkersSuppressed),
			CompassImpassableDescription()));
	}
	const bool bContourChanged = Draft.bCompassContourLines != Committed.bCompassContourLines;
	if (CompassContourCheckBox)
	{
		CompassContourCheckBox->SetIsChecked(Draft.bCompassContourLines);
		SetSettingsAccessibleText(CompassContourCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "CompassContourLinesAccessible",
				"Compass Contour Lines, current {0}{1}, default on. {2} Apply to commit."),
			OnOffText(Draft.bCompassContourLines),
			AcSettingsWidgetPrivate::ChangedText(bContourChanged, Presentation.bChangedMarkersSuppressed),
			CompassContourDescription()));
	}
	const ESlateVisibility AcuiOnly = IsAcuiDraftTheme(Draft) ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	for (UHorizontalBox* Row : {CompassImpassableRow.Get(), CompassContourRow.Get()})
	{
		if (Row)
		{
			Row->SetVisibility(AcuiOnly);
		}
	}
	SetToggleChanged(RotateCompassCheckBox, bRotateChanged);
	SetToggleChanged(CompassImpassableCheckBox, bImpassableChanged);
	SetToggleChanged(CompassContourCheckBox, bContourChanged);
	SetToggleChanged(EnableFindTargetCheckBox, bFindTargetChanged);
}

void UAcSettingsWidget::HandleDungeonMapRevealAllChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftDungeonMapRevealAll(bChecked);
	}
}
