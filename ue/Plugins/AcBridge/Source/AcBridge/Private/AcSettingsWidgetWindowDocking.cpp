#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarSettingsSubsystem.h"

// Settings > Interface's Window Docking row: off by default (docking confused players), contextual windows (loot,
// Vendor, Crafting, ...) move freely when dragged; on, they dock to the Inventory (ADR 0046 P3). Machine scope,
// applied with Apply; the window manager reads it at each drag.

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

void UAcSettingsWidget::AddWindowDockingRow()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("WindowDocking"),
		NSLOCTEXT("MattekarSettings", "WindowDocking", "Window Docking"),
		NSLOCTEXT("MattekarSettings", "WindowDockingDescription",
			"Loot, vendor and crafting windows move with the Inventory and dock again when dragged back to it. Off, a window you drag moves on its own."),
		WindowDockingCheckBox), FMargin(0.0f, 8.0f));
	WindowDockingValue = MakeBody(WidgetTree, TEXT("WindowDockingValue"), FText::GetEmpty());
	AddVertical(SettingsRows, WindowDockingValue);
	if (WindowDockingCheckBox)
	{
		WindowDockingCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleWindowDockingChanged);
	}
}

void UAcSettingsWidget::ClearWindowDockingRowWidgets()
{
	WindowDockingCheckBox = nullptr;
	WindowDockingValue = nullptr;
}

void UAcSettingsWidget::RefreshWindowDockingRow(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const bool bChanged = Draft.bWindowDocking != Committed.bWindowDocking;
	if (WindowDockingCheckBox)
	{
		WindowDockingCheckBox->SetIsChecked(Draft.bWindowDocking);
		SetSettingsAccessibleText(WindowDockingCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "WindowDockingAccessible",
				"Window Docking, current {0}{1}, default off. Loot, vendor and crafting windows move with the Inventory and dock again when dragged back to it. Off, a window you drag moves on its own. Apply to commit."),
			OnOffText(Draft.bWindowDocking),
			AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed)));
	}
	SetRowValue(WindowDockingValue, OnOffText(Draft.bWindowDocking), bChanged);
}

void UAcSettingsWidget::HandleWindowDockingChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftWindowDocking(bChecked);
	}
}
